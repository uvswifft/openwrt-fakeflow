# fake-flow 改造需求（整理版 v1）

> 背景：现版 fake-flow 每个协议只有**一条**伪装包模板，且**没有任何业务维度的豁免**（DNS、STUN 等首包会被注入）。
> 目标：在不改动「TC eBPF 内核内注入、真实报文零改动」这一架构的前提下，补齐**多模板轮换**与**四元组豁免**能力，并把编辑入口放到 LuCI 网页。

## 〇、开发目标（打包与发行）

**G1 终态**：本项目最终要成为**符合 OpenWrt 25.x（当前目标 25.12-SNAPSHOT）插件规范**的软件包集合，可作为一行 feed 加入 `feeds.conf.default`，用官方 buildroot 编译并选择进固件/系统镜像（`make menuconfig` 里能勾，`make` 后产出 `.apk` 装进系统）。

1. **feed 仓库形态**：仓库根即 feed 根，至少含两个包目录 —— `fakeflow/`（守护进程）与 `luci-app-fakeflow/`（网页）—— 各自带符合规范的 `Makefile`（`include $(TOPDIR)/rules.mk`、`PKG_NAME` / `PKG_VERSION` / `PKG_RELEASE` / `PKG_SOURCE_PROTO` / `PKG_LICENSE` / `PKG_MAINTAINER`，`Build/Compile` + `Build/Install`/`Package/*/install` 完整）。
2. **一行接入**：`feeds.conf.default` 里加 `src-git fakeflow <仓库地址>` 后，`./scripts/feeds update fakeflow && ./scripts/feeds install -a -p fakeflow` 能成功，`make menuconfig` 中出现在 **LuCI → Services**（网页包）与 **Network/Utilities**（守护进程）下。
3. **25.x 包管理器**：目标版本用 **apk**（不是 opkg），产出 `/bin/packages/*/base/fakeflow-*.apk` 与 `luci-app-fakeflow-*.apk`；依赖、`PKGARCH`、`PKG_LICENSE` 字段齐备，`make package/<name>/check` 无告警。
4. **服务集成**：守护进程包提供 `/etc/init.d/fakeflow`（procd，`USE_PROCD=1`、`procd_open_instance`、`procd_set_param respawn`）+ `/etc/config/fakeflow`（UCI 默认配置）；装完 `service fakeflow enable && start` 正常，`/etc/config/fakeflow` 由 LuCI 与 init 共同读写。
5. **网页包依赖**：`luci-app-fakeflow` 依赖 `+luci-base`（及 `+fakeflow`），提供 `htdocs/` view、`menu.d/`、`rpcd/acl.d/`、`root/usr/share/ucode/...`（如用 ucode），并带 `luci-i18n-fakeflow-zh-cn` 中文语言包。
6. **编译验证**：在 `openwrt-builder`（OpenWrt 25.12 完整源码树）上 `make package/fakeflow/{clean,compile} V=s` 与之同样编译 luci 包，产物可装入实机；不修改 buildroot 全局文件，不依赖未列入 `DEPENDS` 的隐式依赖。
7. **许可与元数据**：`PKG_LICENSE` 与实际 LICENSE 一致（当前 GPL-2.0-only）、`PKG_MAINTAINER` 填写、`PKG_SOURCE_URL`/commit 可复现构建（`PKG_MIRROR_HASH` 或固定 commit）。
8. **不破坏现有**：与已装的 `luci-app-fakehttp` / `luci-app-fakesip` 可共存，包名、UCI 配置名（`fakeflow`）、菜单路径（`admin/services/fakeflow`）不与现有包冲突。

## 一、功能需求

### R1 伪装包池与轮换
1. TCP 与 UDP **各自维护一个伪装包池**，池内每条独立配置、独立启用/停用。
2. 轮换粒度：**每注入一个假包就切到下一条**（与 fakesip 的 `th_payload_get()` 行为一致）。
3. 轮换**只命中启用中的条目**：停用条目不参与轮换、不占额度。
4. 每条伪装包带**序列号**（1、2、3…），支持**拖动整行调序**，**调序后序列号自动重算**；每条可**备注**。
5. 载荷类型沿用现版：HTTP 域名 / TLS 域名 / SIP URI / 自定义二进制文件（1–1200 字节）。

