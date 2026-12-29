/* SPDX-License-Identifier: GPL-2.0-only */
/* 内置豁免清单（JSON）；配置输出不再提供 TOML dump（daemon 直接读 UCI）。 */
#include "fakeflow.h"
#include <string.h>

/* 内置豁免（11 层）：与 v42 样张表格一一对应，字段 layer / condition / description。
 * P5 内核层实现后这里的文案与顺序以内核行为为准，页面只展示、不硬编码。 */
static const struct ff_builtin {
    const char *layer;
    const char *condition;
    const char *description;
} ff_builtins[] = {
    { "Protocol", "Non-TCP/UDP packets", "ICMP, OSPF(89), ESP, GRE, etc. are left untouched" },
    { "Address", "Multicast/broadcast (IPv4 ≥224/3, IPv6 ff00::/8)", "DHCP 67/68, mDNS 5353 and LLMNR 5355 are exempt automatically" },
    { "Address", "Private and reserved addresses (10/8, 172.16/12, 192.168/16, 169.254/16, 100.64/10, fc00::/7, fe80::/10, 0/8, 127/8, ::/::1)",
      "Applies when \"Allow private peers\" is off (default off)" },
    { "Address", "Translation/mapping prefixes (::ffff:0:0/96, 64:ff9b::/96, 64:ff9b:1::/48, 2002::/16)",
      "IPv4-mapped, NAT64 and 6to4 are not injected" },
    { "Packet", "GSO/aggregated packets or length > 4096", "Cannot be rewritten safely; skipped" },
    { "Packet", "Non-first fragment", "Only the first fragment triggers; later fragments pass through unchanged" },
    { "Packet", "IPv6 extension headers (except Fragment)", "Skipped if unparseable" },
    { "TCP", "Bad header length, SYN-ACK with data, MD5/AO options", "Handshake is skipped" },
    { "Injection", "TTL ≥ estimated hop count", "Fake packet would reach the peer; injection skipped this time" },
    { "Quota", "≤3 batches per handshake, first 5 UDP packets, token bucket rate limit", "Prevents runaway injection volume" },
    { "Run mode", "Disabled address family", "With IPv4-only or IPv6-only, the other family is not processed at all" },
};

static void json_string(FILE *out, const char *s) {
    fputc('"', out);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { fputc('\\', out); fputc(c, out); }
        else if (c == '\n') fputs("\\n", out);
        else if (c == '\t') fputs("\\t", out);
        else if (c < 0x20) fprintf(out, "\\u%04x", c);
        else fputc(c, out);
    }
    fputc('"', out);
}

int ff_dump_builtin(FILE *out) {
    fputc('[', out);
    for (unsigned i = 0; i < sizeof(ff_builtins) / sizeof(ff_builtins[0]); i++) {
        if (i) fputc(',', out);
        fputs("{\"layer\":", out); json_string(out, ff_builtins[i].layer);
        fputs(",\"condition\":", out); json_string(out, ff_builtins[i].condition);
        fputs(",\"description\":", out); json_string(out, ff_builtins[i].description);
        fputc('}', out);
    }
    fputs("]\n", out);
    return 0;
}
