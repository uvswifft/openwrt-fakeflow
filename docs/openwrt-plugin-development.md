# OpenWrt 插件开发规范（fake-flow）

> 依据（2026-12-28 核对）：
> - 打包：<https://openwrt.org/docs/guide-developer/packages> 与 <https://openwrt.org/docs/guide-developer/package-policies>
> - LuCI 应用结构：<https://git.openwrt.org/project/luci/plain/applications/luci-app-example/structure.md>
> - procd init：<https://openwrt.org/docs/guide-developer/procd-init-scripts>
> - LuCI JS API（form / uci / rpc / view）：<https://github.com/openwrt/luci>
>
### 0.1 访问方式（主机与凭据位置）

| 角色 | 主机 | 地址 | SSH 端口 | 用户 | 凭据来源（**值不入库**） |
|---|---|---|---|---|---|
| 编译机 | `Openwrt-Builder` | 10.100.3.100 | 22 | root | 私钥文件 `/root/hermes-workspace/daily-assistant/.keys/builder_id`（`ssh -i ... `，`IdentitiesOnly=yes`） |
| 测试机 | `OpenWRT-LAB-253` | 10.100.0.253 | 22 | root | 口令取自 `/root/.hermes/.env` 的 `OPENWRT_LAB253_PASS`，经 `SSH_ASKPASS=/root/.hermes/bin/askpass.sh` 传入 |

**约定（硬规则）**：

1. **只在编译机编译插件与镜像**，**只在测试机做实机测试**；本机不做 OpenWrt/SDK 编译（曾误做一次，产物与缓存已删）。
2. 密码与私钥**只存在于** `/root/.hermes/.env` 与上述密钥文件，**不得**写入本仓库任何文件、文档、提交信息或对话记录。
3. 连接时把 `known_hosts` 指到独立文件（如 `/root/.hermes/cache/scratch/known_hosts_builder`），不修改 `~/.ssh/` 下的任何配置或密钥文件。
4. 编译机的 host key 在 2026-12-28 重装后已更换，以 `ssh-keyscan` 现值为准；用户提供的旧公钥指纹 `SHA256:gMQxxg95…` 与现网 `SHA256:C47U5C8…` 不一致。

> 目标机 `OpenWrt-Relay`（OpenWrt 25.12-SNAPSHOT r33537，x86_64，**apk**）；构建机持有完整源码树与 gcc/clang。
> **编译只允许在编译机上进行**（插件与镜像）；本机即便装了 gcc/clang 也不做 OpenWrt 编译，实机测试只允许在测试机上进行。

## 1. 仓库与 feed 布局

仓库根 = feed 根，每个包一个目录，包目录内自带源码或由 Makefile 指向外部源码：

```
fakeflow/            守护进程包：Makefile / ebpf/ / files/ / tests/ / LICENSE
luci-app-fakeflow/              LuCI 应用包：Makefile / htdocs/ / root/ / po/ / LICENSE
```

- 静态文件放 `files/`：UCI 默认配置用 `.conf` 后缀，init 脚本用 `.init` 后缀（社区约定）。
- 自带源码放包目录（`src/` 或本项目用的 `ebpf/`），不需要 `PKG_SOURCE`/`PKG_HASH` 下载段。
- 补丁放 `patches/`，统一 diff 格式、`.patch` 后缀、数字前缀定序。

接入（25.x）：

```sh
# feeds.conf.default 增加一行
src-git fakeflow <仓库地址>
./scripts/feeds update fakeflow && ./scripts/feeds install -a -p fakeflow
make menuconfig   # LuCI → Services: luci-app-fakeflow；Network: fakeflow
```

## 2. 包规范（Makefile）

必填头变量（两家包共用）：

| 变量 | 要求 |
|---|---|
| `PKG_NAME` | 与包目录名一致；官方建议不用下划线 |
| `PKG_VERSION` / `PKG_RELEASE` | `PKG_VERSION` 是上游版本；`PKG_RELEASE` 是本 Makefile 版本，产物变化就 +1，换 `PKG_VERSION` 时重置为 1 |
| `PKG_LICENSE` / `PKG_LICENSE_FILES` | SPDX 标识 + 包目录内许可证文件（本仓库实际为 `GPL-2.0-only`） |
| `PKG_MAINTAINER` | 维护者与联系方式 |
| `PKG_BUILD_DIR` | 自带源码时用 `$(BUILD_DIR)/$(PKG_NAME)-$(PKG_VERSION)`，在 `Build/Prepare` 里 `$(CP)` 进来 |
| `Build/Compile` | 用 `$(TARGET_CC)` / `$(TARGET_CFLAGS)`；BPF 对象走 `include/bpf.mk`（`$(CLANG)`/`$(LLVM_OPT)` 等，需 `PKG_BUILD_DEPENDS:=bpf-headers` + `$(BPF_DEPENDS)`） |
| `Package/<name>/install` | 只用 `$(INSTALL_DIR)` / `$(INSTALL_BIN)` / `$(INSTALL_DATA)` / `$(INSTALL_CONF)`；拷贝符号链接用 `$(CP)` |
| 结尾 | `$(eval $(call BuildPackage,<name>))` |

