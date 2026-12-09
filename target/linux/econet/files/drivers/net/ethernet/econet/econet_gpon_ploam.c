// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 John Crispin <john@phrozen.org>
 *
 * Based on airoha_xpon.c of https://github.com/cjdelisle/econet_xpon
 */

#include <linux/math.h>
#include <linux/random.h>
#include <linux/string.h>
#include <net/pon.h>

#include "econet_gpon.h"

struct ploam_handler {
	void (*handle)(struct econet_gpon *gpon,
		       const struct pon_gpon_ploam_down *msg, const u8 *body,
		       bool first);
	unsigned long states;
	u8 msg_id;
	bool broadcast;
	bool directed;
};

static void ploam_state_set(struct econet_gpon *gpon,
			    enum pon_ploam_state state)
{
	WRITE_ONCE(gpon->ploam.state, state);
	econet_gpon_hw_state_set(gpon, state);
	econet_gpon_state_report(gpon, state);
}

static void ploam_context_drop(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	unsigned int timer;

	for (timer = 0; timer < ECONET_GPON_NUM_TIMERS; timer++)
		econet_gpon_timer_stop(gpon, timer);

	econet_gpon_alarm_set(gpon, PON_ALARM_PEE, false);
	econet_gpon_hw_tx_set(gpon, false);
	if (ploam->omcc_valid)
		econet_gpon_omcc_set(gpon, ploam->omcc, false);
	econet_gpon_alloc_flush(gpon);
	econet_gpon_gem_ports_set(gpon, false);
	econet_gpon_encrypt_flush(gpon);
	econet_gpon_hw_activation_reset(gpon);

	memset(ploam->key, 0, sizeof(ploam->key));
	econet_gpon_hw_key_load(gpon, ploam->key);

	WRITE_ONCE(ploam->onu_id, PON_GPON_PLOAM_ONU_ID_UNASSIGNED);
	ploam->sn_requested = false;
	ploam->omcc_valid = false;
	ploam->ber_interval_ms = 0;
	ploam->key_index = 0;
}

static void ploam_initial_enter(struct econet_gpon *gpon)
{
	ploam_context_drop(gpon);
	ploam_state_set(gpon, PON_PLOAM_STATE_O1);
	if (gpon->ploam.link)
		ploam_state_set(gpon, PON_PLOAM_STATE_O2);
}

static void ploam_standby_enter(struct econet_gpon *gpon)
{
	ploam_context_drop(gpon);
	ploam_state_set(gpon, PON_PLOAM_STATE_O2);
	if (!gpon->ploam.link)
		ploam_state_set(gpon, PON_PLOAM_STATE_O1);
}

static void ploam_emergency_enter(struct econet_gpon *gpon)
{
	ploam_context_drop(gpon);
	gpon->ploam.disabled = true;
	ploam_state_set(gpon, PON_PLOAM_STATE_O7);
}

static void ploam_tx_count(struct econet_gpon_ploam_stats *stats, u8 msg_id,
			   unsigned int copies)
{
	switch (msg_id) {
	case PON_GPON_PLOAM_UP_ACKNOWLEDGE:
		stats->tx_acknowledge += copies;
		return;
	case PON_GPON_PLOAM_UP_PASSWORD:
		stats->tx_registration += copies;
		break;
	case PON_GPON_PLOAM_UP_ENCRYPTION_KEY:
		stats->tx_key_report += copies;
		break;
	default:
		break;
	}

	stats->tx_ploam += copies;
}

static int ploam_send(struct econet_gpon *gpon, struct pon_gpon_ploam_up *msg,
		      unsigned int copies)
{
	u8 body[PON_GPON_PLOAM_BODY_LEN];
	unsigned int sent;
	int ret;

	msg->onu_id = gpon->ploam.onu_id;
	ret = pon_gpon_ploam_up_build(body, sizeof(body), msg);
	if (ret < 0)
		return ret;

	sent = econet_gpon_hw_ploam_send(gpon, body, copies);
	ploam_tx_count(&gpon->ploam.stats, msg->msg_id, sent);

	return sent < copies ? -ETIMEDOUT : 0;
}

