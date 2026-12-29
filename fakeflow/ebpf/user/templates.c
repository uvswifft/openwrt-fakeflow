/* SPDX-License-Identifier: GPL-2.0-only */
#include "fakeflow.h"
#include <stdio.h>
#include <string.h>
#include <sys/random.h>

static int custom(const char *dir, const char *name, struct ff_template *t, char *error, size_t cap) {
    char path[FF_DIR_LEN + FF_VALUE_LEN + 2];
    FILE *f;
    int extra, bad;

    if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path)) {
        snprintf(error, cap, "custom payload path too long");
        return -1;
    }
    f = fopen(path, "rb");
    if (!f) {
        snprintf(error, cap, "cannot read custom payload %.200s", path);
        return -1;
    }
    t->len = fread(t->data, 1, FF_PAYLOAD_MAX, f);
    extra = fgetc(f);
    bad = ferror(f);
    fclose(f);
    if (!t->len || extra != EOF || bad) {
        snprintf(error, cap, "custom payload must be a 1..1200 byte file: %.180s", path);
        return -1;
    }
    return 0;
}

static void put16(unsigned char *p, unsigned n) { p[0] = (unsigned char)(n >> 8); p[1] = (unsigned char)n; }

static int tls(struct ff_template *t, const char *hostname) {
    size_t n = strlen(hostname);
    unsigned char *p = t->data;
    unsigned pos = 43;

    if (!n || n > FF_PAYLOAD_MAX - 64) return -1;
    memset(t, 0, sizeof(*t));
    /* TLS 1.2 ClientHello，带 SNI 与单个 cipher suite。 */
    p[0] = 22; p[1] = 3; p[2] = 1; p[5] = 1;
    p[9] = 3; p[10] = 3;
    if (getrandom(p + 11, 32, 0) != 32) return -1;
    p[pos++] = 0; put16(p + pos, 2); pos += 2; put16(p + pos, 0xc02f); pos += 2;
    p[pos++] = 1; p[pos++] = 0;
    put16(p + pos, (unsigned)n + 9); pos += 2;
    put16(p + pos, 0); pos += 2;
    put16(p + pos, (unsigned)n + 5); pos += 2;
    put16(p + pos, (unsigned)n + 3); pos += 2;
    p[pos++] = 0;
    put16(p + pos, (unsigned)n); pos += 2;
    memcpy(p + pos, hostname, n); pos += (unsigned)n;
    put16(p + 3, pos - 5);
    p[6] = (unsigned char)((pos - 9) >> 16);
    p[7] = (unsigned char)((pos - 9) >> 8);
    p[8] = (unsigned char)(pos - 9);
    t->len = pos;
    return 0;
}

static int http(struct ff_template *t, const char *hostname) {
    int n = snprintf((char *)t->data, FF_PAYLOAD_MAX,
        "GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0\r\nAccept: */*\r\nConnection: close\r\n\r\n",
        hostname);
    if (n < 0 || n >= FF_PAYLOAD_MAX) return -1;
    t->len = (unsigned)n;
    return 0;
}

static int sip(struct ff_template *t, const char *uri) {
    const char *body = "v=0\r\no=- 1 1 IN IP4 192.0.2.1\r\ns=-\r\nc=IN IP4 192.0.2.1\r\nt=0 0\r\nm=audio 49170 RTP/AVP 0\r\n";
    int n;

    if (strncmp(uri, "sip:", 4)) return -1;
    n = snprintf((char *)t->data, FF_PAYLOAD_MAX,
        "INVITE %s SIP/2.0\r\nVia: SIP/2.0/UDP 192.0.2.1:5060;branch=z9hG4bKfakeflow\r\n"
        "Max-Forwards: 70\r\nFrom: <sip:caller@example.com>;tag=1\r\nTo: <%s>\r\n"
        "Call-ID: fakeflow@example.com\r\nCSeq: 1 INVITE\r\nContact: <sip:caller@192.0.2.1>\r\n"
        "Content-Type: application/sdp\r\nContent-Length: %u\r\n\r\n%s",
        uri, uri, (unsigned)strlen(body), body);
    if (n < 0 || n >= FF_PAYLOAD_MAX) return -1;
    t->len = (unsigned)n;
    return 0;
}