- 依赖写显式：运行时 `DEPENDS`，构建期 `PKG_BUILD_DEPENDS`；`PKGARCH` 按目标架构（纯脚本包才 `all`）。
- `conffiles` 只放用户配置（本项目的 `/etc/config/fakeflow`）；运行时生成物不进 conffiles。
- 25.x 产物是 `.apk`；apk 与 opkg 的 control script（postinst/postrm）行为不同，装包实测得单独验。

## 3. LuCI 应用包规范

官方结构（`luci-app-example`）：

```
luci-app-fakeflow/
  Makefile                       # include $(TOPDIR)/rules.mk + luci.mk，只写 LUCI_* 元数据
  htdocs/luci-static/resources/view/<app>.js
  root/usr/share/luci/menu.d/<包名>.json
  root/usr/share/rpcd/acl.d/<包名>.json
  root/usr/share/rpcd/ucode/<对象名>  # 本项目的 rpcd 插件（ucode，rpcd-mod-ucode 加载）
  po/zh_Hans/<名>.po             # luci.mk 自动产出 luci-i18n-<名>-zh-cn
```

- **用 `luci.mk`，不要手写 install 配方**：`htdocs/`→`/www/luci-static/`、`root/`→`/`、`po/`→i18n 子包，全部由目录约定安装；手写的 `Package/<name>/install` 会被 luci.mk 的覆盖。
- `menu.d` 与 `acl.d` 的 JSON **与包目录同名**（`luci-app-fakeflow.json`）；`action.path` 必须等于 `view/` 下的模块名（本项目为 `fakeflow`），名字对不上 → 菜单里没有 / 点开白屏。
- ACL 分组：只读组给 `get` / `status` / `logs` / `files`；写组另加 `upload` / `file_delete` / `file_rename`。ACL 不匹配时页面报 “Access denied”，改完 ACL 要 `rpcd reload`。
- 页面默认值可放 `root/etc/uci-defaults/`；本项目默认 UCI 随守护进程包的 `files/*.config` 安装，所以 LuCI 包内不放 uci-defaults。
- i18n：视图里字符串一律英文 + `_()`，`po/zh_Hans/*.po` 给中文译文；luci.mk 编 `.lmo`。

### 页面写法（原生 CBI）

- 入口 `'require view'` + `'require form'`：`new form.Map(cfg, title, description)`。
- 设置项：`form.Flag` / `form.ListValue` / `form.Value`（数值用 `o.datatype = 'range(a,b)'`）；说明写 `o.description`（渲染在控件下方），不另立「说明」列。
- 列表：`form.GridSection`（`addremove` / `sortable` / `nodescriptions`），行的顺序即 UCI section 顺序；需要分组时用 `s.filter = function(sid) { ... }`。
- 多值：`form.DynamicList`；校验用 `o.validate = function(sid, val) { return 错误文案 || true; }`。
- 只读/统计类信息：`cbi-section` + `table.table` 组合，或 `form.DummyValue` 返回 DOM 节点。
- **不自造 CSS、不引入主题资源**；排版交给 `cascade.css` / argon。主题没有的控件（多值输入、序号列等）优先换成原生等价控件（`DynamicList`、`GridSection` 自带排序），不要注入样式表。
- 保存：走 OpenWrt 标准 uci 保存/保存并应用——页面用 `uci.load` 读配置 + `form.Map` 默认保存动作，**不要自写 `handleSave`、不要直接写 `/etc/config`**；服务启停由「启用服务」开关 + 保存并应用（init 脚本 reload）完成，rpcd 不提供 `validate`/`save`/`action`。

## 4. 配置（UCI 是唯一源）

1. `/etc/config/fakeflow`：唯一配置源（页面、终端、默认文件都改它）。
2. daemon 启动/reload 时用 libuci 直接读 UCI 并解析校验；不转 TOML、不落盘 TOML 文件。
3. 校验以 daemon `check` 为最终裁判（退出码 0/1）；页面侧的 `cidrError` / `portError` 只做输入提示。