static void ploam_ack_send(struct econet_gpon *gpon, const u8 *body)
{
	struct pon_gpon_ploam_up msg = {
		.msg_id = PON_GPON_PLOAM_UP_ACKNOWLEDGE,
	};

	memcpy(msg.ack.down, body, sizeof(msg.ack.down));
	ploam_send(gpon, &msg, 1);
}

static void ploam_rei_send(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	struct pon_gpon_ploam_up msg = {
		.msg_id = PON_GPON_PLOAM_UP_REI,
	};
	u32 errors;

	if (econet_gpon_bip_errors_get(gpon, &errors))
		return;

	msg.rei.errors = errors - ploam->bip_errors;
	msg.rei.seq = ploam->rei_seq;
	if (ploam_send(gpon, &msg, 1))
		return;

	ploam->bip_errors = errors;
	ploam->rei_seq = (ploam->rei_seq + 1) & PON_GPON_PLOAM_REI_SEQ_MAX;
}

static void ploam_key_send(struct econet_gpon *gpon, u8 frag_index)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	struct pon_gpon_ploam_up msg = {
		.msg_id = PON_GPON_PLOAM_UP_ENCRYPTION_KEY,
		.key = {
			.key_index = ploam->key_index,
			.frag_index = frag_index,
		},
	};

	memcpy(msg.key.fragment,
	       ploam->key + frag_index * PON_GPON_PLOAM_KEY_FRAGMENT_LEN,
	       PON_GPON_PLOAM_KEY_FRAGMENT_LEN);
	ploam_send(gpon, &msg, ECONET_GPON_PLOAM_REPEAT);
}

static bool ploam_serial_match(const struct econet_gpon *gpon, const u8 *sn)
{
	return !memcmp(gpon->ploam.serial, sn, PON_GPON_PLOAM_SN_LEN);
}

static void ploam_ber_start(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	econet_gpon_timer_stop(gpon, ECONET_GPON_TIMER_BER);
	if (!ploam->ber_interval_ms)
		return;

	if (econet_gpon_bip_errors_get(gpon, &ploam->bip_errors))
		return;

	econet_gpon_timer_start(gpon, ECONET_GPON_TIMER_BER,
				ploam->ber_interval_ms);
}

static void ploam_operation_enter(struct econet_gpon *gpon)
{
	gpon->ploam.to1_count = 0;
	econet_gpon_alarm_set(gpon, PON_ALARM_SUF, false);
	ploam_state_set(gpon, PON_PLOAM_STATE_O5);
	econet_gpon_gem_ports_set(gpon, true);
	ploam_ber_start(gpon);
}

static void ploam_overhead_handle(struct econet_gpon *gpon,
				  const struct pon_gpon_ploam_down *msg,
				  const u8 *body, bool first)
{
	if (gpon->tx_unsupported)
		return;

	econet_gpon_hw_overhead_set(gpon, &msg->overhead);
	if (gpon->tx_unsupported)
		return;

	econet_gpon_timer_start(gpon, ECONET_GPON_TIMER_TO1,
				PON_GPON_PLOAM_TO1_MS);
	ploam_state_set(gpon, PON_PLOAM_STATE_O3);
}

static void ploam_burst_length_handle(struct econet_gpon *gpon,
				      const struct pon_gpon_ploam_down *msg,
				      const u8 *body, bool first)
{
	if (!first || gpon->ploam.sn_requested)
		return;

	econet_gpon_hw_burst_length_set(gpon,
					msg->burst_length.preranged_bytes,
					msg->burst_length.ranged_bytes);
}

static void ploam_assign_onu_id_handle(struct econet_gpon *gpon,
				       const struct pon_gpon_ploam_down *msg,
				       const u8 *body, bool first)
{
	u8 onu_id = msg->assign_onu_id.onu_id;

	if (!ploam_serial_match(gpon, msg->assign_onu_id.sn))
		return;

	if (!pon_gpon_ploam_onu_id_is_assignable(onu_id))
		return;

	WRITE_ONCE(gpon->ploam.onu_id, onu_id);
	ploam_state_set(gpon, PON_PLOAM_STATE_O4);
	econet_gpon_hw_onu_id_set(gpon, onu_id);
}

