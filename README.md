# FakeFlow（openwrt-fakeflow）

FakeFlow OpenWrt 插件源码仓库：守护进程 `fakeflow` + LuCI 应用 `luci-app-fakeflow`。

## 目录

```
fakeflow/            守护进程包（ebpf/ + files/ + tests/，自带源码）
luci-app-fakeflow/   LuCI 应用包（htdocs/ + root/ + po/）
```

仓库根即 feed 根：`src-git <feed> <url>` 一行接入 `feeds.conf.default`，由官方 buildroot 编成 25.x 的 `.apk`。

## 约定

- 配置唯一来源是 UCI `/etc/config/fakeflow`，字段契约以 daemon `fakeflow check` 与 `luci-app-fakeflow` 的实现为准。
- 改完前端跑 `node --check` 与 `node fakeflow/tests/luci/*.test.cjs`；C / eBPF 本机可编，**加载与 TC 只能在设备上验**。
