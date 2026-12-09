#
# Copyright (C) 2026 John Crispin <john@phrozen.org>
#
# This is free software, licensed under the GNU Lesser General Public
# License v2.1.
#

include $(TOPDIR)/rules.mk

PKG_NAME:=libomci-apply
PKG_RELEASE:=3

PKG_SOURCE_PROTO:=git
PKG_SOURCE_URL:=https://github.com/blogic/omcid.git
PKG_SOURCE_DATE:=2026-12-09
PKG_SOURCE_VERSION:=b3c4604adb55e2197bab573ecafdf4f13400196d
PKG_MIRROR_HASH:=bb1c01d373161b1dcbf6a83a7ac90d99bd35fc249d5ed0cc8149fb0d9b404899

PKG_LICENSE:=LGPL-2.1-only
PKG_MAINTAINER:=John Crispin <john@phrozen.org>
PKG_BUILD_DEPENDS:=pon-headers
PKG_BUILD_PARALLEL:=1
CMAKE_INSTALL:=1
CMAKE_SOURCE_SUBDIR:=libomci-apply
CMAKE_BINARY_SUBDIR:=build

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/cmake.mk

TARGET_CFLAGS += -I$(STAGING_DIR)/usr/include/libnl-tiny -I$(STAGING_DIR)/usr/include

define Package/libomci-apply
  SECTION:=libs
  CATEGORY:=Libraries
  TITLE:=Kernel calls of an OMCI stack
  DEPENDS:=+libpon +libnl-tiny
  ABI_VERSION:=0
endef

define Package/libomci-apply/description
 What an OMCI stack asks of the Linux kernel beside the pon family: the
 qdiscs and flower filters of traffic control; the link dump; the link
 modes and counters of ethtool. One call per kernel object. The library
 keeps no record of what it sent, runs no event loop and logs nothing.
endef

define Package/libomci-apply/install
	$(INSTALL_DIR) $(1)/usr/lib
	$(CP) $(PKG_INSTALL_DIR)/usr/lib/libomci-apply.so.* $(1)/usr/lib/
endef

$(eval $(call BuildPackage,libomci-apply))
