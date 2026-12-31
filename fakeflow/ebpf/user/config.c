/* SPDX-License-Identifier: GPL-2.0-only */
/* 直接读取 UCI（/etc/config/fakeflow）并做语义校验（字段与上限见本文件校验逻辑）。 */
#include "fakeflow.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uci.h>

#define FF_UCI_PKG "fakeflow"

static int fail(char *error, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(error, cap, fmt, ap);
    va_end(ap);
    return -1;
}

static int env_payload_dir(char *out, size_t cap) {
    const char *dir = getenv("FAKEFLOW_PAYLOAD_DIR");
    if (!dir || !*dir) return -1;
    if (strlen(dir) >= cap) return -1;
    strcpy(out, dir);
    return 0;
}

static int opt_allowed(const char *const *known, const char *name) {
    for (unsigned i = 0; known[i]; i++)
        if (!strcmp(known[i], name)) return 1;
    return 0;
}

/* 拒绝未知选项 / 拼写错误，避免静默忽略配置错误 */
static int check_known_opts(struct uci_section *s, const char *const *known,
                            char *error, size_t cap) {
    struct uci_element *e;
    uci_foreach_element(&s->options, e) {
        struct uci_option *o = uci_to_option(e);
        if (!opt_allowed(known, o->e.name))
            return fail(error, cap, "%s: unknown option %s", s->type, o->e.name);
    }
    return 0;
}

/* 取字符串选项；同名多个（UCI 重复 option）直接报错 */
static int get_string(struct uci_section *s, const char *name, const char **out,
                      char *error, size_t cap) {
    struct uci_element *e;
    const char *found = NULL;
    int count = 0;
    uci_foreach_element(&s->options, e) {
        struct uci_option *o = uci_to_option(e);
        if (strcmp(o->e.name, name)) continue;
        if (o->type != UCI_TYPE_STRING) {
            fail(error, cap, "%s.%s must not be a list", s->type, name);
            return -1;
        }
        count++;
        found = o->v.string ? o->v.string : "";
    }
    if (count > 1) {
        fail(error, cap, "%s.%s is set more than once", s->type, name);
        return -1;
    }
    *out = count ? found : NULL;
    return 0;
}

static int copy_string(char *dst, size_t size, const char *src, const char *field,
                       char *error, size_t cap) {
    if (strlen(src) >= size) {
        fail(error, cap, "%s is too long (max %zu bytes)", field, size - 1);
        return -1;
    }
    strcpy(dst, src);
    return 0;
}

static int parse_bool(const char *v, unsigned *out) {
    if (!strcmp(v, "1") || !strcmp(v, "true") || !strcmp(v, "yes") || !strcmp(v, "on")) {
        *out = 1;
        return 0;
    }
    if (!strcmp(v, "0") || !strcmp(v, "false") || !strcmp(v, "no") || !strcmp(v, "off")) {
        *out = 0;
        return 0;
    }
    return -1;
}

static int parse_uint(const char *v, unsigned *out, unsigned lo, unsigned hi) {
    char *end = NULL;
    if (!*v) return -1;
    errno = 0;
    unsigned long n = strtoul(v, &end, 10);
    if (errno || end == v || *end || n < lo || n > hi) return -1;
    *out = (unsigned)n;
    return 0;
}

/* 读整数选项：缺失用默认；存在则必须在 [lo,hi] */
static int get_uint(struct uci_section *s, const char *name, unsigned def,
                    unsigned lo, unsigned hi, unsigned *out, char *error, size_t cap) {
    const char *v;
    if (get_string(s, name, &v, error, cap)) return -1;
    if (!v) { *out = def; return 0; }
    if (parse_uint(v, out, lo, hi)) {
        fail(error, cap, "%s.%s out of range %u..%u: %s", s->type, name, lo, hi, v);
        return -1;
    }
    return 0;
}

static int get_bool(struct uci_section *s, const char *name, unsigned def,
                    unsigned *out, char *error, size_t cap) {
    const char *v;
    if (get_string(s, name, &v, error, cap)) return -1;
    if (!v) { *out = def; return 0; }
    if (parse_bool(v, out)) {
        fail(error, cap, "%s.%s must be 0 or 1: %s", s->type, name, v);
        return -1;
    }
    return 0;
}

