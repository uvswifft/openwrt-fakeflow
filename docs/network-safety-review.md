# 网络安全性复审（2026-12-28）

起因：测试机 `10.100.0.253` 在一次真机验收后失联（ICMP 不通、本机 ARP 无记录），
主人判断是「网卡被整死了」。本文按「这套代码能怎样把一台设备搞到失联」逐条审，
并把能改的直接改掉。

审查范围：`ebpf/bpf/*.c`（TC 程序返回值）、`ebpf/user/lifecycle.c`（挂载/摘除/接口刷新）、
`ebpf/user/attach.c`、`files/fakeflow.init`（procd 启停）。

---

## 一、结论

- 代码里**没有**主动去挂 eth0 的逻辑，但有 3 处「能把管理流量丢掉、且失联后无法自救」的设计缺陷，本次全部修掉。
- 这次失联的**头号嫌疑不是代码，是磁盘**：我为了绕开 OOM，往 236 MiB 的 `/overlay`
  `dd` 了一个 184 MiB 的 swapfile（此时 overlay 已用 51 MiB）。overlay 基本写满后，
  开机阶段 uci/网络状态写不进去，表现就是「网卡起不来」。这条已写进运维红线。

## 二、发现与处置

| 编号 | 严重度 | 位置 | 问题 | 触发条件 | 处置 |
|---|---|---|---|---|---|
| N1 | P0 | `observer.bpf.c:135`（原） | 观测程序里有一处 `return TC_ACT_SHOT` | `skb->cb` 里的 64 位 id 撞上 `requests` 表里残留项、但 ifindex/generation 对不上 | **已改为 `TC_ACT_UNSPEC`**。`cb` 是内核多个子系统共用的字段，真实网卡上完全可能撞上；撞上就随机丢一条业务/管理报文 |
| N2 | P0 | `lifecycle.c` 启动流程 | 没有管理口概念，配置里写了哪个接口就往哪个接口挂 tcx link | 用户把接口填成 LAN/WAN（承载默认路由那张） | **已加保护**：读 `/proc/net/route` 找默认路由接口，命中即拒绝启动并给出中文原因；运行期 `refresh()` 也会再拦一次。确需如此需显式 `FAKEFLOW_ALLOW_MANAGEMENT=1` |
| N3 | P0 | `lifecycle.c` / `main.c` / `fakeflow.init` | daemon 被 OOM/SIGKILL 后，挂在自建 dummy 上的 tc filter 不会自己消失，且**没有任何离线自救入口** | 加载期内存不足被 kill（本次就发生过两次） | **已加 `fakeflow panic`**：读运行目录的 `filters` 状态文件，逐条 `tc filter del` 并删除自建 dummy；`init.d stop` 在发现实例已死时也会自动调用 |
| N4 | P1 | `fakeflow.init` | 写配置前不检查磁盘余量 | `/overlay`（`/etc`）写满，配置/密钥/网络状态落不下去 | daemon 现直读 UCI、不落盘配置，磁盘余量检查已不适用；运维红线保留（§四 1） |
| N5 | P1 | `tests/check_no_drop.sh`（新增） | 没有机制阻止「观测程序里出现 DROP」这类回归 | 后人（或我）再往 `observer.bpf.c` 里加 `TC_ACT_SHOT` | **已加回归闸门**：脚本扫描 `observer.bpf.c` 非注释行，出现 `TC_ACT_SHOT` 即失败 |
| N6 | P2 | `attach.c:ff_priority_available` | 只按 `pref 1 ` 字符串判断是否冲突，不认 `pref 2`（`ff_drop`） | 已有别的工具在 egress 用了 pref 2 | 未改。风险低（只影响自建 dummy），记录待办 |
| N7 | P2 | `refresh()` | 接口消失/改名时只 `forget_index`，不做「这接口是不是管理口」的二次判断 | 接口名在运行期变化 | 已在 N2 里一并覆盖（`refresh()` 挂载前调用 `mgmt_blocked()`） |
| N8 | 说明 | `lifecycle.c` 头部 | tcx link 未 pin，进程退出/被杀会自动摘除；`ff_attach` 的 tc filter 不会 | —— | 设计正确，保留；风险集中在 tc filter 一侧，已由 N3 兜底 |

## 三、为什么这次失联「救不回来」

1. 设备只有一张网卡，SSH 是唯一入口；`/etc/init.d/fakeflow` 是自启状态（`START=95`），
   一旦开机阶段出问题，人在外面没有任何入口。
2. 我动手前没有清点「这轮改了哪些 UCI 键、`insmod` 了哪些模块、在 `/overlay` 落了什么文件」，
   失联后只能盲猜（先后猜过 TC 挂错口、模块残留，最后才想到磁盘）。

## 四、运维红线（写进流程，不只是这一次）

1. **禁止往 `/overlay` 放超过 20% 容量的一次性文件**（swapfile、镜像、日志包一律不行）。
   需要临时空间放 `/tmp`（tmpfs），需要 swap 就改 VM 内存。
2. **动网络栈之前先确认三件事**：是否有控制台/快照可回滚、`/etc/init.d/<pkg>` 是否已 disable、
   失联后的恢复命令是什么（本轮就是 `fakeflow panic`）。
3. **验收一律用自建 dummy/veth**，配置里的接口名不允许填承载默认路由的接口（现在代码会拒绝）。
4. 每次改动后立刻把「改了哪些共享状态」写进 PROGRESS.md，失联时按记录排查，不靠猜。

## 五、验证方式

```
sh tests/check_no_drop.sh                       # N5：观测程序无 DROP
gcc ... tests/config_test.c && ./config_test    # 单测仍全绿
./fakeflow check          # 当前 UCI 配置（把接口配成默认路由口时）→ N2：应报「承载默认路由（管理口），拒绝挂载」
./fakeflow panic --runtime-dir <dir>            # N3：无残留时输出 OK detached
```
