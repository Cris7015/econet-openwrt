# SPDX-License-Identifier: GPL-2.0-only

define KernelPackage/pon
  SUBMENU:=$(NETWORK_DEVICES_MENU)
  TITLE:=PON ONU support
  DEPENDS:=@TARGET_econet +kmod-lib-crc8
  KCONFIG:=CONFIG_PON
  FILES:=$(LINUX_DIR)/net/pon/pon.ko
  AUTOLOAD:=$(call AutoProbe,pon)
endef

define KernelPackage/pon/description
 The net/pon core: the netlink family, the OMCI and GEM port network
 devices, and the objects a PON MAC driver programs.
endef

$(eval $(call KernelPackage,pon))

define KernelPackage/en751221-eth
  SUBMENU:=$(NETWORK_DEVICES_MENU)
  TITLE:=EcoNet EN751221 Ethernet driver
  DEPENDS:=@TARGET_econet_en751221 +kmod-pon
  CONFLICTS:=kmod-econet-eth
  KCONFIG:= \
	CONFIG_NET_VENDOR_ECONET=y \
	CONFIG_NET_ECONET_EN751221_ETH
  FILES:=$(LINUX_DIR)/drivers/net/ethernet/econet/en751221-eth.ko
  AUTOLOAD:=$(call AutoLoad,90,en751221-eth)
endef

define KernelPackage/en751221-eth/description
 The Ethernet driver of the EcoNet EN751221 SoC family. It serves the
 internal switch and is the conduit of a PON MAC driver.
endef

$(eval $(call KernelPackage,en751221-eth))
