#
# Copyright (C) 2026 John Crispin <john@phrozen.org>
#
# This is free software, licensed under the GNU Lesser General Public
# License v2.1.
#

include $(TOPDIR)/rules.mk

PKG_NAME:=libpon
PKG_RELEASE:=10

PKG_SOURCE_PROTO:=git
PKG_SOURCE_URL:=https://github.com/blogic/pon-tool.git
PKG_SOURCE_DATE:=2026-12-09
PKG_SOURCE_VERSION:=aec8acd37daa667d7d2cebd936f9d79353e3d04a
PKG_MIRROR_HASH:=d40a5c6a8af92769211dcc28b6f943469998dc1629b888e510d08b635048e9ae

PKG_LICENSE:=LGPL-2.1-only
PKG_MAINTAINER:=John Crispin <john@phrozen.org>
PKG_BUILD_DEPENDS:=pon-headers
PKG_BUILD_PARALLEL:=1
CMAKE_INSTALL:=1
CMAKE_SOURCE_SUBDIR:=libpon

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/cmake.mk

TARGET_CFLAGS += -I$(STAGING_DIR)/usr/include/libnl-tiny -I$(STAGING_DIR)/usr/include

define Package/libpon
  SECTION:=libs
  CATEGORY:=Libraries
  TITLE:=Client library for the net/pon generic netlink family
  DEPENDS:=+libnl-tiny
  ABI_VERSION:=1
endef

define Package/libpon/description
 Requests on the objects of the kernel PON subsystem, its decoded
 notifications, the gem link kind, and the names of its values. It runs
 no event loop and logs nothing, so any daemon or tool can use it.
endef

define Package/libpon/install
	$(INSTALL_DIR) $(1)/usr/lib
	$(CP) $(PKG_INSTALL_DIR)/usr/lib/libpon.so.* $(1)/usr/lib/
endef

$(eval $(call BuildPackage,libpon))