### R2 豁免规则（业务绕行）
1. 匹配维度：**IP 版本 + L4 协议 + 四元组（源 IP / 目的 IP / 源端口 / 目的端口）+ 方向**。
2. **L4 协议（新增独立字段）**：`TCP` / `UDP` / `any`（`any` 表示两种都匹配）。
3. **IP 版本（新增独立字段）**：`IPv4` / `IPv6` / `IPv4+IPv6`
   - `IPv4` → **源 IP、目的 IP 只接受 IPv4 CIDR**（IPv6 值被拒）；
   - `IPv6` → 同样只接受 IPv6 CIDR；
   - `IPv4+IPv6` → **源 IP、目的 IP 强制为任意（any）**：页面隐藏两个地址字段、保存时清空存量值，规则只按端口/方向匹配。
4. **IP**：在 IP 版本约束下，选 `any` 或输入 CIDR（多个值，每行一个）；`any` 不与具体值混用。
5. **端口**：`any`、单端口、区间 `a-b`，可多个混合（每行一个，如 `53`、`123`、`1000-2000`）。
6. **方向**：入站 / 出站 / 双向。
7. **顺序参与匹配**：按列表顺序逐条比对，**先命中先结束**（防火墙式语义）；每条带**序列号**，支持**拖动整行调序**，**调序后序号自动重算**。
8. 命中即**完全绕过**：不注入、不占额度、不计入轮换。
9. 每条规则支持**备注**（仅存 UI 与配置文件，**不进内核**）。
10. 豁免是**额外一层**：现有「非 TCP/UDP」「组播/广播」「私网地址」等技术性跳过继续保留，二者叠加。
11. **「豁免规则」页面下方列出全部内置豁免**（每次保存时从 fakeflow 读取，只读、锁定、仅展示），每条注明层级、条件与说明，并声明「优先级高于自定义规则、不受『启用自定义规则』开关影响、不可修改」。

### R2b 页面结构与控件（UI，LuCI 原生）

1. **状态监测**：状态行（运行中=绿 / 已停止=红 / 配置存在错误=红）、4 个主计数（假包提交成功 / TCP 可注入握手 / UDP 初期报文 / 假包构造失败）；数据来自 rpcd `status`（`config_ok` 由 `fakeflow check` 得出）。
2. 监听接口每条支持**备注**（仅配置与页面）。
3. 页面用 **LuCI 原生 CBI 控件**，7 个页签（原生 `Map.tabbed` + `form.SectionValue` 把 `tcp_payload`/`udp_payload`/`exempt` 子 section 嵌入所属页签，不再手工搬 pane）：服务（含运行模式）/ 监听接口 / TCP（参数 + 模板表两个 section）/ UDP（参数 + 模板表两个 section）/ 豁免（自定义豁免规则总开关 section + 豁免规则表 section + 内置豁免折叠只读块）/ 注入 / 运行；载荷文件与运行日志在页签下方常显。
4. 设置项的说明文字用 CBI 的控件下方说明（`option.description`），不另立「说明」列。
5. 列表用 `form.GridSection`：可新增 / 删除 / 拖动排序，行顺序 = 轮换或匹配顺序；表内不写说明，说明放页面文字里。
6. 配置走 OpenWrt **标准 uci 保存 / 保存并应用**（页面底部原生操作条）：保存只写 uci 暂存；保存并应用（uci apply）经 `procd_add_reload_trigger` 触发 init 的 `reload_service`。页面不提供单独的启动 / 临时停止 / 重启 / 校验 / 预览按钮；rpcd 不提供 `validate` / `save` / `action`。
7. 服务启停由「启用服务」开关 + 保存并应用完成（或 `/etc/init.d/fakeflow start|stop`）；开机启动不提供设置项，装包默认 `enable`（开机自启由 `main.enabled` 决定是否真正拉起）。
8. 页面**不自造 CSS**、不引入主题资源；排版由 LuCI 主题决定。
### R2c 注入参数（通俗注释版）
1. 「注入参数」区块逐项列出：假包 TTL / 每批副本数 / 估计对端跳数 / 动态跳数比例 / 每秒假包上限 / 突发额度 / 允许私网对端。
2. **每项配一句通俗说明**（讲清"这是什么、填大填小会怎样、默认值多少"），不用术语；顶部一句「拿不准就用默认值」。
3. 范围与默认值沿用源码：ttl 1–255（默认 3）、repeat 1–8（默认 2）、percent 0–99（默认 0）、rate 1–1000000（默认 1000）、burst 1–1000000（默认 2000，且必须 ≥ repeat）、estimate_hops 默认开、allow_private 默认关。
4. **页面须注明：假包 TTL 与「估计对端跳数」不冲突。** 开启估计后，实际 TTL = max(手动 TTL, 估算跳数 × 动态比例)，**不会超过这两者的较大值**；该值 ≥ 估算跳数时本次跳过注入（避免打到对端）。

