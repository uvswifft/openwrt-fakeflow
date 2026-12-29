# FakeFlow（openwrt-fakeflow）

FakeFlow 的 OpenWrt 25.x 插件包：守护进程 `fakeflow` + LuCI 应用 `luci-app-fakeflow`。
用 TC/eBPF 在 TCP 握手和 UDP 流初期注入低 TTL/Hop Limit 假载荷，真实业务报文继续正常路径。

本项目基于 [lilu0826/fake-flow](https://github.com/lilu0826/fake-flow) 改写，沿用其 TC/eBPF 注入实现与 GPL-2.0-only 许可；
本仓库的改动主要是配置改走 UCI `/etc/config/fakeflow`（去掉 TOML 层）、打包为 OpenWrt 25.x feed（daemon 包 + LuCI 应用包）并重写页面。

## 功能

- IPv4/IPv6，主动与被动 TCP，HTTP GET / TLS ClientHello / SIP / 自定义二进制模板（模板池每协议最多 8 条，顺序即轮换顺序）。
- TCP 首个 SYN 的 kind 34 选项替换为等长 NOP（`strip-syn`），或 `preserve` 保留；UDP 默认在出站早期报文前注入 SIP INVITE。
- 每个 WAN observer → 私有 dummy/TUN builder → 原 WAN egress，原包与副本分离；支持 ethernet / l3 / pppoe 模式。
- 握手去重、流额度、每 WAN 令牌桶、租约过期自动停止；原子配置/模板世代切换、统计、接口增删处理。
- 内置豁免（DNS/STUN/组播/保留地址等，`dump-builtin` 可查）+ 最多 32 条自定义四元组豁免规则。
- 提供 `fakeflow panic`：实例异常死亡后摘掉残留 TC filter；`stop_service` 在实例已死时自动调用。

## 目录

```
fakeflow/                守护进程包：Makefile、ebpf/{bpf,user,include}、files/{fakeflow.init,fakeflow.config}
luci-app-fakeflow/       LuCI 应用包：Makefile、htdocs/（页面 JS + CSS）、root/（menu.d/acl.d/rpcd ucode/uci-defaults）、po/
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
- `fakeflow` 需要 BPF 工具链与 `bpf-headers`（`PKG_BUILD_DEPENDS:=bpf-headers`，`DEPENDS` 已写 `$(BPF_DEPENDS)`）；菜单里同时要选上 `Global build settings → Advanced configuration → Enable basic BPF toolchain`（或让包依赖自动选中）。
- 运行时依赖已写进 Makefile：`libuci libbpf libelf zlib`、`tc-full ip-full`、`kmod-sched-core kmod-sched-bpf kmod-dummy kmod-tun`。
- 首次编译前记得 `make tools/install -s` / `make toolchain/install -s`（由 SDK 或 `make world` 自然带出）。
- 只改代码要复验时：`make package/fakeflow/compile V=s`（增量），改前端只需编 luci 包；需要干净重编加 `package/<name>/{clean,compile}`。

## 安装与启用

设备上（把编出的三个 apk 传上去后）：

```sh
apk update
apk add fakeflow luci-app-fakeflow luci-i18n-fakeflow-zh-cn

# 服务总开关（默认 0，装完不会自动起）
uci set fakeflow.main.enabled='1'
uci commit fakeflow
# 另外把 /etc/config/fakeflow 里监听接口段的 name 改成实际 WAN/监听口（默认 eth1）
/etc/init.d/fakeflow reload                    # 或 start
```

- 装包时 `postinst` 会 `enable` 开机自启并创建 `/etc/fakeflow/payloads`（0700）；是否真的拉起由 `main.enabled` 决定。
- 配置校验：`fakeflow check`（rc=0 通过，非 0 时 stderr 给一行原因）；`fakeflow validate` 另加接口探测。
- 页面：**服务 → FakeFlow**（`/cgi-bin/luci/admin/services/fakeflow`），原生 7 页签：服务（`Service`）、监听接口（`Listening interfaces`）、TCP（含 TCP 模板池）、UDP（含 UDP 模板池）、豁免（内置豁免只读 + 自定义豁免规则）、注入参数（`Injection parameters`）、运行时参数（`Runtime parameters`）；另有状态行与载荷文件、运行日志等折叠块。保存走 LuCI 标准「保存 / 保存并应用」。

## 配置（UCI `/etc/config/fakeflow`）

配置唯一来源是 UCI，daemon 启动/reload 时用 libuci 直接读取并校验（无中间 TOML 文件）。完整默认值见 `fakeflow/files/fakeflow.config`。

| section | 选项 | 默认 | 说明 |
|---|---|---|---|
| `service main` | `enabled` | `0` | 服务总开关 |
| `globals` | `mode` | `both` | `ipv4` / `ipv6` / `both` |
| `tcp` | `enabled` / `directions` / `tfo` / `max_batches` | `1` / `both` / `strip-syn` / `3` | 方向 `active`/`passive`/`both`；`tfo`：`strip-syn`/`keep` |
| `udp` | `enabled` / `trigger` / `initial_packets` / `idle_timeout` | `1` / `egress` / `5` / `30` | `trigger`：`egress`/`both` |
| `injection` | `ttl` / `repeat` / `estimate_hops` / `percent` / `rate` / `burst` / `allow_private` | `3` / `2` / `1` / `0` / `1000` / `2000` / `0` | `burst` 需 ≥ `repeat`；`rate`/`burst` 为每 WAN 令牌桶 |
| `runtime` | `tcp_entries` / `udp_entries` / `lease` | `8192` / `8192` / `10` | 流表容量与租约秒数（改容量需重启） |
| `exemptions` | `enabled` | `1` | 是否启用豁免（含内置豁免） |
| 监听接口段（按出现顺序，最多 8 个） | `name` / `mode` / `enabled` / `note` | — / `ethernet` / `1` / — | `mode`：`ethernet` / `l3` / `pppoe`；`lo` 不要加 |
| `tcp_payload` / `udp_payload` | `enabled` / `type` / `value` 或 `file` / `note` | `1` / — / — / — | `type`：TCP `http`/`tls`/`custom`，UDP `sip`/`custom`；`custom` 用 `file` 指向载荷文件名 |
| `exempt`（自定义豁免，最多 32 条） | `enabled` / `l4` / `family` / `dir` / `src` / `dst` / `sport` / `dport` / `note` | `1` / `any` / `any` / — / — / — / — / — / — | `l4`：`tcp`/`udp`/`any`；`family`：`ipv4`/`ipv6`/`any`；`dir`：`ingress`/`egress`/`both`；地址支持 CIDR，端口为 list（可多个） |

自定义载荷文件放 `/etc/fakeflow/payloads/{tcp,udp}/`，单个 1–1200 字节；页面「模板池」页签可上传、改名、删除（被模板引用的拒绝删除）。

## 命令行

```text
fakeflow check        校验当前 UCI（/etc/config/fakeflow）：0 = 通过，1 = 失败（stderr 一行原因）
fakeflow validate     同 check，另打印监听接口探测结果
fakeflow dump-builtin 输出内置豁免清单（JSON）
fakeflow run          前台运行（init 脚本用 --object / --runtime-dir / --payload-dir 启动）
fakeflow status       输出 {"running":…,"generation":…,…}，退出码 0/1
fakeflow stats [--json]
fakeflow reload       原地热重载（generation +1，无 stop/start 窗口）；布局变化需重启实例
fakeflow stop         停止实例并清理自身 TC 挂载
fakeflow panic        摘掉残留 TC filter（实例已死/异常时用）
```

默认控制目录 `/run/fakeflow`（init 传入 `--runtime-dir`，载荷目录走 `FAKEFLOW_PAYLOAD_DIR`）。

## rpcd 接口（ubus 对象 `luci.fakeflow`）

ucode 插件 `luci-app-fakeflow/root/usr/share/rpcd/ucode/luci.fakeflow` 提供：
`get`、`status`（带 `config_ok`）、`logs`、`files`、`upload`、`file_delete`、`file_rename`。
保存配置走 LuCI 标准 `uci` 保存/保存并应用（由 procd reload trigger 触发 `/etc/init.d/fakeflow reload`），不经过 rpcd。

## 开发约定

- 前端改动跑 `node --check`；C / eBPF 本机可编，**加载与 TC 注入只能在目标设备上验**。
- 改动涉及布局（接口增删、`enabled`、`mode`、`tcp_entries`/`udp_entries`）时 daemon 无法热 reload：
  init 的 `reload_service` 在 `check` 通过但 reload 失败时会自动 `stop; start`，配置非法则保留旧实例并报错。
- `enabled=0` 的模板/豁免条目在运行时被跳过（不参与轮换与匹配），但字段仍要通过 `fakeflow check` 的必填与取值校验：手工改 UCI 时别把禁用条目的 `type`/`value` 清空。
- 页面用英文源串 + PO（`po/templates/fakeflow.pot` 为 msgid 源，`po/zh_Hans/fakeflow.po` 为译文）；新增文案要同步两条。
- 默认 UCI 在 `fakeflow/files/fakeflow.config`（`conffiles`），init 在 `fakeflow/files/fakeflow.init`（装到 `/etc/init.d/fakeflow`）。

## 许可

GPL-2.0-only，见 [LICENSE](LICENSE)。
