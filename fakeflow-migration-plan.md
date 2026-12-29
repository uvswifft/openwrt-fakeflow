# FakeSIP + FakeHTTP → fake-flow 迁移与回滚清单

目标机：`OpenWrt-Relay`（pve-j4125 / VM 201，OpenWrt 25.12-SNAPSHOT r33537，Linux 6.12.122，x86_64）
上游：`eth0` → OPNsense（单跳，无 PPPoE，`teql0` 闲置）
现状：`fakesip -i eth0 -s -b wechat_voice_{1,2,3}.bin -y 75` + `fakehttp -i eth0 -s -b huabanspeed_up_1.bin`，
nft 表 `ip/ip6 fakesip`、`ip/ip6 fakehttp`，NFQUEUE 512/513。

> 铁律：**绝不两套并存**（nft 与 TC 各注入一份＝假包翻倍）。切换是「停旧 → 确认旧表消失 → 起新」的串行动作。

---

## 阶段 0 · 前置（约 10 分钟，无风险）

0.1 确认能在断网情况下进机器（**必做**，`eth0` 是全 LAN 上联）：
- Proxmox 里打开 VM 201 的控制台，或用 `qm terminal 201`
- 记下 `pct/ssh` 之外的控制台路径

0.2 记录基线（在 Openwrt-Relay 上执行）：
```sh
date; uname -a
ps w | grep -E 'fakesip|fakehttp' | grep -v grep
nft list ruleset > /tmp/nft-before.txt; wc -l /tmp/nft-before.txt
ls -l /usr/sbin/fakesip /usr/sbin/fakehttp
uci show fakesip > /tmp/uci-fakesip-before.txt; uci show fakehttp > /tmp/uci-fakehttp-before.txt
```

0.3 在 OPNsense 侧记基线（任选其一）：
- 控制台：`pfctl -si | grep -i short`（记下数值），`pfctl -si | grep -i block`
- 或让 Hermes 通过 MCP 取一份最近日志的 `reason=short` 计数与 pkt/s

0.4 全量备份（配置 + 二进制 + 载荷）：
```sh
sysupgrade -b /tmp/sysupgrade-$(date +%F-%H%M).tar.gz
mkdir -p /root/rollback/fake-restore
cp -a /usr/sbin/fakesip /usr/sbin/fakehttp /root/rollback/fake-restore/
cp -a /etc/init.d/fakesip /etc/init.d/fakehttp /root/rollback/fake-restore/
cp -a /etc/config/fakesip /etc/config/fakehttp /root/rollback/fake-restore/ 2>/dev/null
cp -a /etc/fakesip /etc/fakehttp /root/rollback/fake-restore/
ls -R /root/rollback/fake-restore
```
把备份也拉到 PVE 宿主机一份：`scp`/`qm guest` 任一路径，或 `pct push` 不适用（VM）→ 用 `scp root@<relay>:/tmp/sysupgrade-*.tar.gz /root/`。

0.5 确认包名与内核支持（不安装）：
```sh
apk update && apk list 2>/dev/null | grep -i fakeflow
zcat /proc/config.gz 2>/dev/null | grep -E 'BPF_SYSCALL|NET_CLS_BPF|NET_SCH_INGRESS|DUMMY|TUN'
ls /sys/fs/bpf >/dev/null && echo bpf-fs-ok
tc qdisc show dev eth0
```

**通过标准**：控制台可用、备份已落地、`tc` 无既有 egress priority 1 过滤器冲突、内核配置齐全。
**不通过就停**，不要进阶段 1。

---

## 阶段 1 · 安装但不启用（失败不影响业务）

1.1 从 Releases 取 25.12 APK（x86_64 主程序 + LuCI）：
```sh
cd /tmp
wget -O fakeflow.apk <Releases 里 25.12 x86_64 的 APK 链接>
sha256sum fakeflow.apk        # 与 Release 页面的 SHA256 对上再继续
apk add --allow-untrusted ./fakeflow.apk
apk info -L fakeflow | head -20
command -v fakeflow && fakeflow --help | head -20
```

1.2 确认**没有自动启动**、也没有挂 TC：
```sh
/etc/init.d/fakeflow status 2>/dev/null; echo "rc=$?"
ip -br link | grep -iE 'dummy|ff_|fake' || echo "无私有设备（正确）"
tc filter show dev eth0 egress | head
nft list tables | grep -E 'fakesip|fakehttp'    # 旧表应仍然在
```
若发现自动启动了：`/etc/init.d/fakeflow stop && /etc/init.d/fakeflow disable`。

