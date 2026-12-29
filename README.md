# FakeFlow（openwrt-fakeflow）

本目录是 FakeFlow OpenWrt 插件的源码仓库：守护进程 `fakeflow` + LuCI 应用 `luci-app-fakeflow`。

## 文档

| 文件 | 作用 |
|---|---|
| `docs/schema-v2.md` | UCI / UCI 直读解析 / rpcd 前后端契约（唯一接口定义） |
| `fakeflow/README.md` | 守护进程结构、运行方式与配置入口 |
| `luci-app-fakeflow/README.md` | LuCI 应用结构 |

## 目录

```
fakeflow/            守护进程包（ebpf/ + files/ + tests/，自带源码）
luci-app-fakeflow/   LuCI 应用包（htdocs/ + root/ + po/）
docs/                配置契约
scripts/             check.sh（本地校验）、deploy-lab.sh（测试机直铺部署）
```

仓库根即 feed 根：`src-git <feed> <url>` 一行接入 `feeds.conf.default`，由官方 buildroot 编成 25.x 的 `.apk`。

## 约定

- 字段与接口以 `docs/schema-v2.md` 为准。
- 改完跑 `sh scripts/check.sh`（`node --check` + `node fakeflow/tests/luci/*.test.cjs` + `check_no_drop.sh`）；C / eBPF 本机可编，**加载与 TC 只能在设备上验**。
- 文档与实现冲突时以实现为准，并在当轮修正文档。
