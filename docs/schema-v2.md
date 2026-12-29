# fake-flow 配置契约 v2（UCI ↔ rpcd ↔ LuCI）

> 本文件是前后端唯一接口契约。页面按 `fakeflow-requirements.md` 与本契约的字段实现（排版用原生 LuCI，不自造样式）；
> 任何一侧偏离本契约都算 bug。变更本文件必须同时改三处实现（daemon / rpcd / view）与测试。

## 1. 存储：UCI `/etc/config/fakeflow`

```uci
config service 'main'
    option enabled   '0'      # 服务总开关（procd 是否拉起；对应页面「启用服务」）
config globals 'globals'
    option mode      'both'   # ipv4 | ipv6 | both（页面「运行模式」）

config tcp 'tcp'
    option enabled      '1'
    option directions   'both'      # both | active | passive
    option tfo          'strip-syn' # strip-syn | keep
    option max_batches  '3'         # 1..32

config udp 'udp'
    option enabled          '1'
    option trigger          'egress'   # egress | both
    option initial_packets  '5'        # 1..32
    option idle_timeout     '30'       # 1..3600 秒

config injection 'injection'
    option ttl            '3'        # 1..255
    option repeat         '2'        # 1..8
    option estimate_hops  '1'
    option percent        '0'        # 0..99
    option rate           '1000'     # 1..1000000
    option burst          '2000'     # 1..1000000, >= repeat
    option allow_private  '0'

config runtime 'runtime'
    option tcp_entries '8192'        # 64..1048576
    option udp_entries '8192'
    option lease       '10'          # 4..60

config exemptions 'exemptions'
    option enabled '1'               # 「启用自定义规则」总开关，只影响自定义规则
                                     # （页面上位于「豁免」页签的「自定义豁免规则」section）

# —— 有序列表：接口（≤8）、伪装包模板（每协议 ≤8）、自定义豁免（≤32）——
config fakeflow                    # 匿名 section（type = fakeflow），按出现顺序
    option name 'eth0'         # 系统接口名（lo 不列）
    option mode 'ethernet'     # ethernet | pppoe | l3
    option note 'WAN 出口'
    option enabled '1'         # 缺省 1；0 = 保留在列表但不挂 TC hook（全部停用时启用服务会校验失败）

config tcp_payload 'tcp_1'      # 命名 section，顺序即轮换顺序；类型即协议池
    option enabled '1'
    option type    'custom'    # tcp: http|tls|custom   udp: sip|custom
    option file    'huaban-1.bin'   # 仅 custom：/etc/fakeflow/payloads/tcp/ 下的文件名
    option note    '花瓣测速上行'

config udp_payload 'udp_1'
    option enabled '1'
    option type    'sip'
    option value   'sip:service@example.com'   # 非 custom：HTTP/TLS 域名或 SIP URI
    option note    ''

config exempt 'rule_1'
    option enabled '1'
    option l4      'udp'       # tcp | udp | any
    option family  'ipv4'      # ipv4 | ipv6 | any（any = 版本不限制，地址字段隐藏且必须为空）
    option dir     'egress'    # ingress | egress | both
    list   src     '192.168.0.0/16'   # CIDR；空 = any；family=any 时必须空
    list   dst     ''
    list   sport   '53'        # 单端口或 a-b
    list   dport   '53'
    option note    '公网 DNS'
```

新部署与页面写入一律使用 `tcp_payload` / `udp_payload`（无旧 schema 兼容分支；`config payload + option pool`
与 TOML 文件均不再支持）。

## 2. 解析与校验

- daemon 启动/重载时用 libuci 直接读 `/etc/config/fakeflow`，逐 section 解析进 `struct ff_options`
  （`config.c`）；不转 TOML、不落盘 TOML 文件：`ff_config_read()` 只接受 `@uci`/空路径。
- 每个 section 的 option 名严格校验：未知 option、重复 section（service/globals/tcp/udp/injection/runtime/
  exemptions）直接报错；未知 section 类型报错；接口/模板/豁免按出现顺序入数组。
- 缺省值：`service.enabled=0`；`globals.mode=both`；接口 `mode=ethernet`、`enabled=1`；`tcp`：
  enabled=1、directions=both、tfo=strip-syn、max_batches=3；`udp`：enabled=1、trigger=egress、
  initial_packets=5、idle_timeout=30；`injection`：ttl=3、repeat=2、estimate_hops=1、percent=0、
  rate=1000、burst=2000、allow_private=0；`runtime`：8192/8192/lease=10；`exemptions.enabled=1`；
  模板 `enabled=1`、豁免 enabled=1/l4=any/family=any/dir=egress；缺省字段用默认值。