/* UCI list（或单个字符串）→ 定长数组；超过 max 个值报错 */
static int get_list(struct uci_section *s, const char *name, char *dst,
                    size_t stride, size_t width, unsigned max, unsigned *count,
                    const char *label, char *error, size_t cap) {
    struct uci_element *e;
    unsigned n = 0;
    uci_foreach_element(&s->options, e) {
        struct uci_option *o = uci_to_option(e);
        if (strcmp(o->e.name, name)) continue;
        if (o->type == UCI_TYPE_LIST) {
            struct uci_element *l;
            uci_foreach_element(&o->v.list, l) {
                const char *v = l->name;
                if (n >= max)
                    return fail(error, cap, "%s: at most %u values", label, max);
                if (strlen(v) >= width)
                    return fail(error, cap, "%s value #%u is too long", label, n + 1);
                memcpy(dst + (size_t)n * stride, v, strlen(v) + 1);
                n++;
            }
        } else {
            const char *v = o->v.string ? o->v.string : "";
            if (!*v) continue;
            if (n >= max)
                return fail(error, cap, "%s: at most %u values", label, max);
            if (strlen(v) >= width)
                return fail(error, cap, "%s value #%u is too long", label, n + 1);
            memcpy(dst + (size_t)n * stride, v, strlen(v) + 1);
            n++;
        }
    }
    *count = n;
    return 0;
}

static int parse_directions(const char *v, unsigned *out) {
    if (!strcmp(v, "active")) { *out = 1; return 0; }
    if (!strcmp(v, "passive")) { *out = 2; return 0; }
    if (!strcmp(v, "both")) { *out = 3; return 0; }
    return -1;
}

struct parse_ctx {
    struct ff_options *o;
    char *error;
    size_t cap;
    int seen_service, seen_globals, seen_tcp, seen_udp, seen_injection,
        seen_runtime, seen_exemptions;
};

