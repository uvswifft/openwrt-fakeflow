/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FAKEFLOW_ABI_H
#define FAKEFLOW_ABI_H
#include <linux/types.h>
#define FF_PAYLOAD_MAX 1200
#define FF_INTERFACES 8
#define FF_NS 1000000000ULL
#define FF_REQUEST_NS (1 * FF_NS)

/* P5 固量：每协议模板池 8 条、自定义豁免 32 条、每条规则每字段 8 个值。
 * 这些是编译期常量，map 容量与内核循环边界都由它们推出，不要按配置动态化。 */
#define FF_TCP_POOL 8
#define FF_UDP_POOL 8
#define FF_POOL_MAX 8          /* max(FF_TCP_POOL, FF_UDP_POOL)，用于池 key 步进 */
#define FF_EXEMPT 32
#define FF_EXEMPT_VALUES 8

/* 世代容量：池模板 / 池元数据 / 豁免的 map key 都由世代推得。
 * FF_GENERATIONS 是“可同时存在”的世代数（实际只留 2 个，见 lifecycle reap），
 * 决定 map 的 max_entries；世代号本身另受 FF_GEN_MAX 约束以免 key 乘出 32 位。 */
#define FF_GENERATIONS 16
#define FF_POOL_SLOTS (FF_GENERATIONS * 2 * FF_POOL_MAX)  /* 8/8 条池 × 2 协议 × 4 世代 */
#define FF_POOL_KEYS (FF_GENERATIONS * 2)                 /* 每 世代+协议 一条元数据 */
#define FF_EXEMPT_SLOTS (FF_GENERATIONS * FF_EXEMPT)      /* 16 世代 × 32 条 */
#define FF_GEN_MAX 0x07fffff0u                            /* gen*FF_EXEMPT 不溢出 __u32 */

/* 配置世代/协议/序号 → map key。templates 沿用 P1–P4 的旧键（gen*2+proto，
 * 存 legacy 首条模板，键布局不变）；pool_templates / pools / exemptions 是 P5 新增 map。 */
#define FF_TEMPLATE_KEY(gen, proto) ((__u32)((gen) * 2u + (proto)))
#define FF_POOL_KEY(gen, proto) ((__u32)((gen) * 2u + (proto)))
#define FF_POOL_TEMPLATE_KEY(gen, proto, idx) \
    ((__u32)((gen) * (2u * FF_POOL_MAX) + (proto) * FF_POOL_MAX + (idx)))
#define FF_EXEMPT_KEY(gen, idx) ((__u32)((gen) * FF_EXEMPT + (idx)))

/* ff_config.mode：与用户态 enum ff_run_mode 同值（1=仅 IPv4，2=仅 IPv6，3=双栈）。 */
#define FF_MODE_IPV4 1
#define FF_MODE_IPV6 2
#define FF_MODE_BOTH 3

/* 豁免规则的 l4 / family / dir 取值：与用户态 enum ff_l4 / ff_family /
 * ff_direction 同值。用户态枚举直接用这些宏初始化，两边不会漂。 */
#define FF_EX_L4_TCP 1
#define FF_EX_L4_UDP 2
#define FF_EX_L4_ANY 3
#define FF_EX_FAM_IPV4 1
#define FF_EX_FAM_IPV6 2
#define FF_EX_FAM_ANY 3
#define FF_EX_DIR_INGRESS 1
#define FF_EX_DIR_EGRESS 2
#define FF_EX_DIR_BOTH 3

enum ff_mode { FF_ETHERNET, FF_L3, FF_PPPOE };
enum ff_stat {
    FF_TCP_SYN, FF_TCP_ELIGIBLE, FF_TFO_STRIPPED, FF_SKIP_SYNACK_DATA,
    FF_UDP_NEW, FF_UDP_EARLY, FF_UDP_EXHAUSTED,
    FF_ATTEMPT, FF_BUILD_OK, FF_SUBMIT_OK, FF_CLONE_FAILED, FF_BUILD_FAILED,
    FF_SKIP_PRIVATE, FF_SKIP_NEAR, FF_TTL_UNKNOWN, FF_SKIP_FRAGMENT,
    FF_SKIP_GSO, FF_SKIP_LAYOUT, FF_MAP_FAILED, FF_REQUEST_EXPIRED,
    FF_RATE_LIMITED, FF_LEASE_EXPIRED, FF_INTERNAL, FF_SKIP_AUTH,
    FF_SKIP_MTU, FF_TFO_FAILED,
    /* P5 只在末尾追加；上面每项的序号保持不变（stats map 按序号上报）。 */
    FF_SKIP_EXEMPT, FF_POOL_EMPTY,
    FF_STATS_MAX
};
/* 前 16 个字段（到 allow_private）是 P1–P4 的布局，禁止重排；
 * P5 字段只允许追加在末尾。 */
struct ff_config {
    __u32 generation, tcp_enabled, udp_enabled, directions;
    __u32 strip_tfo, tcp_batches, udp_both, udp_packets;
    __u32 udp_idle, ttl, repeat, estimate_hops;
    __u32 percent, rate, burst, allow_private;
    __u32 mode, tcp_pool, udp_pool, exempt_count, exemptions;
    __u32 allow_management;
};
struct ff_interface {
    __u32 generation, slot, mode, mtu, builder;
};
struct ff_template { __u32 len; __u8 data[FF_PAYLOAD_MAX]; };
/* 每个 世代+协议 的池元数据。cursor 由 builder 用 __sync_fetch_and_add 推进。 */
struct ff_pool { __u32 count, cursor; };
/* 内核侧豁免规则（单条）。地址按报文方向存“源/目的”，空列表 = 任意。
 * 命名为 ff_exempt_rule：用户态配置模型已有 struct ff_exempt，不能同名。
 *
 * 地址用「预计算掩码 + 两个字」表示：mhi/mlo 是前缀对应的 0xff 掩码字节，
 * hi/lo 是网络序地址的前 8 字节 / 后 8 字节（按字节原样 memcpy，与 CPU 字节序无关）。
 * 匹配只需 ((a_hi ^ hi) & mhi) | ((a_lo ^ lo) & mlo) == 0 —— 真机实测：
 * 原先 16 字节逐字节循环 + 32 条规则会撑到 verifier 吃满 78 MiB 被 OOM killer 杀掉。 */
struct ff_exempt_addr {
    __u64 hi, lo;
    __u64 mhi, mlo;
};
struct ff_exempt_rule {
    __u32 l4, family, dir;
    __u32 src_count, dst_count, sport_count, dport_count;
    struct ff_exempt_addr src[FF_EXEMPT_VALUES];
    struct ff_exempt_addr dst[FF_EXEMPT_VALUES];
    __u16 sport_lo[FF_EXEMPT_VALUES], sport_hi[FF_EXEMPT_VALUES];
    __u16 dport_lo[FF_EXEMPT_VALUES], dport_hi[FF_EXEMPT_VALUES];
};
struct ff_key {
    __u32 ifindex, generation;
    __u8 local[16], remote[16];
    __u16 local_port, remote_port;
    __u16 vlan[2], vlan_proto[2], session;
    __u8 peer[6], family, protocol;
    __u8 vlan_count, pad;
};
#endif