- 校验规则（`ff_config_validate`）：`service.enabled=1` 至少一个启用的监听接口；接口名合法且不重复；
  不能混用 pppoe 与 l3；`tcp.enabled=1`/`udp.enabled=1` 时对应协议至少一条启用模板（模板类型必须匹配协议：
  tcp 只 http/tls/custom、udp 只 sip/custom）；非 custom 的 value 为可打印 ASCII 无空格；custom 的 file/value
  只能是文件名（不含 `/`、`..`、`.`），文件位于 `/etc/fakeflow/payloads/<proto>/` 且 1–1200 字节；
  豁免 `family=any` 时 src/dst 必须为空，CIDR/端口语法合法；`burst >= repeat`。
- 上限：接口 8、每协议模板 8、豁免 32，单字段地址/端口值 ≤8；超限报错不截断。

## 3. daemon 命令与只读输出

| 命令 | 输出 |
|---|---|
| `fakeflow run --object <bpf.o>` | 前台运行（procd 托管）；直接读 UCI `/etc/config/fakeflow` |
| `fakeflow check` | 校验当前 UCI：0 = 通过；1 = 失败，stderr 一行原因 |
| `fakeflow validate` | 同 check，另打印接口探测结果 |
| `fakeflow dump-builtin` | 内置豁免清单（JSON，字段 `layer` / `condition` / `description`，每层一条）|
| `fakeflow status` | JSON `{"running":true,"generation":N,"interfaces":M}`，退出码 0/1 |
| `fakeflow stats` | JSON：全部计数器 + `generation` + `mode` |
| `fakeflow reload` / `stop` / `panic` | 通知运行中的实例重载配置 / 退出 / 摘除残留 TC |

`--config` 不再支持（daemon 只认 UCI）；`UCI_CONFIG_DIR` 环境变量可用于测试/离线 check（libuci 配置目录）。
**内置豁免必须由 daemon 输出**（`dump-builtin`），页面只展示、不硬编码；daemon 升级后新层自动出现。

## 4. rpcd 接口（`/usr/share/rpcd/ucode/luci.fakeflow`，ucode 插件，ubus 对象 `luci.fakeflow`）

| 方法 | 入参 | 出参 |
|---|---|---|
| `get` | – | `{ok, builtin_ok, builtin[], service{enabled,running,autostart,managed,generation,mode}, revision}`（配置本体由页面直接 `uci.load` 读取；`autostart` 为 `/etc/init.d/fakeflow enabled` 的只读状态，装包默认已 enable） |
| `status` | – | `{ok, running, config_ok, generation, mode, counters{...}}`（`config_ok` = `fakeflow check` 是否通过） |
| `logs` | `{lines}` | `{ok, text}` |
| `upload` | `{proto, filename, data}`（`proto`=`tcp`|`udp`，`data` 为 base64） | `{ok, message, message_args, filename, proto, size}`（文件名白名单 `^[A-Za-z0-9._-]{1,64}$`、不许以 `.` 开头、不许含 `..`；1–1200 字节；落 `/etc/fakeflow/payloads/<proto>/<filename>`，同名覆盖） |
| `files` | `{proto}`（空=两个协议一起列） | `{ok, files:[{proto, name, size, mtime, refs}]}`（`refs` = 引用该文件的同协议模板条数） |
| `file_delete` | `{proto, name}` | `{ok, message, message_args}`（仍被模板引用时拒绝） |
| `file_rename` | `{proto, old, new}` | `{ok, message, message_args, updated}`（改名并同步更新引用旧名的同协议模板） |

配置保存走 OpenWrt 标准 uci 保存/保存并应用（写 `/etc/config/fakeflow` 后由 init 脚本 reload）；服务启停由「启用服务」开关 + 保存并应用完成。

`message` 为英文 msgid（可带 `%s` 占位符）+ `message_args` 参数数组；页面用 `_(message).format(...args)` 按当前语言渲染，中文译文在 `po/zh_Hans/fakeflow.po`。

## 5. ACL

`luci-app-fakeflow` 只读组：`get` / `status` / `logs` / `files`；写组另加 `upload` / `file_delete` / `file_rename`。
