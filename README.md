# FakeFlow（openwrt-fakeflow）

FakeFlow 是面向 OpenWrt 25.x 的 feed，包含 TC/eBPF 守护进程 `fakeflow` 和 LuCI 应用 `luci-app-fakeflow`。项目基于 [lilu0826/fake-flow](https://github.com/lilu0826/fake-flow) 改写，沿用其 TC/eBPF 注入实现及 GPL-2.0-only 许可；本仓库将配置改为直接读取 UCI，适配 OpenWrt 打包，并重写 LuCI 页面。

## 项目结构

- `fakeflow/`：daemon、eBPF 程序、procd init 与默认 UCI 配置。
- `luci-app-fakeflow/`：LuCI 页面、rpcd ucode 插件、ACL、菜单和中文翻译。
- `tests/`：Node.js 源码契约和页面桩测试。
- `scripts/check.sh`：本地检查入口。

## 编译和安装

在 OpenWrt 25.12 源码树中接入：

```sh
echo "src-git fakeflow https://github.com/uvswifft/openwrt-fakeflow.git" >> feeds.conf.default
./scripts/feeds update fakeflow
./scripts/feeds install -a -p fakeflow
./scripts/feeds update luci
./scripts/feeds install -a -p luci
make defconfig
make package/fakeflow/compile V=s
make package/luci-app-fakeflow/compile V=s
```

选包可用 `make menuconfig`，或在 `.config` 中设置 `CONFIG_PACKAGE_fakeflow=y` 和 `CONFIG_PACKAGE_luci-app-fakeflow=y` 后运行 `make defconfig`。构建依赖和产物路径见根 README 与 `fakeflow/README.md`。

设备安装：

```sh
apk update
apk add fakeflow luci-app-fakeflow luci-i18n-fakeflow-zh-cn
uci set fakeflow.main.enabled='1'
uci commit fakeflow
/etc/init.d/fakeflow reload
```

将 `/etc/config/fakeflow` 中监听接口的 `name` 改成设备实际 WAN/监听口。服务默认关闭。LuCI 页面位于 **服务 → FakeFlow**。

## 管理口保护

`injection.allow_management` 默认 `0`。设为 `1` 会允许 daemon 挂载到默认路由接口，可能导致远程管理中断；只应在确认接口配置并准备好本地恢复途径时启用。配置示例：

```sh
uci set fakeflow.injection.allow_management='1'
uci commit fakeflow
/etc/init.d/fakeflow reload
```

## 配置文档

完整 UCI 字段表、命令行与 rpcd 方法见根 README 和 `fakeflow/README.md`。LuCI 英文 msgid 源为 `luci-app-fakeflow/po/templates/fakeflow.pot`，中文译文位于 `po/zh_Hans/fakeflow.po`。

## 开发

运行 `./scripts/check.sh` 检查脚本/JavaScript 语法、文档字段和翻译一致性，并运行 Node 测试。此检查不替代 OpenWrt 构建，也不验证目标设备上的 eBPF/TC 行为。

贡献流程见 [CONTRIBUTING.md](CONTRIBUTING.md)，安全问题报告方式见 [SECURITY.md](SECURITY.md)。

## 许可

GPL-2.0-only，见 [LICENSE](LICENSE)。
