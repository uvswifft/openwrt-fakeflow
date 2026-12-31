/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FAKEFLOW_USER_H
#define FAKEFLOW_USER_H
#include "../include/abi.h"
#include <net/if.h>
#include <stddef.h>
#include <stdio.h>

/* 配置层上限：模板池每协议 ≤8、豁免 ≤32（8/8/32）。
 * 数值全部来自 abi.h 的编译期固量，内核 map 容量与用户态数组不会各写一份。 */
#define FF_MAX_PAYLOADS FF_TCP_POOL
#define FF_MAX_EXEMPT FF_EXEMPT
/* FF_EXEMPT_VALUES 由 abi.h 定义（内核结构也用它），这里不再重复。 */
#define FF_CIDR_LEN 44       /* IPv6 CIDR 最长 43 字符 + NUL */
#define FF_PORT_LEN 16       /* "1000-2000" + NUL */
#define FF_NOTE_LEN 96       /* 备注：建议 <= 64 字符，这里放宽到 96 */
#define FF_VALUE_LEN 254
#define FF_TYPE_LEN 16
#define FF_DIR_LEN 128

#ifndef FF_PAYLOAD_DIR
#define FF_PAYLOAD_DIR "/etc/fakeflow/payloads"
#endif

/* 枚举值直接绑定 abi.h 的宏：用户态写入的 l4/family/dir/mode 与内核判定的数值同源。 */
enum ff_family { FF_FAM_IPV4 = FF_EX_FAM_IPV4, FF_FAM_IPV6 = FF_EX_FAM_IPV6, FF_FAM_ANY = FF_EX_FAM_ANY };
enum ff_l4 { FF_L4_TCP = FF_EX_L4_TCP, FF_L4_UDP = FF_EX_L4_UDP, FF_L4_ANY = FF_EX_L4_ANY };
enum ff_direction { FF_DIR_INGRESS = FF_EX_DIR_INGRESS, FF_DIR_EGRESS = FF_EX_DIR_EGRESS, FF_DIR_BOTH = FF_EX_DIR_BOTH };
enum ff_run_mode { FF_RUN_IPV4 = FF_MODE_IPV4, FF_RUN_IPV6 = FF_MODE_IPV6, FF_RUN_BOTH = FF_MODE_BOTH };
enum ff_payload_type { FF_PT_HTTP = 1, FF_PT_TLS = 2, FF_PT_SIP = 3, FF_PT_CUSTOM = 4 };

struct ff_device {
    char name[IF_NAMESIZE];
    char note[FF_NOTE_LEN + 1];
    unsigned mode;               /* enum ff_mode（abi.h） */
    unsigned enabled;            /* 0 时解析后从 devices[] 里剔除（不挂 hook） */
};

struct ff_payload {
    unsigned enabled;
    unsigned type;               /* enum ff_payload_type，0 = 未设置 */
    char value[FF_VALUE_LEN + 1];
    char note[FF_NOTE_LEN + 1];
};

struct ff_addr_list {
    unsigned count;
    char v[FF_EXEMPT_VALUES][FF_CIDR_LEN];
};

struct ff_port_list {
    unsigned count;
    char v[FF_EXEMPT_VALUES][FF_PORT_LEN];
};

struct ff_exempt {
    unsigned enabled, l4, family, dir;
    struct ff_addr_list src, dst;
    struct ff_port_list sport, dport;
    char note[FF_NOTE_LEN + 1];
};

struct ff_options {
    struct ff_config kernel;     /* 内核 ABI；mode / 模板轮换 / 豁免由 P5 扩展到 map */
    struct ff_device devices[FF_INTERFACES];
    unsigned device_count;
    unsigned mode;               /* enum ff_run_mode */
    unsigned service_enabled;
    unsigned exemptions_enabled;
    unsigned allow_management;
    unsigned tcp_entries, udp_entries, lease;
    struct ff_payload tcp_pool[FF_MAX_PAYLOADS], udp_pool[FF_MAX_PAYLOADS];
    unsigned tcp_count, udp_count;
    struct ff_exempt exempt[FF_MAX_EXEMPT];
    unsigned exempt_count;
    /* 兼容层：整池里的第 1 条启用模板（legacy 单模板键仍按它发布）。 */
    struct ff_template tcp_template, udp_template;
    /* P5：整池按 UCI 顺序、只含启用条目；*_published 是实际条数（0..8）。 */
    struct ff_template tcp_templates[FF_TCP_POOL], udp_templates[FF_UDP_POOL];
    unsigned tcp_published, udp_published;
    /* P5：编译成内核结构的豁免规则（总开关关闭时 exempt_published = 0）。 */
    struct ff_exempt_rule exempt_kernel[FF_MAX_EXEMPT];
    unsigned exempt_published;
    char payload_dir[FF_DIR_LEN];
};

/* config.c：解析 + 语义校验 */
int ff_config_read(const char *path, struct ff_options *out, char *error, size_t cap);
int ff_config_validate(const struct ff_options *o, char *error, size_t cap);

/* pools.c：模板类型与文本约束 */
int ff_pool_type(const char *name);
const char *ff_pool_type_name(unsigned type);
int ff_pool_type_allowed(int tcp, unsigned type);
int ff_text_ok(const char *s);

/* exempt.c：枚举与地址/端口约束 */
int ff_l4_parse(const char *s);
const char *ff_l4_name(unsigned v);
int ff_family_parse(const char *s);
const char *ff_family_name(unsigned v);
int ff_dir_parse(const char *s);
const char *ff_dir_name(unsigned v);
int ff_run_mode_parse(const char *s);
const char *ff_run_mode_name(unsigned v);
int ff_addr_list_valid(const struct ff_addr_list *l, unsigned family, char *error, size_t cap);
int ff_port_list_valid(const struct ff_port_list *l, char *error, size_t cap);

/* templates.c：把启用的池条目构造成二进制模板 */
int ff_templates(struct ff_options *o, char *error, size_t cap);

/* exempt.c：把启用的自定义豁免规则编译成内核结构（P5） */
int ff_exempt_compile(struct ff_options *o, char *error, size_t cap);

/* builtin.c：内置豁免清单（JSON） */
int ff_dump_builtin(FILE *out);

/* attach.c：只读探测（接口存在性、TC 占用）；verbose=0 只把错误写到 stderr；
   check_tc=0 时跳过 TC 优先级占用检查（服务运行中自身占用，不能算配置错误） */
int ff_check_ex(const struct ff_options *o, int verbose, int check_tc);
int ff_check(const struct ff_options *o);

int ff_run(const char *path, const char *object, const char *runtime);
int ff_client(const char *runtime, const char *command);
int ff_panic(const char *runtime);
extern const char *ff_stat_names[FF_STATS_MAX];
#endif
