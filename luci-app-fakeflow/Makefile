# SPDX-License-Identifier: GPL-2.0-only
#
# luci-app-fakeflow —— LuCI 前端 + rpcd 后端（OpenWrt 25.x / apk）
#
# 用 luci.mk 统一收口：htdocs/ → /www/luci-static/、root/ → /、
# po/zh_Hans/fakeflow.po → 自动产出 luci-i18n-fakeflow-zh-cn 包，
# 不需要手写 Build/Compile 与 install 配方（手写会和 luci.mk 的
# Package/<name>/install 冲突，只有后者生效）。
#
include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-fakeflow
PKG_VERSION:=1.0_beta10
PKG_RELEASE:=1

PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE
# luci.mk 的 Package 元数据读 LUCI_MAINTAINER/LUCI_URL（不读 PKG_MAINTAINER）。
LUCI_MAINTAINER:=uvswifft <uvswifft@users.noreply.github.com>
LUCI_URL:=https://github.com/uvswifft/openwrt-fakeflow

LUCI_TITLE:=LuCI support for FakeFlow
LUCI_DESCRIPTION:=Configure and control FakeFlow (TC/eBPF TCP/UDP fake payload injector).
LUCI_PKGARCH:=all
# 显式依赖：luci-base（含 LuCI 运行时）+ rpcd-mod-ucode（ucode rpcd 插件）+ 守护进程包。
# 不再需要 jshn/jsonfilter。
LUCI_DEPENDS:=+luci-base +fakeflow +rpcd-mod-ucode +ucode +ucode-mod-fs +ucode-mod-uci +ucode-mod-ubus
# i18n 子包版本用 PKG_VERSION，避免无 git 元数据的 feed 里退成 0
PKG_PO_VERSION:=$(PKG_VERSION)
# postinst 用 luci.mk 默认（清 /tmp/luci-indexcache.* 与 /tmp/luci-modulecache/ 并 reload rpcd）

# luci.mk 提供 Build/Compile、Package/.../install 与 i18n 子包，放在最后 include。
# 安装映射（luci.mk 的标准目录约定）：
#   htdocs/luci-static/resources/view/fakeflow.js   → /www/luci-static/resources/view/
#   htdocs/luci-static/resources/fakeflow/config.js → /www/luci-static/resources/fakeflow/
#   root/usr/share/rpcd/ucode/luci.fakeflow          → /usr/share/rpcd/ucode/（rpcd-mod-ucode 插件）
#   root/usr/share/rpcd/acl.d/*.json                → /usr/share/rpcd/acl.d/
#   root/usr/share/luci/menu.d/*.json               → /usr/share/luci/menu.d/
#   po/zh_Hans/fakeflow.po                          → luci-i18n-fakeflow-zh-cn (.lmo)
# 路径按「luci feed 已安装（./scripts/feeds install -a -p luci）」的默认位置。
include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
# （上面这行只是签名注释：include/scan.mk 用 grep 'call BuildPackage' 发现包目录，
#   真正的 BuildPackage 调用在 luci.mk 内部。）