### R2d 运行参数（通俗注释版）
1. 「运行参数」区块：TCP 流表容量 / UDP 流表容量 / 租约时间（秒）。
2. 每项配通俗说明：流表＝记住「哪些连接已经注入过」的表格，占多少内存、填小填大的后果；租约＝后台程序每 2 秒报到，挂了超过该时间自动停止注入。
3. 范围与默认沿用源码：流表 64–1048576（默认 8192）、租约 4–60（默认 10，建议不要调大）。

### R3b 全局运行模式（新增）
1. 提供整体运行模式开关：**仅 IPv4 / 仅 IPv6 / IPv4+IPv6**；**位置在「服务」页面内**。
2. 模式为「仅某一家族」时，另一家族的报文**完全不参与处理**（连解析都跳过，不进豁免判定、不计数、不占额度），仅正常转发。
3. 与豁免规则的「IP 版本」字段相互独立：豁免规则里 `ipv6` 的规则在「仅 IPv4」模式下自然不生效。
4. 默认值：**IPv4+IPv6**（与现版行为一致，迁移不改变现状）。

### R3 启用自定义规则（原「豁免总开关」）
1. 网页提供**一个开关「启用自定义规则」**，批量启用 / 停用全部自定义豁免规则；**位置在「豁免」页签内**（自定义规则表上方）。
2. 总开关关闭时：所有**自定义**规则一律不生效，但**各自的启用/停用状态原样保留**；重新打开即恢复。
3. **要点：该开关只作用于自定义规则，绝不影响内置默认规则。**
4. **要点：内置豁免不可修改**——没有开关、不可编辑、不可删除、不可调序；自定义规则也无法覆盖或取消它们；内置豁免优先级始终高于自定义规则。
5. **内置豁免不是页面写死的**：每次保存配置时**自动从 fakeflow 读取**其内置豁免配置，只读展示（读取结果变了，页面跟着变）。
6. **兼容版本升级带来的新规则**：页面不写死条数、层级与字段名；fakeflow 升级后新增/改名的内置规则**自动出现在列表里**，未知层级或未知字段也要能正常展示，不得报错或丢条目。读取失败时显示明确提示（如「无法读取内置豁免」），而不是空表。

### R4 Web 交互（LuCI）
1. **自定义模板网页上传**：上传入口在页面「载荷文件」区块（独立 section，可选 TCP/UDP 落盘，同名覆盖）；模板行 `type=custom` 时从本协议已上传文件下拉中选择。
2. 伪装包池与豁免规则都支持**调序**与**备注编辑**（备注只存 UI 与配置，不进内核）；两者都带**序列号**、**整行拖拽排序**、序号实时重算。
3. **IP / 端口的多值用原生 `form.DynamicList`**：每个值一行，可增删；保存时校验（CIDR 合法 / 端口 1–65535 / 区间 `a ≤ b`，且符合该规则的 IP 版本），非法值不提交并给出提示。
4. **每个设置项都必须有说明文字（help）**：label 下方一行注释，写清含义、取值范围、默认值与影响；配置（UCI）内不保留注释。
5. 生效：保存并应用触发 init reload（见 R5）；页面不再提供「重启」按钮，也没有「有未生效的更改」提示。

### R5 生效模型
1. **保存（不应用）只写 uci 暂存**：不影响正在运行的实例。
2. **保存并应用**（uci apply）触发 init 的 `reload_service`：重读 UCI、校验通过才 reload daemon，新配置（模板池、豁免规则、总开关、单条开关）生效；校验失败保留旧配置。
3. reload 按 daemon `reload`（热切换世代）理解：注入中断数十毫秒到一两秒，转发路径不受影响。

## 二、约束与默认值

