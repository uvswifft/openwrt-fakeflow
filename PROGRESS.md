# PROGRESS — FakeFlow 当前状态

> 历史阶段记录（P1–P6、config-gen / 落盘 TOML / rpcd validate·save·action / 自造页签等
> 已废弃方案）已清理，本文件只保留与当前代码一致的结论。

## 1. 当前实现

| 部分 | 位置 | 说明 |
|---|---|---|
| 守护进程 `fakeflow` | `fakeflow/ebpf/user/`、`files/` | libuci 直读 `/etc/config/fakeflow` 直接解析校验（无UCI 直读解析 层）→ BPF/TC；`check/validate/dump-builtin/run/status/stats/reload/stop/panic`；11 层内置豁免由 `dump-builtin` 输出（英文源串） |
| 配置契约 | `docs/schema-v2.md` | UCI `tcp_payload`/`udp_payload`（独立 section 类型，无 pool 字段）、监听接口支持 `enabled`；限制 8/8/32；daemon 只接受 UCI |
| LuCI 页面 | `luci-app-fakeflow/htdocs/.../view/fakeflow.js` | 原生 `Map.tabbed` 7 页签（模板池/豁免规则用 `form.SectionValue` 原生嵌入所属页签）；四个折叠只读块统一 `buildDetailsBlock`（状态块已无「全部计数器」）；状态行 运行中(绿)/已停止(红)/配置存在错误(红)；模板/豁免/接口只读列 + 行内启用列；内容/文件不适用显示 `-`、缺失 `none`、空地址端口显示 `any` |
| 页面校验 | `htdocs/.../fakeflow/config.js` | 仅 CIDR / 端口（域名校验已撤销） |
| rpcd 后端 | `root/usr/share/rpcd/ucode/luci.fakeflow` | ucode 插件（rpcd-mod-ucode），方法 `get/status/logs/files/upload/file_delete/file_rename`；`status` 带 `config_ok`；message 为英文 msgid + `message_args`，页面 `serverMsg()` 走 PO 翻译 |
| 翻译 | `po/zh_Hans/fakeflow.po`、`po/templates/fakeflow.pot` | 页面/内置豁免/rpcd 消息源串英文，中文只在 PO；161 条视图文案 + 内置豁免/rpcd 译文 |
| 打包 | `luci-app-fakeflow/Makefile`、`Makefile` | `fakeflow 1.0_beta8-r1`、`luci-app-fakeflow 1.0_beta8-r1`；`LUCI_DEPENDS:=+luci-base +fakeflow +rpcd-mod-ucode`，luci.mk 默认 postinst；无 uci-defaults 脚本（纯净环境部署） |

## 2. 验证

- 前端：`node --check`、`node fakeflow/tests/luci/view_render.test.cjs`、`node fakeflow/tests/luci/luci_view.test.cjs`、`sh fakeflow/tests/check_no_drop.sh` 全过；统一入口 `sh scripts/check.sh [--with-builder]`；
- 编译机：`make package/fakeflow/compile`、`make package/luci-app-fakeflow/compile` 通过；
  产物 `fakeflow-1.0_beta8-r1.apk` + `luci-app-fakeflow-1.0_beta8-r1.apk` + i18n 包；
- 测试机 10.100.0.253：`deploy-lab.sh --with-bin --with-i18n` 部署；daemon `check` rc=0、`status` running；
  C 单测 `config_test`（UCI 直接解析）交叉编译后实跑 PASS；
  ubus 实测 get/status/logs/files/upload/file_delete/file_rename（含非法名/超大/引用保护/rename 更新 refs）；
  禁用唯一监听接口时 check 报「at least one enabled listening interface is required」。

## 3. 待实现（暂缓/后续）

1. **项目元数据真实化（最后解决）**：`URL`/`LUCI_URL` 与 `PKG_MAINTAINER`/`LUCI_MAINTAINER` 当前为通用值，待主人提供真实仓库地址与维护者邮箱后替换。

## 4. 注意

- 页面用英文源串 + PO；改前端/PO 后 `deploy-lab.sh` 会按 view+config.js+PO 内容刷新 Argon `js-version` 强制浏览器拿新资源。
- 布局类变更（接口增删/`enabled`/`mode`、`tcp_entries`/`udp_entries`）daemon 无法热 reload：`reload_service` 在 `check` 通过但 reload 因 layout 失败时自动 `stop; start` 重启实例；配置非法则保留旧实例并返回失败。
- `deploy-lab.sh` 是 scp 直铺（绕开包管理器），打包发布仍需 `make package/.../compile`。
- 加载 / TC / 注入行为只能在设备上验证；`*_docs` 里历史方案说明已删除，以本文件与 `docs/schema-v2.md` 为准。
