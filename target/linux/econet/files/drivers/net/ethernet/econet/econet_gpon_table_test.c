// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 John Crispin <john@phrozen.org>
 */

#define econet_gpon_alloc_assign	t_gpon_alloc_assign
#define econet_gpon_alloc_release	t_gpon_alloc_release
#define econet_gpon_alloc_default_set	t_gpon_alloc_default_set
#define econet_gpon_alloc_flush		t_gpon_alloc_flush
#define econet_gpon_port_encrypt	t_gpon_port_encrypt
#define econet_gpon_encrypt_flush	t_gpon_encrypt_flush
#define econet_gpon_omcc_set		t_gpon_omcc_set
#define econet_gpon_gem_ports_set	t_gpon_gem_ports_set
#define econet_gpon_restart		t_gpon_restart

#include <kunit/test.h>
#include <linux/module.h>

#include "econet_gpon_table.c"

#define T_PORT_ID	0x123

struct t_fake {
	unsigned int restarts;
	bool encrypted;
	bool valid;
};

static struct t_fake *t_fake;

void econet_gpon_restart(struct econet_gpon *gpon)
{
	t_fake->restarts++;
}

int econet_gpon_hw_omcc_set(struct econet_gpon *gpon, u16 port, bool on)
{
	return 0;
}

int econet_gpon_hw_gem_set(struct econet_gpon *gpon, u16 port, bool valid,
			   bool encrypted)
{
	t_fake->valid = valid;
	t_fake->encrypted = encrypted;

	return 0;
}

int econet_gpon_hw_gem_base_set(struct econet_gpon *gpon, unsigned int block,
				u16 base)
{
	return 0;
}

int econet_gpon_hw_gem_stats_take(struct econet_gpon *gpon, u16 port,
				  struct pon_gem_stats *stats)
{
	return 0;
}

int econet_gpon_hw_tcont_set(struct econet_gpon *gpon, unsigned int slot,
			     u16 alloc_id, bool valid)
{
	return 0;
}

static void t_encrypted_expect(struct kunit *test, struct econet_gpon *gpon,
			       bool want)
{
	bool encrypted = !want;

	KUNIT_ASSERT_EQ(test, econet_gpon_gem_encrypted(gpon->pdev, T_PORT_ID,
							&encrypted), 0);
	KUNIT_EXPECT_EQ(test, encrypted, want);
	KUNIT_EXPECT_EQ(test, t_fake->valid && t_fake->encrypted, want);
}

static void gpon_table_encrypted_test(struct kunit *test)
{
	const struct pon_gem_cfg cfg = { .id = T_PORT_ID };
	struct econet_gpon *gpon;

	t_fake = kunit_kzalloc(test, sizeof(*t_fake), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, t_fake);
	gpon = kunit_kzalloc(test, sizeof(*gpon), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, gpon);
	gpon->pdev = kunit_kzalloc(test, sizeof(*gpon->pdev), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, gpon->pdev);
	gpon->pdev->drv_priv = gpon;
	econet_gpon_tables_init(gpon);

	econet_gpon_gem_ports_set(gpon, true);
	KUNIT_ASSERT_EQ(test, econet_gpon_gem_add(gpon->pdev, &cfg, NULL), 0);
	t_encrypted_expect(test, gpon, false);

	KUNIT_EXPECT_EQ(test, econet_gpon_port_encrypt(gpon, T_PORT_ID, true),
			0);
	t_encrypted_expect(test, gpon, true);

	econet_gpon_gem_ports_set(gpon, false);
	t_encrypted_expect(test, gpon, false);
	KUNIT_EXPECT_EQ(test, t_fake->restarts, 0);

	econet_gpon_tables_exit(gpon);
}

static struct kunit_case gpon_table_test_cases[] = {
	KUNIT_CASE(gpon_table_encrypted_test),
	{}
};

static struct kunit_suite gpon_table_test_suite = {
	.name = "econet_gpon_table",
	.test_cases = gpon_table_test_cases,
};

kunit_test_suite(gpon_table_test_suite);

MODULE_DESCRIPTION("KUnit tests for the EcoNet EN751221 GPON port table");
MODULE_LICENSE("GPL");