static void ploam_ranging_time_handle(struct econet_gpon *gpon,
				      const struct pon_gpon_ploam_down *msg,
				      const u8 *body, bool first)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	u32 eqd = msg->ranging_time.eqd;

	if (!first || msg->ranging_time.protection)
		return;

	if (ploam->state == PON_PLOAM_STATE_O5) {
		econet_gpon_hw_eqd_adjust(gpon, ploam->eqd, eqd);
		ploam->eqd = eqd;
		return;
	}

	econet_gpon_hw_eqd_set(gpon, eqd);
	ploam->eqd = eqd;
	econet_gpon_timer_stop(gpon, ECONET_GPON_TIMER_TO1);
	econet_gpon_alloc_default_set(gpon, ploam->onu_id);
	ploam_operation_enter(gpon);
}

static void ploam_deactivate_handle(struct econet_gpon *gpon,
				    const struct pon_gpon_ploam_down *msg,
				    const u8 *body, bool first)
{
	ploam_standby_enter(gpon);
}

static void ploam_disable_handle(struct econet_gpon *gpon,
				 const struct pon_gpon_ploam_down *msg,
				 const u8 *body, bool first)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	bool match = ploam_serial_match(gpon, msg->disable_sn.sn);
	u8 code = msg->disable_sn.code;

	if (ploam->state != PON_PLOAM_STATE_O7) {
		if (code == PON_GPON_PLOAM_DISABLE_DENY_ONE && match)
			ploam_emergency_enter(gpon);
		return;
	}

	if (code != PON_GPON_PLOAM_DISABLE_ALLOW_ALL &&
	    !(code == PON_GPON_PLOAM_DISABLE_ALLOW_ONE && match))
		return;

	ploam->disabled = false;
	ploam_standby_enter(gpon);
}

static void ploam_encrypted_port_handle(struct econet_gpon *gpon,
					const struct pon_gpon_ploam_down *msg,
					const u8 *body, bool first)
{
	const struct pon_gpon_ploam_encrypted_port_id *port;

	port = &msg->encrypted_port_id;
	if (!port->valid)
		return;

	if (first &&
	    econet_gpon_port_encrypt(gpon, port->port_id, port->encrypted)) {
		gpon->ploam.repeats = 0;
		return;
	}

	ploam_ack_send(gpon, body);
}

static void ploam_password_handle(struct econet_gpon *gpon,
				  const struct pon_gpon_ploam_down *msg,
				  const u8 *body, bool first)
{
	struct pon_gpon_ploam_up up = {
		.msg_id = PON_GPON_PLOAM_UP_PASSWORD,
	};

	if (!first)
		return;

	memcpy(up.password.password, gpon->ploam.password,
	       sizeof(up.password.password));
	ploam_send(gpon, &up, ECONET_GPON_PLOAM_REPEAT);
}

static int ploam_alloc_change(struct econet_gpon *gpon, u16 alloc_id,
			      u8 type)
{
	if (!pon_gpon_alloc_is_assignable(alloc_id))
		return 0;

	if (type == PON_GPON_PLOAM_ALLOC_GEM)
		return econet_gpon_alloc_assign(gpon, alloc_id);

	econet_gpon_alloc_release(gpon, alloc_id);

	return 0;
}

static void ploam_assign_alloc_handle(struct econet_gpon *gpon,
				      const struct pon_gpon_ploam_down *msg,
				      const u8 *body, bool first)
{
	const struct pon_gpon_ploam_assign_alloc_id *alloc;

	alloc = &msg->assign_alloc_id;
	if (alloc->type != PON_GPON_PLOAM_ALLOC_GEM &&
	    alloc->type != PON_GPON_PLOAM_ALLOC_DEALLOCATE)
		return;

	if (first && ploam_alloc_change(gpon, alloc->alloc_id, alloc->type)) {
		gpon->ploam.repeats = 0;
		return;
	}

	ploam_ack_send(gpon, body);
}

