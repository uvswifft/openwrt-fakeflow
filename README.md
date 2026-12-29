# FakeFlow（openwrt-fakeflow）

FakeFlow OpenWrt 插件源码仓库：守护进程 `fakeflow` + LuCI 应用 `luci-app-fakeflow`。

本项目基于 [lilu0826/fake-flow](https://github.com/lilu0826/fake-flow) 改写，沿用其 TC/eBPF 注入实现与 GPL-2.0-only 许可；
本仓库的改动主要是配置改走 UCI `/etc/config/fakeflow`（去 TOML）、打包为 OpenWrt 25.x feed（daemon + LuCI 应用）与页面重写。

## 目录

```
fakeflow/            守护进程包（ebpf/ + files/，自带源码）
luci-app-fakeflow/   LuCI 应用包（htdocs/ + root/ + po/）
```

仓库根即 feed 根：`src-git` 一行接入 `feeds.conf.default`，由官方 buildroot 编成 25.x 的 `.apk`。

## 用 feeds.conf.default 编译

以 OpenWrt 25.12 源码树（`~/openwrt`，x86_64 示例）为例：

```sh
# 1. 接入 feed（仓库根就是 feed 根，两个包都在这一行里）
echo "src-git fakeflow https://github.com/uvswifft/openwrt-fakeflow.git" >> feeds.conf.default
./scripts/feeds update fakeflow
./scripts/feeds install -a -p fakeflow

# 2. luci-app-fakeflow 的 Makefile 走 $(TOPDIR)/feeds/luci/luci.mk，
#    所以 luci feed 必须先装好（已装可跳过）
./scripts/feeds update luci
./scripts/feeds install -a -p luci

# 3. 选中要编的包
make defconfig          # 或 make menuconfig 确认：
                        #   Network      -> fakeflow
                        #   LuCI         -> Applications -> luci-app-fakeflow
                        #   LuCI         -> Translations -> luci-i18n-fakeflow-zh-cn
#    等价的 .config 写法（写完再 make defconfig 展开依赖）：
#    echo "CONFIG_PACKAGE_fakeflow=y" >> .config
#    echo "CONFIG_PACKAGE_luci-app-fakeflow=y" >> .config

# 4. 编译（可分开编）
make package/fakeflow/compile V=s
make package/luci-app-fakeflow/compile V=s
# 产物：bin/packages/<arch>/fakeflow/fakeflow-*.apk
#       bin/packages/<arch>/fakeflow/luci-app-fakeflow-*.apk
#       bin/packages/all/luci-i18n-fakeflow-zh-cn-*.apk
```

依赖说明：
- `fakeflow` 需要 BPF 工具链与 `bpf-headers`（`PKG_BUILD_DEPENDS:=bpf-headers`，`DEPENDS` 已写 `$(BPF_DEPENDS)`）；菜单里同时要选上 `Global build settings → Advanced configuration → Enable basic BPF toolchain`（或让包依赖自动选中）。运行时依赖已列在 Makefile：`libuci/libbpf/libelf/zlib`、`tc-full/ip-full`、`kmod-sched-core/sched-bpf/dummy/tun`。
- 首次编译前记得 `make tools/install -s` / `make toolchain/install -s`（由 SDK 或 `make world` 自然带出）。
- 只改代码要复验时：`make package/fakeflow/compile V=s`（增量），改前端只需编 luci 包；需要干净重编加 `package/<name>/{clean,compile}`。

## 约定

- 配置唯一来源是 UCI `/etc/config/fakeflow`，字段契约以 daemon `fakeflow check` 与 `luci-app-fakeflow` 的实现为准。
- 前端改动跑 `node --check`；C / eBPF 本机可编，**加载与 TC 只能在设备上验**。