static int parse_section(struct parse_ctx *c, struct uci_section *s) {
    struct ff_options *o = c->o;
    char *error = c->error;
    size_t cap = c->cap;

    if (!strcmp(s->type, "service")) {
        static const char *const known[] = { "enabled", NULL };
        const char *v;
        if (c->seen_service++) return fail(error, cap, "duplicate service section");
        if (check_known_opts(s, known, error, cap)) return -1;
        if (get_string(s, "enabled", &v, error, cap)) return -1;
        if (v) {
            if (parse_bool(v, &o->service_enabled))
                return fail(error, cap, "service.enabled must be 0 or 1: %s", v);
        } else {
            o->service_enabled = 0;   /* 兼容旧行为：有 service 段但缺 enabled 视为关 */
        }
        return 0;
    }
    if (!strcmp(s->type, "globals")) {
        static const char *const known[] = { "mode", NULL };
        const char *v;
        if (c->seen_globals++) return fail(error, cap, "duplicate globals section");
        if (check_known_opts(s, known, error, cap)) return -1;
        if (get_string(s, "mode", &v, error, cap)) return -1;
        if (v) {
            if (!(o->mode = (unsigned)ff_run_mode_parse(v)))
                return fail(error, cap, "invalid mode (ipv4 | ipv6 | both): %s", v);
        }
        return 0;
    }
    if (!strcmp(s->type, "interface")) {
        static const char *const known[] = { "name", "mode", "note", "enabled", NULL };
        const char *v;
        struct ff_device *d;
        if (check_known_opts(s, known, error, cap)) return -1;
        if (o->device_count == FF_INTERFACES)
            return fail(error, cap, "too many interfaces (max %d)", FF_INTERFACES);
        d = &o->devices[o->device_count++];
        memset(d, 0, sizeof(*d));
        d->mode = FF_ETHERNET;
        d->enabled = 1;
        if (get_string(s, "name", &v, error, cap)) return -1;
        if (v && copy_string(d->name, sizeof(d->name), v, "interface.name", error, cap)) return -1;
        if (get_string(s, "mode", &v, error, cap)) return -1;
        if (v) {
            if (!strcmp(v, "ethernet")) d->mode = FF_ETHERNET;
            else if (!strcmp(v, "pppoe")) d->mode = FF_PPPOE;
            else if (!strcmp(v, "l3")) d->mode = FF_L3;
            else return fail(error, cap, "invalid interface mode (ethernet | pppoe | l3): %s", v);
        }
        if (get_string(s, "note", &v, error, cap)) return -1;
        if (v && copy_string(d->note, sizeof(d->note), v, "interface.note", error, cap)) return -1;
        if (get_bool(s, "enabled", 1, &d->enabled, error, cap)) return -1;
        return 0;
    }
    if (!strcmp(s->type, "tcp")) {
        static const char *const known[] = { "enabled", "directions", "tfo", "max_batches", NULL };
        const char *v;
        if (c->seen_tcp++) return fail(error, cap, "duplicate tcp section");
        if (check_known_opts(s, known, error, cap)) return -1;
        if (get_bool(s, "enabled", 1, &o->kernel.tcp_enabled, error, cap)) return -1;
        if (get_string(s, "directions", &v, error, cap)) return -1;
        if (v && parse_directions(v, &o->kernel.directions))
            return fail(error, cap, "invalid directions (active | passive | both): %s", v);
        if (get_string(s, "tfo", &v, error, cap)) return -1;
        if (v) {
            if (!strcmp(v, "strip-syn")) o->kernel.strip_tfo = 1;
            else if (!strcmp(v, "keep")) o->kernel.strip_tfo = 0;
            else return fail(error, cap, "invalid tfo (strip-syn | keep): %s", v);
        }
        return get_uint(s, "max_batches", 3, 1, 32, &o->kernel.tcp_batches, error, cap);
    }
    if (!strcmp(s->type, "udp")) {
        static const char *const known[] = { "enabled", "trigger", "initial_packets", "idle_timeout", NULL };
        const char *v;
        if (c->seen_udp++) return fail(error, cap, "duplicate udp section");
        if (check_known_opts(s, known, error, cap)) return -1;
        if (get_bool(s, "enabled", 1, &o->kernel.udp_enabled, error, cap)) return -1;
        if (get_string(s, "trigger", &v, error, cap)) return -1;
        if (v) {
            if (!strcmp(v, "egress")) o->kernel.udp_both = 0;
            else if (!strcmp(v, "both")) o->kernel.udp_both = 1;
            else return fail(error, cap, "invalid UDP trigger (egress | both): %s", v);
        }
        if (get_uint(s, "initial_packets", 5, 1, 32, &o->kernel.udp_packets, error, cap)) return -1;
        return get_uint(s, "idle_timeout", 30, 1, 3600, &o->kernel.udp_idle, error, cap);
    }
    if (!strcmp(s->type, "tcp_payload") || !strcmp(s->type, "udp_payload")) {
        static const char *const known[] = { "enabled", "type", "value", "file", "note", NULL };
        int tcp = !strcmp(s->type, "tcp_payload");
        struct ff_payload *pl;
        const char *v, *type = NULL, *value = NULL, *file = NULL;
        if (check_known_opts(s, known, error, cap)) return -1;
        if (tcp) {
            if (o->tcp_count == FF_MAX_PAYLOADS)
                return fail(error, cap, "too many TCP templates (max %u)", FF_MAX_PAYLOADS);
            pl = &o->tcp_pool[o->tcp_count++];
        } else {
            if (o->udp_count == FF_MAX_PAYLOADS)
                return fail(error, cap, "too many UDP templates (max %u)", FF_MAX_PAYLOADS);
            pl = &o->udp_pool[o->udp_count++];
        }
        memset(pl, 0, sizeof(*pl));
        pl->enabled = 1;
        if (get_bool(s, "enabled", 1, &pl->enabled, error, cap)) return -1;
        if (get_string(s, "type", &type, error, cap)) return -1;
        if (type) {
            if (!(pl->type = (unsigned)ff_pool_type(type)))
                return fail(error, cap, "invalid template type: %s", type);
            if (!ff_pool_type_allowed(tcp, pl->type))
                return fail(error, cap, "template type not allowed for this protocol: %s", type);
        }
        if (get_string(s, "value", &value, error, cap)) return -1;
        if (get_string(s, "file", &file, error, cap)) return -1;
        if (get_string(s, "note", &v, error, cap)) return -1;
        if (pl->type == FF_PT_CUSTOM && file)
            value = file;
        if (value && copy_string(pl->value, sizeof(pl->value), value, "payload.value", error, cap)) return -1;
        if (v && copy_string(pl->note, sizeof(pl->note), v, "payload.note", error, cap)) return -1;
        return 0;
    }
    if (!strcmp(s->type, "injection")) {
        static const char *const known[] = { "ttl", "repeat", "estimate_hops", "percent",
                                             "rate", "burst", "allow_private", "allow_management", NULL };
        if (c->seen_injection++) return fail(error, cap, "duplicate injection section");
        if (check_known_opts(s, known, error, cap)) return -1;
        if (get_uint(s, "ttl", 3, 1, 255, &o->kernel.ttl, error, cap)) return -1;
        if (get_uint(s, "repeat", 2, 1, 8, &o->kernel.repeat, error, cap)) return -1;
        if (get_bool(s, "estimate_hops", 1, &o->kernel.estimate_hops, error, cap)) return -1;
        if (get_uint(s, "percent", 0, 0, 99, &o->kernel.percent, error, cap)) return -1;
        if (get_uint(s, "rate", 1000, 1, 1000000, &o->kernel.rate, error, cap)) return -1;
        if (get_uint(s, "burst", 2000, 1, 1000000, &o->kernel.burst, error, cap)) return -1;
        if (get_bool(s, "allow_private", 0, &o->kernel.allow_private, error, cap)) return -1;
        return get_bool(s, "allow_management", 0, &o->allow_management, error, cap);
    }
    if (!strcmp(s->type, "runtime")) {
        static const char *const known[] = { "tcp_entries", "udp_entries", "lease", NULL };
        if (c->seen_runtime++) return fail(error, cap, "duplicate runtime section");
        if (check_known_opts(s, known, error, cap)) return -1;
        if (get_uint(s, "tcp_entries", 8192, 64, 1048576, &o->tcp_entries, error, cap)) return -1;
        if (get_uint(s, "udp_entries", 8192, 64, 1048576, &o->udp_entries, error, cap)) return -1;
        return get_uint(s, "lease", 10, 4, 60, &o->lease, error, cap);
    }
    if (!strcmp(s->type, "exemptions")) {
        static const char *const known[] = { "enabled", NULL };
        if (c->seen_exemptions++) return fail(error, cap, "duplicate exemptions section");
        if (check_known_opts(s, known, error, cap)) return -1;
        return get_bool(s, "enabled", 1, &o->exemptions_enabled, error, cap);
    }
    if (!strcmp(s->type, "exempt")) {
        static const char *const known[] = { "enabled", "l4", "family", "dir", "src", "dst",
                                             "sport", "dport", "note", NULL };
        struct ff_exempt *r;
        const char *v;
        if (check_known_opts(s, known, error, cap)) return -1;
        if (o->exempt_count == FF_MAX_EXEMPT)
            return fail(error, cap, "too many exemption rules (max %u)", FF_MAX_EXEMPT);
        r = &o->exempt[o->exempt_count++];
        memset(r, 0, sizeof(*r));
        r->enabled = 1;
        r->l4 = FF_L4_ANY;
        r->family = FF_FAM_ANY;
        r->dir = FF_DIR_EGRESS;
        if (get_bool(s, "enabled", 1, &r->enabled, error, cap)) return -1;
        if (get_string(s, "l4", &v, error, cap)) return -1;
        if (v && !(r->l4 = (unsigned)ff_l4_parse(v)))
            return fail(error, cap, "invalid l4 (tcp | udp | any): %s", v);
        if (get_string(s, "family", &v, error, cap)) return -1;
        if (v && !(r->family = (unsigned)ff_family_parse(v)))
            return fail(error, cap, "invalid family (ipv4 | ipv6 | any): %s", v);
        if (get_string(s, "dir", &v, error, cap)) return -1;
        if (v && !(r->dir = (unsigned)ff_dir_parse(v)))
            return fail(error, cap, "invalid dir (ingress | egress | both): %s", v);
        if (get_list(s, "src", &r->src.v[0][0], sizeof(r->src.v[0]), sizeof(r->src.v[0]),
                     FF_EXEMPT_VALUES, &r->src.count, "each address field", error, cap)) return -1;
        if (get_list(s, "dst", &r->dst.v[0][0], sizeof(r->dst.v[0]), sizeof(r->dst.v[0]),
                     FF_EXEMPT_VALUES, &r->dst.count, "each address field", error, cap)) return -1;
        if (get_list(s, "sport", &r->sport.v[0][0], sizeof(r->sport.v[0]), sizeof(r->sport.v[0]),
                     FF_EXEMPT_VALUES, &r->sport.count, "each port field", error, cap)) return -1;
        if (get_list(s, "dport", &r->dport.v[0][0], sizeof(r->dport.v[0]), sizeof(r->dport.v[0]),
                     FF_EXEMPT_VALUES, &r->dport.count, "each port field", error, cap)) return -1;
        if (get_string(s, "note", &v, error, cap)) return -1;
        if (v && copy_string(r->note, sizeof(r->note), v, "exempt.note", error, cap)) return -1;
        return 0;
    }
    return fail(error, cap, "unknown section type: %s", s->type);
}