- 超限（接口 8 / 每协议模板 8 / 豁免 32 / 每字段 8 值）**报错不截断**。
- 有序列表用 UCI section 顺序表达轮换顺序 / 匹配顺序，不塞逗号串。

## 5. init / procd

```sh
USE_PROCD=1
start_service() {
  config_load fakeflow
  config_get_bool enabled main enabled 0
  [ "$enabled" = 1 ] || return 0
  procd_open_instance
  procd_set_param command /usr/sbin/fakeflow run --object /usr/lib/fakeflow/fakeflow.bpf.o   # 默认直接读 UCI
  procd_set_param env FAKEFLOW_PAYLOAD_DIR=/etc/fakeflow/payloads
  procd_set_param respawn 3600 5 5
  procd_set_param limits memlock="unlimited"   # BPF map 必需
  procd_close_instance
}
```

- `reload_service`：`main.enabled != 1` 则 `stop`；否则运行中 `reload`，未运行 `start`。`service_triggers` 挂 `procd_add_reload_trigger fakeflow`（uci apply 时触发）。
- **装包默认开机自启**：`postinst` 里显式 `enable`；是否真的拉起由 `main.enabled` 决定（默认关），且 daemon 拒绝挂到默认路由接口。

## 6. rpcd 后端

`root/usr/share/rpcd/ucode/luci.fakeflow`（ucode，rpcd-mod-ucode 加载），ubus 对象 `luci.fakeflow`，方法见 `docs/schema-v2.md` §4：

- 只做页面需要且标准 uci 链路给不了的事：`get`（内置豁免 + 服务状态）、`status`（stats）、`logs`、`files` 与载荷文件写操作 `upload` / `file_delete` / `file_rename`；配置本体由页面 `uci.load` 直读，保存走标准 uci save/apply，rpcd 不提供 `validate` / `save` / `action`。
- 失败返回 `ok=false` + 中文 message，页面直接展示；请求体上限 256 KiB、日志行数 1–500。

## 7. 内核层（P5）

- 模板池轮换、豁免四元组匹配、整池原子发布；改动必须过 verifier 并在真机 `tc filter show` 核对。
- 观测程序只允许 `TC_ACT_UNSPEC`，禁止 `TC_ACT_SHOT`（见 `docs/network-safety-review.md`）。
- 禁止把 TC 挂到默认路由接口（默认拒绝，需环境变量放行）。

## 8. 验证矩阵

| 层 | 怎么验 |
|---|---|
| C 单元 | 构建机 `make test`（ASan + UBSan） |
| rpcd | 构建机 `sh -n` / `shellcheck`；真机 `ubus call luci.fakeflow ...` |
| 页面 | `node --check`；`node fakeflow/tests/luci/luci_view.test.cjs`（结构 + PO 对齐）；真机浏览器看渲染与保存往返 |
| 打包 | 构建机 `make package/fakeflow/{clean,compile,check} V=s`、`make package/luci-app-fakeflow/{clean,compile,check} V=s` |
| 内核 | 构建机编 BPF + 真机挂 TC + 抓包 |
| 验收 | `fakeflow-requirements.md` §三 1–11，逐条留证据 |

**没有编译器就不说「完成」**：结论必须写清「已写 / 已语法检查 / 已编译 / 已真机验证」到哪一步。

## 9. 打包、发布与回滚

- 提交粒度：每层一个 commit，消息带层名。
- 判断菜单节点是否注册：看 `/tmp/luci-indexcache.*.json` 里有没有该节点（未登录时任何路径都 403，状态码没有区分力）。
- 装齐三个包页面才出来：守护进程包 + `luci-app-fakeflow` + `luci-i18n-fakeflow-zh-cn`；装完 `rm -f /tmp/luci-indexcache*`，`/etc/init.d/rpcd restart`、`/etc/init.d/uhttpd restart`。
- 回滚：换版本必须重新编包并重新安装，只改本地文件等于没回滚。

## 10. 禁止事项

- 不让页面直接以文本方式编辑配置文件（用标准 CBI 控件 + uci 保存）。
- 不在文档里留下已删除文件的引用（如旧预览 HTML）。
- 不把「文件写完」当「功能完成」，不伪造编译 / 抓包 / 计数器结果。
- P1–P3 没跑通不动 `ebpf/bpf/*.c`。
- 不装无关组件，不动 buildroot 全局文件与 `/overlay` 大文件（单网卡设备会失联）。