---

## 阶段 2 · 配置与校验（仍不启用）

2.1 迁移载荷（单一模板上限，先各留一个）：
```sh
mkdir -p /etc/fakeflow/payloads/tcp /etc/fakeflow/payloads/udp
cp /etc/fakehttp/payload_huabanspeed_up_1.bin /etc/fakeflow/payloads/tcp/up.bin
cp /etc/fakesip/payload_wechat_voice_1.bin     /etc/fakeflow/payloads/udp/voice.bin
ls -l /etc/fakeflow/payloads/tcp /etc/fakeflow/payloads/udp
```
> 说明：fake-flow 每协议支持最多 8 条模板轮换（停用条目跳过）；起步可先各放 1 条，按需再加。

2.2 写 `/etc/config/fakeflow`（保守起步：`ttl=2`、低速率）；也可在 LuCI → 服务 → FakeFlow 页面配置。默认模板见 `fakeflow/files/fakeflow.config`：
```sh
uci set fakeflow.injection.ttl='2'
uci set fakeflow.injection.rate='200'
uci set fakeflow.injection.burst='400'
# 模板（每协议一条 custom，file 指向 /etc/fakeflow/payloads/<proto>/ 下的文件名）：
#   config tcp_payload/udp_payload 的字段按 docs/schema-v2.md 填写
uci commit fakeflow
```

2.3 校验（默认读 UCI；`` 可选）：
```sh
fakeflow check       # 只读：配置语义 / 接口 / TC 冲突 / 资源
fakeflow validate    # 同 check + 接口探测
```
**通过标准**：两条都退出 0，无 TC 冲突告警。

---

## 阶段 3 · 切换（约 3 分钟，有业务中断风险）

3.1 先挂看门狗（10 分钟没被取消就自动回滚）：
```sh
nohup sh -c 'sleep 600; if ! /etc/init.d/fakeflow status >/dev/null 2>&1; then
  /etc/init.d/fakeflow stop; /etc/init.d/fakeflow disable
  /etc/init.d/fakesip enable; /etc/init.d/fakesip start
  /etc/init.d/fakehttp enable; /etc/init.d/fakehttp start
fi' >/tmp/watchdog.log 2>&1 &
echo $! > /tmp/watchdog.pid
```

3.2 停旧并确认清理干净：
```sh
/etc/init.d/fakehttp stop; /etc/init.d/fakehttp disable
/etc/init.d/fakesip  stop; /etc/init.d/fakesip  disable
sleep 2
ps w | grep -E 'fakesip|fakehttp' | grep -v grep || echo "旧进程已停"
nft list tables | grep -E 'fakesip|fakehttp' || echo "旧 nft 表已清"
```

3.3 起新：
```sh
/etc/init.d/fakeflow enable
/etc/init.d/fakeflow start
sleep 3
/etc/init.d/fakeflow status; echo "rc=$?"
fakeflow status
ip -br link | grep -iE 'dummy|ff_|fake'
tc filter show dev eth0 egress | head
```

3.4 **立刻做连通性冒烟**（不通就走阶段 6）：
```sh
ping -c3 10.0.0.1          # OPNsense
ping -c3 223.5.5.5         # 出网
nslookup www.baidu.com 10.0.0.1
```

---

## 阶段 4 · 验证（约 20 分钟）

| # | 检查 | 命令 | 通过标准 |
|---|---|---|---|
| 4.1 | 注入统计 | `fakeflow stats --json` | `tcp_eligible` / `udp_early` 有增长；`build_failed`、`map_failed`、`skip_layout` 为 0 |
| 4.2 | **GSO 跳过**（最关键） | `fakeflow stats --json` 里 `skip_gso` | 为 0；若持续增长 → `ethtool -K eth0 gro off gso off tso off` 后清统计再看 |
| 4.3 | 限流 | 同上 `rate_limited` | 观测窗内为小值；长期满额说明 rate 太低 |
| 4.4 | **OPNsense 侧噪音归零** | 控制台 `pfctl -si \| grep -i short`（间隔 60s 取两次） | 计数不再增长（旧版每分钟上百） |
| 4.5 | 真业务未受影响 | 浏览器打开网页、Tailscale `tailscale status` / 手机语音、BT/下载各试一次 | 均可正常使用；无异常 RST |
| 4.6 | 假包形态正确 | 在 OPNsense 上抓：`tcpdump -ni vtnet0 'ip6 and udp and port 3478' -c 20 -vv` | 假包 TTL 为 2（不再是 48），UDP 长度字段与帧长自洽；`pfctl -si \| grep short` 不涨 |