static int ploam_omcc_change(struct econet_gpon *gpon, u16 port,
			     bool activate)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	int ret;

	if (!activate && (!ploam->omcc_valid || ploam->omcc != port))
		return 0;

	if (ploam->omcc_valid && (!activate || ploam->omcc != port)) {
		ret = econet_gpon_omcc_set(gpon, ploam->omcc, false);
		if (ret)
			return ret;

		ploam->omcc_valid = false;
	}

	if (!activate)
		return 0;

	ret = econet_gpon_omcc_set(gpon, port, true);
	if (ret)
		return ret;

	ploam->omcc = port;
	ploam->omcc_valid = true;

	return 0;
}

static void ploam_configure_port_handle(struct econet_gpon *gpon,
					const struct pon_gpon_ploam_down *msg,
					const u8 *body, bool first)
{
	int ret;

	if (first) {
		ret = ploam_omcc_change(gpon, msg->configure_port_id.port_id,
					msg->configure_port_id.activate);
		econet_gpon_omcc_report(gpon);
		if (ret) {
			gpon->ploam.repeats = 0;
			return;
		}
	}

	ploam_ack_send(gpon, body);
}

static void ploam_request_key_handle(struct econet_gpon *gpon,
				     const struct pon_gpon_ploam_down *msg,
				     const u8 *body, bool first)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	if (!first)
		return;

	if (get_random_bytes_wait(ploam->key, sizeof(ploam->key)))
		return;

	econet_gpon_hw_key_load(gpon, ploam->key);
	ploam_key_send(gpon, PON_GPON_PLOAM_KEY_FRAG_FIRST);
	ploam_key_send(gpon, PON_GPON_PLOAM_KEY_FRAG_SECOND);
	ploam->key_index++;
}

static void ploam_key_switch_handle(struct econet_gpon *gpon,
				    const struct pon_gpon_ploam_down *msg,
				    const u8 *body, bool first)
{
	u32 superframe = msg->key_switching_time.superframe;

	if (first)
		econet_gpon_hw_key_switch_set(gpon, superframe);

	ploam_ack_send(gpon, body);
}

static void ploam_ber_interval_handle(struct econet_gpon *gpon,
				      const struct pon_gpon_ploam_down *msg,
				      const u8 *body, bool first)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	if (first) {
		ploam->ber_interval_ms =
			DIV_ROUND_UP_POW2(msg->ber_interval.interval,
					  ECONET_GPON_FRAMES_PER_MS);
		ploam_ber_start(gpon);
	}

	ploam_ack_send(gpon, body);
}

static void ploam_popup_handle(struct econet_gpon *gpon,
			       const struct pon_gpon_ploam_down *msg,
			       const u8 *body, bool first)
{
	econet_gpon_timer_stop(gpon, ECONET_GPON_TIMER_TO2);

	if (pon_gpon_ploam_onu_id_is_broadcast(msg->onu_id)) {
		econet_gpon_hw_eqd_set(gpon, 0);
		econet_gpon_timer_start(gpon, ECONET_GPON_TIMER_TO1,
					PON_GPON_PLOAM_TO1_MS);
		ploam_state_set(gpon, PON_PLOAM_STATE_O4);
		econet_gpon_hw_tx_set(gpon, true);
		return;
	}

	ploam_operation_enter(gpon);
	econet_gpon_hw_tx_set(gpon, true);
}

static void ploam_pon_id_handle(struct econet_gpon *gpon,
				const struct pon_gpon_ploam_down *msg,
				const u8 *body, bool first)
{
}

static void ploam_pee_handle(struct econet_gpon *gpon,
			     const struct pon_gpon_ploam_down *msg,
			     const u8 *body, bool first)
{
	econet_gpon_alarm_set(gpon, PON_ALARM_PEE, true);
	econet_gpon_timer_start(gpon, ECONET_GPON_TIMER_PEE,
				ECONET_GPON_PEE_MS);
}

