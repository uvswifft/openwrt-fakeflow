# SPDX-License-Identifier: GPL-2.0-only
#
# fakeflow —— TC/eBPF TCP/UDP 伪装注入守护进程（OpenWrt 25.x / apk）
#
# 源码就在本目录（ebpf/、files/），不做下载：Build/Prepare 只拷贝，
# Build/Compile 直接用目标编译器 + clang(BPF) 产出两个文件：
#   fakeflow           用户态守护进程（/usr/sbin/fakeflow）
#   fakeflow.bpf.o     TC 分类器对象（/usr/lib/fakeflow/fakeflow.bpf.o）
#
include $(TOPDIR)/rules.mk

PKG_NAME:=fakeflow
PKG_VERSION:=1.0_beta9
PKG_RELEASE:=1

# LICENSE 文件是 GPL-2.0 全文，源码 SPDX 头也都是 GPL-2.0-only。
PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE
PKG_MAINTAINER:=FakeFlow maintainers <fakeflow-fbd777@users.noreply.github.com>

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)-$(PKG_VERSION)
PKG_BUILD_PARALLEL:=1
PKG_BUILD_FLAGS:=no-lto
PKG_BUILD_DEPENDS:=bpf-headers

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/bpf.mk

define Package/fakeflow
  SECTION:=net
  CATEGORY:=Network
  TITLE:=TCP/UDP fake payload injector (TC/eBPF)
  URL:=https://github.com/fakeflow-fbd777/openwrt-fakeflow
  # 显式依赖：链接/运行/内核三块都写死，不靠隐式继承。
  #   libbpf/libelf/zlib  —— 直接 -lbpf -lelf -lz 链接
  #   tc-full/ip-full      —— 运行时 tc/ip 挂载 clsact、建 dummy/tun
  #   kmod-sched-core      —— clsact qdisc、act_* 基础动作
  #   kmod-sched-bpf       —— cls_bpf / act_bpf
  DEPENDS:=+libuci +libbpf +libelf +zlib +tc-full +ip-full +kmod-sched-core +kmod-sched-bpf +kmod-dummy +kmod-tun $(BPF_DEPENDS)
endef

define Package/fakeflow/description
 TC/eBPF TCP/UDP fake payload injector. A daemon watches the configured
 interfaces, builds fake packets from the configured template pool and
 injects them on the handshake / early UDP window. Configuration lives in
 UCI (/etc/config/fakeflow) directly at start/reload and parses it in place (no TOML layer).
 Kernel must provide BPF, clsact, sched-bpf and dummy support (TUN for L3).
endef

define Package/fakeflow/conffiles
/etc/config/fakeflow
endef

# 只拷源码树；配置模板在 files/fakeflow.config，随包安装到 /etc/config/。
define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./ebpf $(PKG_BUILD_DIR)/
	$(CP) ./files $(PKG_BUILD_DIR)/
	$(CP) ./LICENSE $(PKG_BUILD_DIR)/
endef

# BPF 对象走 OpenWrt 标准 bpf.mk（$(CLANG)/$(LLVM_OPT)/$(LLVM_DIS)/$(LLVM_LLC)/
# $(LLVM_STRIP)，由 bpf-headers 提供内核头文件）；不用 CompileBPF 是因为它固定
# llvm-opt -O2，会让 load_chunk 的边界证明被优化掉、6.12 verifier 报零长度读，
# 与主线 tcp-in-udp 包同样改用 -O1 分步（流程与 bpf.mk 一致）。
BPF_SRC:=$(PKG_BUILD_DIR)/ebpf/bpf/observer.bpf.c
BPF_OBJ:=$(PKG_BUILD_DIR)/fakeflow.bpf.o

define Build/Compile
	$(CLANG) -g -target $(BPF_ARCH)-linux-gnu $(BPF_CFLAGS) \
		-I$(PKG_BUILD_DIR)/ebpf/include -I$(PKG_BUILD_DIR)/ebpf/bpf \
		-c $(BPF_SRC) -o $(BPF_SRC:.c=.bc)
	$(LLVM_OPT) -O1 -mtriple=$(BPF_TARGET) < $(BPF_SRC:.c=.bc) > $(BPF_SRC:.c=.opt)
	$(LLVM_DIS) < $(BPF_SRC:.c=.opt) > $(BPF_SRC:.c=.S)
	$(LLVM_LLC) -march=$(BPF_TARGET) -mcpu=v3 -filetype=obj -o $(BPF_OBJ) < $(BPF_SRC:.c=.S)
	$(LLVM_STRIP) --strip-debug $(BPF_OBJ)
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_CPPFLAGS) \
		-DFF_RUNTIME_DIR='"/run/fakeflow"' \
		-I$(PKG_BUILD_DIR)/ebpf/include \
		$(PKG_BUILD_DIR)/ebpf/user/*.c \
		-o $(PKG_BUILD_DIR)/fakeflow \
		$(TARGET_LDFLAGS) -lbpf -lelf -lz -luci
endef

define Package/fakeflow/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/fakeflow $(1)/usr/sbin/fakeflow
	$(INSTALL_DIR) $(1)/usr/lib/fakeflow
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/fakeflow.bpf.o $(1)/usr/lib/fakeflow/fakeflow.bpf.o
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/files/fakeflow.init $(1)/etc/init.d/fakeflow
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) $(PKG_BUILD_DIR)/files/fakeflow.config $(1)/etc/config/fakeflow
	$(INSTALL_DIR) $(1)/etc/fakeflow/payloads
	chmod 0700 $(1)/etc/fakeflow/payloads
endef

# /etc/fakeflow/payloads 是 daemon 的自定义载荷目录：
# 目标机上手工放文件（scp / LuCI 文件传输）时目录必须已存在，升级时也不能被清掉。
define Package/fakeflow/postinst
#!/bin/sh
[ -n "$$IPKG_INSTROOT" ] && exit 0
mkdir -p /etc/fakeflow/payloads
chmod 0700 /etc/fakeflow/payloads
# 默认开机自启：装完把 init 脚本 enable（服务是否真的拉起仍由 main.enabled 决定，
# 且 daemon 拒绝把 TC 挂到默认路由/管理口）。
/etc/init.d/fakeflow enable 2>/dev/null
exit 0
endef

# 卸载只删自己建的空目录，用户上传的载荷文件保留。
define Package/fakeflow/postrm
#!/bin/sh
[ -n "$$IPKG_INSTROOT" ] && exit 0
rmdir /etc/fakeflow/payloads 2>/dev/null
rmdir /etc/fakeflow 2>/dev/null
exit 0
endef

$(eval $(call BuildPackage,fakeflow))