4.4/4.6 我可以用 MCP 直接取 OPNsense 日志做前后对比，喊我就行。

**通过标准**：4.1–4.6 全过 → 取消看门狗并进入观察期。

```sh
kill "$(cat /tmp/watchdog.pid)"; echo "看门狗已取消"
```

---

## 阶段 5 · 观察与调参（24 小时）

5.1 每小时看一次：
```sh
fakeflow stats --json
top -bn1 | head -12
```
关注：CPU（BPF 全内联，正常应低于旧方案）、`skip_gso`、`build_failed`、`rate_limited`。

5.2 稳定后按需放开（对应旧配置 `-y 75`、1000/s）：
```sh
uci set fakeflow.injection.ttl='3'
uci set fakeflow.injection.percent='75'
uci set fakeflow.injection.rate='1000'
uci set fakeflow.injection.burst='2000'
uci commit fakeflow && fakeflow reload
```
每次只改一项，改完重跑阶段 4.4/4.5。

5.3 若 `ttl=3` 后对端出现异常 RST（少见但可能，CDN 节点近）：退回 `ttl=2`。

---

## 阶段 6 · 回滚（任何时候，约 2 分钟）

```sh
# 1) 停新
/etc/init.d/fakeflow stop
/etc/init.d/fakeflow disable
# 2) 清理（仅在 stop 没清干净时）
ip -br link | grep -iE 'dummy|ff_|fake'      # 若有残留 name，逐个 ip link del <name>
tc filter show dev eth0 egress | head        # 确认没有 fakeflow 的 clsact 过滤器
# 3) 起旧
/etc/init.d/fakesip  enable; /etc/init.d/fakesip  start
/etc/init.d/fakehttp enable; /etc/init.d/fakehttp start
sleep 3
ps w | grep -E 'fakesip|fakehttp' | grep -v grep
nft list tables | grep -E 'fakesip|fakehttp'
# 4) 冒烟
ping -c3 10.0.0.1; ping -c3 223.5.5.5
```
若 `/etc/init.d/*` 脚本丢失：从 `/root/rollback/fake-restore/` 拷回，或 `sysupgrade -r /tmp/sysupgrade-*.tar.gz` 整机恢复（会重启网络，慎用）。

**极端情况：切换后完全失联**
1. Proxmox 控制台进 VM 201
2. `/etc/init.d/fakeflow stop; /etc/init.d/fakeflow disable`
3. 仍不通：`ip -br link`／`tc qdisc show` 找残留，删掉 fakeflow 建的 dummy/clsact
4. 最后手段：`sysupgrade -r /tmp/sysupgrade-*.tar.gz`，然后重启

---

## 判定表（症状 → 动作）

| 症状 | 可能原因 | 动作 |
|---|---|---|
| `status` 显示未运行，日志报 verifier 失败 | 内核/编译器与 BPF 对象不匹配 | 回滚；升级 APK 或等作者适配该内核 |
| 注入计数不涨，`skip_gso` 猛涨 | eth0 GRO/TSO 聚合 | `ethtool -K eth0 gro off gso off tso off`，再看 |
| 注入不涨，`skip_private` 猛涨 | 目的地址被判私有 | 确认不是内网实验流量；必要时 `allow_private=true`（仅实验） |
| 注入不涨，`ttl_unknown` + `skip_near` 猛涨 | 远端 TTL 拿不到 / 假包会到达对端 | 保持 `ttl=2`；或调低 `dynamic_percent` |
| `rate_limited` 长期满额 | 预算太低 | 提高 `max_packets_per_second`/`burst`，一次一档 |
| 业务偶发 RST/重传 | 假包真的到达了对端 | 降 `ttl`；把 `estimate_hops` 保持 true |
| OPNsense 上仍见 `short` | 旧 fakesip 没停干净 | `ps w`、`nft list tables` 复查 |

---

## 附：本次迁移的已知取舍（写进变更记录）

1. 模板池每协议最多 8 条轮换（停用跳过），迁移起步可先各放 1 条；TLS 用 `getrandom`，SIP 是固定字符串，指纹更强。
2. 旧版 `-y 75` 语义 → `dynamic_percent=75`；旧版「conntrack 前 5 包」→「每流双向计数 5 包」。
3. L2 支持 14/18/22/26/30 字节布局，三层 VLAN 会被跳过（当前拓扑用不到）。
4. fake-flow 现为 1.0、单维护者；升级 OpenWrt 内核后必须先 `fakeflow check` 再 `run`。