#define PLOAM_ST(state)		BIT(PON_PLOAM_STATE_##state)
#define PLOAM_ST_RANGED		(PLOAM_ST(O4) | PLOAM_ST(O5) | PLOAM_ST(O6))
#define PLOAM_ST_ANY		GENMASK(PON_PLOAM_STATE_O7, PON_PLOAM_STATE_O1)

static const struct ploam_handler ploam_handlers[] = {
	{
		.msg_id = PON_GPON_PLOAM_DOWN_UPSTREAM_OVERHEAD,
		.handle = ploam_overhead_handle,
		.states = PLOAM_ST(O2),
		.broadcast = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_EXTENDED_BURST_LENGTH,
		.handle = ploam_burst_length_handle,
		.states = PLOAM_ST(O3),
		.broadcast = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_ASSIGN_ONU_ID,
		.handle = ploam_assign_onu_id_handle,
		.states = PLOAM_ST(O3),
		.broadcast = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_RANGING_TIME,
		.handle = ploam_ranging_time_handle,
		.states = PLOAM_ST(O4) | PLOAM_ST(O5),
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_DEACTIVATE,
		.handle = ploam_deactivate_handle,
		.states = PLOAM_ST_RANGED,
		.broadcast = true,
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_DISABLE_SN,
		.handle = ploam_disable_handle,
		.states = PLOAM_ST_ANY,
		.broadcast = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_ENCRYPTED_PORT_ID,
		.handle = ploam_encrypted_port_handle,
		.states = PLOAM_ST(O5),
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_REQUEST_PASSWORD,
		.handle = ploam_password_handle,
		.states = PLOAM_ST(O5),
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_ASSIGN_ALLOC_ID,
		.handle = ploam_assign_alloc_handle,
		.states = PLOAM_ST(O5),
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_CONFIGURE_PORT_ID,
		.handle = ploam_configure_port_handle,
		.states = PLOAM_ST(O5),
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_REQUEST_KEY,
		.handle = ploam_request_key_handle,
		.states = PLOAM_ST(O5),
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_KEY_SWITCHING_TIME,
		.handle = ploam_key_switch_handle,
		.states = PLOAM_ST(O5),
		.broadcast = true,
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_BER_INTERVAL,
		.handle = ploam_ber_interval_handle,
		.states = PLOAM_ST(O5),
		.broadcast = true,
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_POPUP,
		.handle = ploam_popup_handle,
		.states = PLOAM_ST(O6),
		.broadcast = true,
		.directed = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_PON_ID,
		.handle = ploam_pon_id_handle,
		.states = PLOAM_ST_ANY,
		.broadcast = true,
	}, {
		.msg_id = PON_GPON_PLOAM_DOWN_PEE,
		.handle = ploam_pee_handle,
		.states = PLOAM_ST(O5),
		.broadcast = true,
	},
};

static const struct ploam_handler *ploam_handler_get(u8 msg_id)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(ploam_handlers); i++) {
		if (ploam_handlers[i].msg_id == msg_id)
			return &ploam_handlers[i];
	}

	return NULL;
}

static bool ploam_onu_id_match(const struct econet_gpon *gpon, u8 onu_id)
{
	return pon_gpon_ploam_onu_id_is_broadcast(onu_id) ||
	       onu_id == gpon->ploam.onu_id;
}

static bool ploam_addressed(const struct ploam_handler *handler, u8 onu_id)
{
	if (pon_gpon_ploam_onu_id_is_broadcast(onu_id))
		return handler->broadcast;

	return handler->directed;
}

