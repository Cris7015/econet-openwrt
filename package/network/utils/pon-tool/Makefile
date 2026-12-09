#
# Copyright (C) 2026 John Crispin <john@phrozen.org>
#
# This is free software, licensed under the GNU General Public License v2.
#

include $(TOPDIR)/rules.mk

PKG_NAME:=pon-tool
PKG_RELEASE:=9

PKG_SOURCE_PROTO:=git
PKG_SOURCE_URL:=https://github.com/blogic/pon-tool.git
PKG_SOURCE_DATE:=2026-12-09
PKG_SOURCE_VERSION:=aec8acd37daa667d7d2cebd936f9d79353e3d04a
PKG_MIRROR_HASH:=55c2c3c815d9800de70435960da489d7d9dc46949542823bb9a00a5d02334fba

PKG_LICENSE:=GPL-2.0-only
PKG_MAINTAINER:=John Crispin <john@phrozen.org>

PKG_BUILD_DEPENDS:=pon-headers

include $(INCLUDE_DIR)/package.mk

define Package/pon-tool
  SECTION:=net
  CATEGORY:=Network
  TITLE:=CLI for the net/pon subsystem
  DEPENDS:=+libpon +libomci-apply
endef

define Package/pon-tool/description
 Talks to the kernel PON subsystem over its generic netlink family:
 the device and its identity, T-CONTs, GEM ports and their network
 devices, classifier rules, alarms, the counters of the GEM ports and of
 the FEC, a live monitor of the notifications, and the OMCI channel.
endef

TARGET_CFLAGS += -I$(STAGING_DIR)/usr/include -I$(STAGING_DIR)/usr/include/libnl-tiny \
	-Wall -Wextra -Wno-unused-parameter

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra -Wno-unused-parameter \
		-Wno-missing-field-initializers $(TARGET_LDFLAGS) \
		-o $(PKG_BUILD_DIR)/pon $(PKG_BUILD_DIR)/pon-tool/pon.c \
		-lomci-apply -lpon
endef

define Package/pon-tool/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/pon $(1)/usr/sbin/pon
endef

$(eval $(call BuildPackage,pon-tool))
