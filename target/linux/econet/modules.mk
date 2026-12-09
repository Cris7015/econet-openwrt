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