static void ploam_rx_count(struct econet_gpon *gpon,
			   const struct pon_gpon_ploam_down *msg)
{
	struct econet_gpon_ploam_stats *stats = &gpon->ploam.stats;

	stats->rx_ploam++;

	switch (msg->msg_id) {
	case PON_GPON_PLOAM_DOWN_UPSTREAM_OVERHEAD:
	case PON_GPON_PLOAM_DOWN_EXTENDED_BURST_LENGTH:
		stats->rx_burst_profile++;
		break;
	case PON_GPON_PLOAM_DOWN_ASSIGN_ONU_ID:
		stats->rx_assign_onu_id++;
		break;
	case PON_GPON_PLOAM_DOWN_RANGING_TIME:
		stats->rx_ranging_time++;
		break;
	case PON_GPON_PLOAM_DOWN_DEACTIVATE:
		stats->rx_deactivate_onu_id++;
		break;
	case PON_GPON_PLOAM_DOWN_DISABLE_SN:
		if (ploam_serial_match(gpon, msg->disable_sn.sn))
			stats->rx_disable_serial_number++;
		break;
	case PON_GPON_PLOAM_DOWN_REQUEST_PASSWORD:
		stats->rx_request_registration++;
		break;
	case PON_GPON_PLOAM_DOWN_ASSIGN_ALLOC_ID:
		stats->rx_assign_alloc_id++;
		break;
	case PON_GPON_PLOAM_DOWN_REQUEST_KEY:
		stats->rx_key_control++;
		break;
	case PON_GPON_PLOAM_DOWN_PON_ID:
		stats->rx_pon_id++;
		break;
	default:
		break;
	}
}

static bool ploam_repeated(const struct pon_gpon_ploam_down *msg)
{
	return msg->msg_id != PON_GPON_PLOAM_DOWN_PON_ID &&
	       msg->msg_id != PON_GPON_PLOAM_DOWN_PEE;
}

static bool ploam_copy_first(struct econet_gpon_ploam *ploam,
			     const struct pon_gpon_ploam_down *msg,
			     ktime_t rx_time)
{
	s64 age = ktime_ms_delta(rx_time, ploam->last_time);

	if (!ploam_repeated(msg))
		return true;

	if (ploam->repeats && ploam->repeats < ECONET_GPON_PLOAM_REPEAT &&
	    age < ECONET_GPON_PLOAM_COPY_MS &&
	    !memcmp(&ploam->last, msg, sizeof(*msg))) {
		ploam->repeats++;
		return false;
	}

	ploam->last = *msg;
	ploam->last_time = rx_time;
	ploam->repeats = 1;

	return true;
}

void econet_gpon_ploam_rx(struct econet_gpon *gpon, const u8 *body,
			  ktime_t rx_time)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;
	const struct ploam_handler *handler;
	struct pon_gpon_ploam_down msg;
	bool first;
	int err;

	if (!ploam->running)
		return;

	err = pon_gpon_ploam_down_parse(body, PON_GPON_PLOAM_BODY_LEN, &msg);
	if (err && err != -EOPNOTSUPP)
		return;

	if (!ploam_onu_id_match(gpon, msg.onu_id))
		return;

	ploam_rx_count(gpon, &msg);
	if (err)
		return;

	handler = ploam_handler_get(msg.msg_id);
	if (!handler || !ploam_addressed(handler, msg.onu_id))
		return;

	if (!(handler->states & BIT(ploam->state)))
		return;

	first = ploam_copy_first(ploam, &msg, rx_time);
	handler->handle(gpon, &msg, body, first);
}

void econet_gpon_ploam_sn_request(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	if (ploam->running && ploam->state == PON_PLOAM_STATE_O3)
		ploam->sn_requested = true;
}

void econet_gpon_ploam_timeout(struct econet_gpon *gpon,
			       enum econet_gpon_timer timer)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	if (!ploam->running)
		return;

	switch (timer) {
	case ECONET_GPON_TIMER_TO1:
		if (ploam->state != PON_PLOAM_STATE_O3 &&
		    ploam->state != PON_PLOAM_STATE_O4)
			break;

		econet_gpon_alarm_set(gpon, PON_ALARM_SUF, true);
		ploam_standby_enter(gpon);
		if (++ploam->to1_count < ECONET_GPON_TO1_MAX)
			break;

		ploam->to1_count = 0;
		econet_gpon_restart(gpon);
		break;
	case ECONET_GPON_TIMER_TO2:
		if (ploam->state != PON_PLOAM_STATE_O6)
			break;

		ploam_initial_enter(gpon);
		econet_gpon_restart(gpon);
		break;
	case ECONET_GPON_TIMER_BER:
		if (ploam->state != PON_PLOAM_STATE_O5)
			break;

		ploam_rei_send(gpon);
		econet_gpon_timer_start(gpon, ECONET_GPON_TIMER_BER,
					ploam->ber_interval_ms);
		break;
	case ECONET_GPON_TIMER_PEE:
		econet_gpon_alarm_set(gpon, PON_ALARM_PEE, false);
		break;
	default:
		break;
	}
}

