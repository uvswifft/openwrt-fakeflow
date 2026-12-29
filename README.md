# fake-flow 开发基准（fakeflow-dev）

本目录是 fake-flow 改造的**唯一权威目标与规范**。动代码前先读这里，不要凭记忆。

## 文档

| 文件 | 作用 |
|---|---|
| `fakeflow-requirements.md` | 需求：打包目标 G1、R1–R5、约束与默认值、验收清单、明确不做 |
| `docs/schema-v2.md` | UCI / UCI 直读解析 / rpcd 前后端契约（唯一接口定义） |
| `docs/openwrt-plugin-development.md` | 开发与打包规范：包 Makefile、LuCI 应用结构、procd、rpcd、验证路径（对齐 OpenWrt 主线） |
| `fakeflow-migration-plan.md` | fakesip + fakehttp → fake-flow 的生产迁移与回滚清单 |
| `docs/network-safety-review.md` | 2026-12-28 测试机失联复盘与安全修复记录（N1–N5） |
| `PROGRESS.md` | 当前实现状态、验证结论与注意事项 |

## 目录

```
fakeflow/           守护进程包（ebpf/ + files/ + tests/，自带源码）
luci-app-fakeflow/             LuCI 应用包（htdocs/ + root/ + po/）
docs/                    契约、开发规范、安全复盘
```

仓库根即 feed 根：`src-git <feed> <url>` 一行接入 `feeds.conf.default`，由官方 buildroot 编成 25.x 的 `.apk`。

## 约定

- 页面用 LuCI 原生 CBI（`form.Map` / `GridSection` / `DynamicList` / `Flag` / `ListValue` / `Value`），**不自造 CSS、不产出预览 HTML**；排版由主题决定。
- 字段与交互以 `fakeflow-requirements.md` + `docs/schema-v2.md` 为准。
- 改完跑：`node --check`、`node fakeflow/tests/luci/luci_view.test.cjs`、`node fakeflow/tests/luci/view_render.test.cjs`；C / eBPF 本机可编（gcc/clang 已装），**加载与 TC 只能在设备上验**。
- 文档与实现冲突时以实现为准，并在当轮修正文档。
