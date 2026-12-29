/* SPDX-License-Identifier: GPL-2.0-only */
#include "fakeflow.h"
#include <string.h>

struct ff_type_name {
    const char *name;
    unsigned value;
    int tcp;   /* 允许用于 TCP 池 */
    int udp;   /* 允许用于 UDP 池 */
};

static const struct ff_type_name ff_types[] = {
    { "http",   FF_PT_HTTP,   1, 0 },
    { "tls",    FF_PT_TLS,    1, 0 },
    { "sip",    FF_PT_SIP,    0, 1 },
    { "custom", FF_PT_CUSTOM, 1, 1 },
};

int ff_pool_type(const char *name) {
    for (unsigned i = 0; i < sizeof(ff_types) / sizeof(ff_types[0]); i++)
        if (!strcmp(name, ff_types[i].name)) return (int)ff_types[i].value;
    return 0;
}

const char *ff_pool_type_name(unsigned type) {
    for (unsigned i = 0; i < sizeof(ff_types) / sizeof(ff_types[0]); i++)
        if (type == ff_types[i].value) return ff_types[i].name;
    return "unknown";
}

int ff_pool_type_allowed(int tcp, unsigned type) {
    for (unsigned i = 0; i < sizeof(ff_types) / sizeof(ff_types[0]); i++)
        if (type == ff_types[i].value) return tcp ? ff_types[i].tcp : ff_types[i].udp;
    return 0;
}

/* 可打印 ASCII 且不含空格：用于伪装域名 / SIP URI 这类会直接进载荷的文本。 */
int ff_text_ok(const char *s) {
    if (!*s) return 0;
    for (; *s; s++)
        if ((unsigned char)*s <= 32 || (unsigned char)*s >= 127) return 0;
    return 1;
}