int ff_config_read(const char *path, struct ff_options *o, char *error, size_t cap) {
    struct uci_context *ctx = NULL;
    struct uci_package *pkg = NULL;
    struct uci_element *e;
    struct parse_ctx c = { .o = o, .error = error, .cap = cap };
    int rc = -1;

    memset(o, 0, sizeof(*o));
    o->kernel = (struct ff_config){ .tcp_enabled = 1, .udp_enabled = 1, .directions = 3,
        .strip_tfo = 1, .tcp_batches = 3, .udp_packets = 5, .udp_idle = 30,
        .ttl = 3, .repeat = 2, .estimate_hops = 1, .rate = 1000, .burst = 2000 };
    o->mode = FF_RUN_BOTH;
    o->service_enabled = 0;
    o->exemptions_enabled = 1;
    o->tcp_entries = 8192;
    o->udp_entries = 8192;
    o->lease = 10;
    if (env_payload_dir(o->payload_dir, sizeof(o->payload_dir)))
        snprintf(o->payload_dir, sizeof(o->payload_dir), "%s", FF_PAYLOAD_DIR);

    if (path && !strcmp(path, "")) path = "@uci";
    if (path && strcmp(path, "@uci"))
        return fail(error, cap, "only UCI config (@uci) is supported; TOML files are no longer parsed: %s", path);

    ctx = uci_alloc_context();
    if (!ctx) return fail(error, cap, "failed to allocate UCI context");
    {
        const char *dir = getenv("UCI_CONFIG_DIR");
        if (dir && *dir) uci_set_confdir(ctx, dir);
    }
    if (uci_load(ctx, FF_UCI_PKG, &pkg) != UCI_OK) {
        fail(error, cap, "failed to read /etc/config/%s", FF_UCI_PKG);
        goto out;
    }
    uci_foreach_element(&pkg->sections, e) {
        if (parse_section(&c, uci_to_section(e))) goto out;
    }

    /* 监听接口 enabled=0：从 devices[] 里剔除，后续校验/挂载/比对都只看到启用的 */
    {
        unsigned n = 0;
        for (unsigned i = 0; i < o->device_count; i++)
            if (o->devices[i].enabled)
                o->devices[n++] = o->devices[i];
        o->device_count = n;
    }

    rc = ff_config_validate(o, error, cap);
out:
    if (ctx) uci_free_context(ctx);
    return rc;
}