| 项 | 约束 / 默认 | 来源 |
|---|---|---|
| 模板大小 | 1–1200 字节（沿用协议上限） | 现版 |
| 备注 | 仅配置文件与 UI，不进 BPF map | 需求 |
| 备注长度 | 96 字节（FF_NOTE_LEN） | 实现 |
| 豁免规则上限 | 32 条（实现上限） | 实现 |
| 每协议模板上限 | 8 条（池上限） | 实现 |
| 端口区间 | 支持多值：`53,123,3478,1000-2000` | 需求 |
| 设置项注释 | 每个设置项在网页上都有 help 文本（含义/范围/默认/影响） | 需求 |
| 运行模式 | `ipv4` / `ipv6` / `both`（默认 both） | 需求 |
| L4 协议 | 每条规则选 `TCP` / `UDP` / `any` | 需求 |
| IP 版本 | 每条规则独立选择 `IPv4` / `IPv6` / `IPv4+IPv6`；选 `IPv4+IPv6` 时两个地址字段锁死为任意 | 需求 |
| IP 列表 | 版本内多值；**录入方式为 DynamicList 每行一个值** | 需求 |
| 端口列表 | 多值（单端口 / 区间混合）；**录入方式为 DynamicList 每行一个值** | 需求 |
| 上传行为 | 上传入口是页面「载荷文件」区块（独立 section，非每行内）：选协议 + 文件 → rpcd `upload`；上传后模板 `type=custom` 的 `file` 下拉即时刷新，选同名文件即引用 | 已定稿 |
| 规则级 TTL / 副本数 | **未要求**，保持全局 | 默认 |
| 必需组件 | 网页需 `luci-base` + `luci-app-fakeflow`；CLI 需要 `ip-full`、`tc-full` | 环境评估 |

## 三、验收清单（可实测）

1. 池内有 3 条（1 条停用）时连续触发，抓包可见 A→B→A→B 轮换，停用条目从不出现。
2. 调序后轮换顺序随之改变。
3. 命中豁免规则（如 `udp dport 53`、`udp dport 3478`）的流**零假包**，且 stats 中出现 bypass 计数。
4. 两条重叠豁免规则，调整顺序后命中的是**靠前那条**（用计数验证）。
5. 上传 1200 字节文件成功、1201 字节与空文件被拒；文件落在固定目录内。
5b. 上传同名文件 → 覆盖 `/etc/fakeflow/payloads/` 下同名文件，模板引用不变。
5c. 端口写多条 `53` / `123` / `1000-2000` 能正确匹配；`ipv4` 规则里输入 `2001:db8::/32` 被拒，`ipv6` 规则里输入 `1.1.1.1` 被拒；`any` 规则的两个地址字段隐藏、不可填。
6. 保存后不应用：行为与运行中实例完全一致；点「保存并应用」后新配置生效。
7. 总开关关闭：所有豁免失效；重新打开：恢复各条原有开关状态。
7b. 运行模式设为「仅 IPv4」后，IPv6 流量无任何假包且 stats 里不再出现 IPv6 相关计数；切回「IPv4+IPv6」恢复。
8. 全程真实流量不受影响（原包逐字节不变、无额外丢包）。

9. feed 接入：`feeds.conf.default` 加 `src-git fakeflow <url>` → `./scripts/feeds update fakeflow` → `./scripts/feeds install -a -p fakeflow` 均返回 0，`make menuconfig` 能在 LuCI → Services 找到 `luci-app-fakeflow`。
10. 编译与安装：`make package/fakeflow/compile V=s` 与 `make package/luci-app-fakeflow/compile V=s` 成功；生成的 `.apk` 装到测试机后 `/etc/init.d/fakeflow enable && start` 正常，`http://<路由器>/cgi-bin/luci/admin/services/fakeflow` 页面可打开。
11. 可复现：同一 commit 在干净源码树上二次编译产出同版本号包，`make package/fakeflow/check` 无错误。

## 四、明确不做（范围之外）

- 不做规则级的 TTL / 副本数 / 触发条件（如按应用层特征匹配）。
- 不引入反向动作（如「强制注入」）——顺序语义已为将来预留，但本期不实现。
- **不做自创的「配置摘要」区块**（运行模式/模板条数/豁免条数拼成的概览网格）：画了会被整块删掉。
- 页面里不保留迁移说明句（如「原版的『载荷类型 / SIP URI / 载荷文件路径』已改为按模板逐条配置」）。
- 不改动 TC eBPF 的注入架构、不影响 FRR/OSPF（已单独确认：协议 89 与组播天然豁免）。