void econet_gpon_ploam_link(struct econet_gpon *gpon, bool up)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	if (!ploam->running)
		return;

	ploam->link = up;

	switch (ploam->state) {
	case PON_PLOAM_STATE_O1:
		if (up)
			ploam_state_set(gpon, PON_PLOAM_STATE_O2);
		break;
	case PON_PLOAM_STATE_O2:
	case PON_PLOAM_STATE_O3:
	case PON_PLOAM_STATE_O4:
		if (!up)
			ploam_initial_enter(gpon);
		break;
	case PON_PLOAM_STATE_O5:
		if (up)
			break;

		econet_gpon_hw_tx_set(gpon, false);
		econet_gpon_timer_stop(gpon, ECONET_GPON_TIMER_BER);
		econet_gpon_timer_start(gpon, ECONET_GPON_TIMER_TO2,
					PON_GPON_PLOAM_TO2_MS);
		ploam_state_set(gpon, PON_PLOAM_STATE_O6);
		break;
	default:
		break;
	}
}

void econet_gpon_ploam_disable(struct econet_gpon *gpon)
{
	gpon->ploam.disabled = true;
	WRITE_ONCE(gpon->ploam.state, PON_PLOAM_STATE_O7);
	econet_gpon_state_report(gpon, PON_PLOAM_STATE_O7);
}

void econet_gpon_ploam_start(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	ploam->running = true;
	ploam->link = false;
	ploam->to1_count = 0;
	ploam->repeats = 0;

	if (ploam->disabled)
		ploam_state_set(gpon, PON_PLOAM_STATE_O7);
	else
		ploam_state_set(gpon, PON_PLOAM_STATE_O1);
}

void econet_gpon_ploam_stop(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	ploam->link = false;

	switch (ploam->state) {
	case PON_PLOAM_STATE_O2:
	case PON_PLOAM_STATE_O3:
	case PON_PLOAM_STATE_O4:
		ploam_initial_enter(gpon);
		break;
	case PON_PLOAM_STATE_O5:
	case PON_PLOAM_STATE_O6:
		ploam_standby_enter(gpon);
		break;
	default:
		break;
	}

	ploam->running = false;
}

void econet_gpon_ploam_stats_get(struct econet_gpon *gpon,
				 struct pon_tc_stats *stats)
{
	const struct econet_gpon_ploam_stats *src = &gpon->ploam.stats;
	struct pon_ploam_ds_stats *ds = &stats->ploam_ds;
	struct pon_ploam_us_stats *us = &stats->ploam_us;

	ds->rx_ploam = src->rx_ploam;
	ds->rx_burst_profile = src->rx_burst_profile;
	ds->rx_ranging_time = src->rx_ranging_time;
	ds->rx_deactivate_onu_id = src->rx_deactivate_onu_id;
	ds->rx_disable_serial_number = src->rx_disable_serial_number;
	ds->rx_request_registration = src->rx_request_registration;
	ds->rx_assign_alloc_id = src->rx_assign_alloc_id;
	ds->rx_key_control = src->rx_key_control;
	ds->rx_assign_onu_id = src->rx_assign_onu_id;

	us->tx_ploam = src->tx_ploam +
		       (u32)atomic_read(&src->tx_dying_gasp);
	us->tx_registration = src->tx_registration;
	us->tx_key_report = src->tx_key_report;
	us->tx_acknowledge = src->tx_acknowledge;
}

void econet_gpon_ploam_init(struct econet_gpon *gpon)
{
	struct econet_gpon_ploam *ploam = &gpon->ploam;

	ploam->state = PON_PLOAM_STATE_O1;
	ploam->onu_id = PON_GPON_PLOAM_ONU_ID_UNASSIGNED;
}