/* 单条模板：按 type 构造。error 由调用方拼接上下文。 */
static int payload_build(const struct ff_payload *pl, const char *dir, struct ff_template *t,
                         char *error, size_t cap) {
    memset(t, 0, sizeof(*t));
    switch (pl->type) {
    case FF_PT_HTTP:
        if (!ff_text_ok(pl->value)) { snprintf(error, cap, "invalid fake domain"); return -1; }
        if (http(t, pl->value)) { snprintf(error, cap, "HTTP payload too long"); return -1; }
        return 0;
    case FF_PT_TLS:
        if (!ff_text_ok(pl->value)) { snprintf(error, cap, "invalid fake domain"); return -1; }
        if (tls(t, pl->value)) { snprintf(error, cap, "invalid TLS payload (domain too long or RNG failure)"); return -1; }
        return 0;
    case FF_PT_SIP:
        if (!ff_text_ok(pl->value)) { snprintf(error, cap, "invalid SIP URI"); return -1; }
        if (strncmp(pl->value, "sip:", 4)) { snprintf(error, cap, "SIP URI must start with sip:"); return -1; }
        if (sip(t, pl->value)) { snprintf(error, cap, "SIP payload too long"); return -1; }
        return 0;
    case FF_PT_CUSTOM:
        if (strchr(pl->value, '/') || strstr(pl->value, "..")) {
            snprintf(error, cap, "custom payload must be a filename");
            return -1;
        }
        return custom(dir, pl->value, t, error, cap);
    default:
        snprintf(error, cap, "unknown template type");
        return -1;
    }
}

int ff_templates(struct ff_options *o, char *error, size_t cap) {
    struct ff_template scratch;
    char why[256];
    unsigned published[2] = { 0, 0 };

    memset(&o->tcp_template, 0, sizeof(o->tcp_template));
    memset(&o->udp_template, 0, sizeof(o->udp_template));
    memset(o->tcp_templates, 0, sizeof(o->tcp_templates));
    memset(o->udp_templates, 0, sizeof(o->udp_templates));

    /* 逐条构造所有启用的模板：既校验内容，也按 UCI 顺序填满整池
     * （P5 整池发布；停用条目不构造、不进池、不占轮换位置）。 */
    for (int proto = 0; proto < 2; proto++) {
        const struct ff_payload *pool = proto ? o->udp_pool : o->tcp_pool;
        unsigned count = proto ? o->udp_count : o->tcp_count;
        struct ff_template *out = proto ? o->udp_templates : o->tcp_templates;
        /* 自定义载荷按协议分目录：<payload_dir>/tcp|udp/<name> */
        char proto_dir[FF_DIR_LEN + 8];
        snprintf(proto_dir, sizeof(proto_dir), "%s/%s", o->payload_dir, proto ? "udp" : "tcp");
        for (unsigned i = 0; i < count; i++) {
            if (!pool[i].enabled) continue;
            why[0] = 0;
            if (payload_build(&pool[i], proto_dir, &scratch, why, sizeof(why))) {
                snprintf(error, cap, "%s template #%u: %s", proto ? "UDP" : "TCP", i + 1, why);
                return -1;
            }
            if (published[proto] < (proto ? FF_UDP_POOL : FF_TCP_POOL)) {
                out[published[proto]] = scratch;
            }
            published[proto]++;
            if (published[proto] == 1) {
                /* 兼容层：池里第 1 条启用模板，仍按 legacy 单模板键发布。 */
                if (proto) o->udp_template = scratch;
                else o->tcp_template = scratch;
            }
        }
    }
    o->tcp_published = published[0] > FF_TCP_POOL ? FF_TCP_POOL : published[0];
    o->udp_published = published[1] > FF_UDP_POOL ? FF_UDP_POOL : published[1];
    /* 池长度写进内核配置，内核据此定界（不再信 map 里的 count）。 */
    o->kernel.tcp_pool = o->tcp_published;
    o->kernel.udp_pool = o->udp_published;
    o->kernel.mode = o->mode;
    o->kernel.exemptions = o->exemptions_enabled;
    o->kernel.exempt_count = o->exempt_published;

    if (o->kernel.tcp_enabled && !o->tcp_published) {
        snprintf(error, cap, "at least one enabled template is required when TCP is enabled");
        return -1;
    }
    if (o->kernel.udp_enabled && !o->udp_published) {
        snprintf(error, cap, "at least one enabled template is required when UDP is enabled");
        return -1;
    }
    return 0;
}
