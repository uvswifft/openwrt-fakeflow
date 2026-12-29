# FakeFlow（openwrt-fakeflow）

FakeFlow OpenWrt 插件源码仓库：守护进程 `fakeflow` + LuCI 应用 `luci-app-fakeflow`。

本项目基于 [lilu0826/fake-flow](https://github.com/lilu0826/fake-flow) 改写，沿用其 TC/eBPF 注入实现与 GPL-2.0-only 许可；
本仓库的改动主要是配置改走 UCI `/etc/config/fakeflow`（去 TOML）、打包为 OpenWrt 25.x feed（daemon + LuCI 应用）与页面重写。

## 目录

```
fakeflow/            守护进程包（ebpf/ + files/，自带源码）
luci-app-fakeflow/   LuCI 应用包（htdocs/ + root/ + po/）
```

仓库根即 feed 根：`src-git <feed> <url>` 一行接入 `feeds.conf.default`，由官方 buildroot 编成 25.x 的 `.apk`。

## 约定

- 配置唯一来源是 UCI `/etc/config/fakeflow`，字段契约以 daemon `fakeflow check` 与 `luci-app-fakeflow` 的实现为准。
- 前端改动跑 `node --check`；C / eBPF 本机可编，**加载与 TC 只能在设备上验**。
