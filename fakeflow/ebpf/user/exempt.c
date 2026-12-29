/* SPDX-License-Identifier: GPL-2.0-only */
#include "fakeflow.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ff_l4_parse(const char *s) {
    if (!strcmp(s, "tcp")) return FF_L4_TCP;
    if (!strcmp(s, "udp")) return FF_L4_UDP;
    if (!strcmp(s, "any")) return FF_L4_ANY;
    return 0;
}

const char *ff_l4_name(unsigned v) {
    switch (v) {
    case FF_L4_TCP: return "tcp";
    case FF_L4_UDP: return "udp";
    case FF_L4_ANY: return "any";
    default: return "?";
    }
}

int ff_family_parse(const char *s) {
    if (!strcmp(s, "ipv4")) return FF_FAM_IPV4;
    if (!strcmp(s, "ipv6")) return FF_FAM_IPV6;
    if (!strcmp(s, "any")) return FF_FAM_ANY;
    return 0;
}

const char *ff_family_name(unsigned v) {
    switch (v) {
    case FF_FAM_IPV4: return "ipv4";
    case FF_FAM_IPV6: return "ipv6";
    case FF_FAM_ANY: return "any";
    default: return "?";
    }
}

int ff_dir_parse(const char *s) {
    if (!strcmp(s, "ingress")) return FF_DIR_INGRESS;
    if (!strcmp(s, "egress")) return FF_DIR_EGRESS;
    if (!strcmp(s, "both")) return FF_DIR_BOTH;
    return 0;
}

const char *ff_dir_name(unsigned v) {
    switch (v) {
    case FF_DIR_INGRESS: return "ingress";
    case FF_DIR_EGRESS: return "egress";
    case FF_DIR_BOTH: return "both";
    default: return "?";
    }
}

int ff_run_mode_parse(const char *s) {
    if (!strcmp(s, "ipv4")) return FF_RUN_IPV4;
    if (!strcmp(s, "ipv6")) return FF_RUN_IPV6;
    if (!strcmp(s, "both")) return FF_RUN_BOTH;
    return 0;
}

const char *ff_run_mode_name(unsigned v) {
    switch (v) {
    case FF_RUN_IPV4: return "ipv4";
    case FF_RUN_IPV6: return "ipv6";
    case FF_RUN_BOTH: return "both";
    default: return "?";
    }
}