int ff_config_validate(const struct ff_options *o, char *error, size_t cap) {
    char tmp[200];
    unsigned l3 = 0, pppoe = 0;

    if (o->mode != FF_RUN_IPV4 && o->mode != FF_RUN_IPV6 && o->mode != FF_RUN_BOTH)
        return fail(error, cap, "invalid run mode");
    if (o->service_enabled && !o->device_count)
        return fail(error, cap, "at least one enabled listening interface is required when the service is enabled");

    for (unsigned i = 0; i < o->device_count; i++) {
        const struct ff_device *d = &o->devices[i];
        if (!*d->name)
            return fail(error, cap, "interface #%u is missing name", i + 1);
        if (strspn(d->name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-:") != strlen(d->name))
            return fail(error, cap, "invalid interface name: %s", d->name);
        for (unsigned j = 0; j < i; j++)
            if (!strcmp(d->name, o->devices[j].name))
                return fail(error, cap, "duplicate interface: %s", d->name);
        if (d->mode == FF_PPPOE) pppoe++;
        else if (d->mode == FF_L3) l3++;
        else if (d->mode != FF_ETHERNET)
            return fail(error, cap, "invalid interface mode: %s", d->name);
    }
    if (l3 && pppoe)
        return fail(error, cap, "physical PPPoE and L3 interfaces cannot be mixed in one instance");
    if (o->kernel.burst < o->kernel.repeat)
        return fail(error, cap, "burst allowance must not be less than copies per batch");

    for (int proto = 0; proto < 2; proto++) {
        const struct ff_payload *pool = proto ? o->udp_pool : o->tcp_pool;
        const char *name = proto ? "UDP" : "TCP";
        unsigned count = proto ? o->udp_count : o->tcp_count;
        for (unsigned i = 0; i < count; i++) {
            const struct ff_payload *p = &pool[i];
            if (!p->enabled) continue;   /* 停用模板不参与编译，校验同样跳过 */
            if (!p->type)
                return fail(error, cap, "%s template #%u is missing type", name, i + 1);
            if (!ff_pool_type_allowed(!proto, p->type))
                return fail(error, cap, "%s template #%u has a type not allowed for this protocol: %s", name, i + 1,
                            ff_pool_type_name(p->type));
            if (!*p->value)
                return fail(error, cap, "%s template #%u is missing value", name, i + 1);
            if (p->type == FF_PT_CUSTOM) {
                if (strchr(p->value, '/') || strstr(p->value, "..") || !strcmp(p->value, "."))
                    return fail(error, cap, "%s template #%u custom payload must be a filename in the payloads directory: %s",
                                name, i + 1, p->value);
            } else if (!ff_text_ok(p->value)) {
                return fail(error, cap, "%s template #%u has invalid content (printable ASCII without spaces)", name, i + 1);
            }
        }
    }

    for (unsigned i = 0; i < o->exempt_count; i++) {
        const struct ff_exempt *r = &o->exempt[i];
        if (!r->enabled) continue;   /* 停用规则不编译，校验同样跳过 */
        if (!r->l4 || !r->family || !r->dir)
            return fail(error, cap, "exemption rule #%u is missing l4 / family / dir", i + 1);
        if (r->family == FF_FAM_ANY && (r->src.count || r->dst.count))
            return fail(error, cap, "exemption rule #%u: source/destination addresses must be empty when family = any", i + 1);
        if (ff_addr_list_valid(&r->src, r->family, tmp, sizeof(tmp)))
            return fail(error, cap, "exemption rule #%u source IP: %s", i + 1, tmp);
        if (ff_addr_list_valid(&r->dst, r->family, tmp, sizeof(tmp)))
            return fail(error, cap, "exemption rule #%u destination IP: %s", i + 1, tmp);
        if (ff_port_list_valid(&r->sport, tmp, sizeof(tmp)))
            return fail(error, cap, "exemption rule #%u source port: %s", i + 1, tmp);
        if (ff_port_list_valid(&r->dport, tmp, sizeof(tmp)))
            return fail(error, cap, "exemption rule #%u destination port: %s", i + 1, tmp);
    }

    /* 先编译豁免（内核四元组结构），再构造模板整池；任一失败整份配置失败。 */
    if (ff_exempt_compile((struct ff_options *)o, error, cap)) return -1;
    return ff_templates((struct ff_options *)o, error, cap);
}