static int all_digits(const char *s) {
    if (!*s) return 0;
    for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

/* family: 4 = IPv4 CIDR，6 = IPv6 CIDR。 */
static int cidr_valid(const char *s, int family) {
    char addr[INET6_ADDRSTRLEN];
    const char *slash = strchr(s, '/');
    unsigned long prefix = family == 4 ? 32 : 128;
    size_t n;

    if (slash) {
        n = (size_t)(slash - s);
        if (!n || n >= sizeof(addr)) return 0;
        if (!all_digits(slash + 1) || strlen(slash + 1) > 3) return 0;
        prefix = strtoul(slash + 1, NULL, 10);
    } else {
        n = strlen(s);
        if (!n || n >= sizeof(addr)) return 0;
    }
    memcpy(addr, s, n);
    addr[n] = 0;

    unsigned char buf[16];
    if (inet_pton(family == 4 ? AF_INET : AF_INET6, addr, buf) != 1) return 0;
    return prefix <= (unsigned long)(family == 4 ? 32 : 128);
}

int ff_addr_list_valid(const struct ff_addr_list *l, unsigned family, char *error, size_t cap) {
    for (unsigned i = 0; i < l->count; i++) {
        const char *v = l->v[i];
        if (family == FF_FAM_ANY) {
            snprintf(error, cap, "address fields must be empty: %s", v);
            return -1;
        }
        if (!cidr_valid(v, family == FF_FAM_IPV4 ? 4 : 6)) {
            snprintf(error, cap, "invalid %s CIDR: %s", family == FF_FAM_IPV4 ? "IPv4" : "IPv6", v);
            return -1;
        }
        for (unsigned j = 0; j < i; j++)
            if (!strcmp(v, l->v[j])) {
                snprintf(error, cap, "duplicate address: %s", v);
                return -1;
            }
    }
    return 0;
}

/* "53" 或 "1000-2000"，端口 1..65535，区间起点 <= 终点。 */
static int port_spec_valid(const char *s) {
    const char *dash = strchr(s, '-');
    char buf[FF_PORT_LEN];
    unsigned long a, b;
    size_t n;

    if (!dash) {
        if (!all_digits(s) || strlen(s) > 5) return 0;
        a = strtoul(s, NULL, 10);
        return a >= 1 && a <= 65535;
    }
    n = (size_t)(dash - s);
    if (!n || n >= sizeof(buf)) return 0;
    if (!all_digits(dash + 1) || strlen(dash + 1) > 5) return 0;
    memcpy(buf, s, n);
    buf[n] = 0;
    if (!all_digits(buf)) return 0;
    a = strtoul(buf, NULL, 10);
    b = strtoul(dash + 1, NULL, 10);
    if (a < 1 || a > 65535 || b < 1 || b > 65535) return 0;
    return a <= b;
}

int ff_port_list_valid(const struct ff_port_list *l, char *error, size_t cap) {
    for (unsigned i = 0; i < l->count; i++) {
        const char *v = l->v[i];
        if (!port_spec_valid(v)) {
            snprintf(error, cap, "port must be 1..65535 or a range a-b (a <= b): %s", v);
            return -1;
        }
        for (unsigned j = 0; j < i; j++)
            if (!strcmp(v, l->v[j])) {
                snprintf(error, cap, "duplicate port: %s", v);
                return -1;
            }
    }
    return 0;
}

/* ---- P5：把文本规则编译成内核结构（struct ff_exempt_rule） ---------------
 * 上面 *_valid 已做过语法校验；这里做二次解析并填充二进制，失败就让整份配置
 * 失败，绝不把解析不了的规则静默降级成 any（那会误绕过应当注入的流量）。 */

/* "CIDR or bare address"（可选 /前缀）→ 16 字节地址 + 前缀长度。
 * IPv4 只写前 4 字节，其余保持 0（内核定长 16 字节比较依赖这一点）。 */
static int cidr_binary(const char *s, int family, unsigned char *out, unsigned char *prefix) {
    char addr[INET6_ADDRSTRLEN];
    const char *slash = strchr(s, '/');
    unsigned long p = family == 4 ? 32 : 128;
    size_t n = slash ? (size_t)(slash - s) : strlen(s);

    if (!n || n >= sizeof(addr)) return -1;
    if (slash) {
        char *end;
        if (!all_digits(slash + 1) || strlen(slash + 1) > 3) return -1;
        p = strtoul(slash + 1, &end, 10);
        if (*end || p > (unsigned long)(family == 4 ? 32 : 128)) return -1;
    }
    memcpy(addr, s, n);
    addr[n] = 0;
    memset(out, 0, 16);
    if (inet_pton(family == 4 ? AF_INET : AF_INET6, addr, out) != 1) return -1;
    *prefix = (unsigned char)p;
    return 0;
}

/* "53" / "1000-2000" → 闭区间 [lo, hi]，主机序。 */
static int port_binary(const char *s, unsigned short *lo, unsigned short *hi) {
    const char *dash = strchr(s, '-');
    char buf[FF_PORT_LEN];
    unsigned long a, b;
    size_t n;

    if (!dash) {
        if (!all_digits(s) || strlen(s) > 5) return -1;
        a = strtoul(s, NULL, 10);
        if (a < 1 || a > 65535) return -1;
        *lo = *hi = (unsigned short)a;
        return 0;
    }
    n = (size_t)(dash - s);
    if (!n || n >= sizeof(buf)) return -1;
    if (!all_digits(dash + 1) || strlen(dash + 1) > 5) return -1;
    memcpy(buf, s, n);
    buf[n] = 0;
    if (!all_digits(buf)) return -1;
    a = strtoul(buf, NULL, 10);
    b = strtoul(dash + 1, NULL, 10);
    if (a < 1 || a > 65535 || b < 1 || b > 65535 || a > b) return -1;
    *lo = (unsigned short)a;
    *hi = (unsigned short)b;
    return 0;
}

static int rule_fail(char *error, size_t cap, unsigned rule, const char *field, const char *v) {
    snprintf(error, cap, "exemption rule #%u %s cannot be parsed: %s", rule + 1, field, v);
    return -1;
}

/* 把 16 字节网络序地址 + 前缀长度压成掩码形式（见 abi.h 的 ff_exempt_addr 说明）。 */
static void addr_words(const unsigned char *b, unsigned char prefix, struct ff_exempt_addr *a) {
    unsigned char mask[16];

    memset(a, 0, sizeof(*a));
    memcpy(&a->hi, b, 8);
    memcpy(&a->lo, b + 8, 8);
    memset(mask, 0, sizeof(mask));
    for (unsigned i = 0; i < 16 && i * 8 < prefix; i++) {
        unsigned rem = prefix - i * 8;
        mask[i] = rem >= 8 ? 0xff : (unsigned char)(0xffu << (8 - rem));
    }
    memcpy(&a->mhi, mask, 8);
    memcpy(&a->mlo, mask + 8, 8);
}

int ff_exempt_compile(struct ff_options *o, char *error, size_t cap) {
    int family;
    unsigned n = 0;

    o->exempt_published = 0;
    memset(o->exempt_kernel, 0, sizeof(o->exempt_kernel));
    /* 总开关关闭：一条都不进内核；各条自己的启用状态仍留在配置里（R3.2）。 */
    if (!o->exemptions_enabled) return 0;

    for (unsigned i = 0; i < o->exempt_count; i++) {
        const struct ff_exempt *r = &o->exempt[i];
        struct ff_exempt_rule *k;

        if (!r->enabled) continue;      /* 停用规则不占序号、不参与“先命中先结束” */
        if (n >= FF_MAX_EXEMPT) break;
        k = &o->exempt_kernel[n];
        memset(k, 0, sizeof(*k));
        k->l4 = r->l4;
        k->family = r->family;
        k->dir = r->dir;
        /* family = any 时两个地址列表必须为空（validate 已保证），这里不会解析。 */
        family = r->family == FF_FAM_IPV4 ? 4 : 6;

        for (unsigned j = 0; j < r->src.count; j++) {
            unsigned char bytes[16], prefix = 0;
            if (j >= FF_EXEMPT_VALUES) return rule_fail(error, cap, i, "too many source IPs (max 8)", r->src.v[j]);
            if (cidr_binary(r->src.v[j], family, bytes, &prefix))
                return rule_fail(error, cap, i, "source IP ", r->src.v[j]);
            addr_words(bytes, prefix, &k->src[j]);
            k->src_count = j + 1;
        }
        for (unsigned j = 0; j < r->dst.count; j++) {
            unsigned char bytes[16], prefix = 0;
            if (j >= FF_EXEMPT_VALUES) return rule_fail(error, cap, i, "too many destination IPs (max 8)", r->dst.v[j]);
            if (cidr_binary(r->dst.v[j], family, bytes, &prefix))
                return rule_fail(error, cap, i, "destination IP ", r->dst.v[j]);
            addr_words(bytes, prefix, &k->dst[j]);
            k->dst_count = j + 1;
        }
        for (unsigned j = 0; j < r->sport.count; j++) {
            if (j >= FF_EXEMPT_VALUES) return rule_fail(error, cap, i, "too many source ports (max 8)", r->sport.v[j]);
            if (port_binary(r->sport.v[j], &k->sport_lo[j], &k->sport_hi[j]))
                return rule_fail(error, cap, i, "source port", r->sport.v[j]);
            k->sport_count = j + 1;
        }
        for (unsigned j = 0; j < r->dport.count; j++) {
            if (j >= FF_EXEMPT_VALUES) return rule_fail(error, cap, i, "too many destination ports (max 8)", r->dport.v[j]);
            if (port_binary(r->dport.v[j], &k->dport_lo[j], &k->dport_hi[j]))
                return rule_fail(error, cap, i, "destination port", r->dport.v[j]);
            k->dport_count = j + 1;
        }
        n++;
    }
    o->exempt_published = n;
    return 0;
}
