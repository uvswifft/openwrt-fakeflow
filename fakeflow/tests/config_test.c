/* SPDX-License-Identifier: GPL-2.0-only */
/* config.c 单测：UCI 直接解析（不再有内存 TOML 中间层）
 * 运行：编译 config.c/pools.c/exempt.c/templates.c/builtin.c/stats_names.c + 本文件
 *      需链接 libuci/libubox（交叉编译后在测试机/用 musl loader 运行）。
 */
#define _GNU_SOURCE
#include "fakeflow.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_ucidir[256];

/* 把 UCI 文本写到临时目录的 fakeflow 文件，设置 UCI_CONFIG_DIR，再调用 ff_config_read("@uci") */
static int parse_uci(const char *text, struct ff_options *o, char *error, size_t cap) {
    char dir[] = "/tmp/fakeflow-uci-XXXXXX";
    char path[256];
    FILE *f;
    int rc;

    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/fakeflow", dir);
    f = fopen(path, "w");
    assert(f);
    assert(fputs(text, f) >= 0);
    assert(fclose(f) == 0);
    assert(setenv("UCI_CONFIG_DIR", dir, 1) == 0);
    snprintf(g_ucidir, sizeof(g_ucidir), "%s", path);
    rc = ff_config_read("@uci", o, error, cap);
    unlink(path);
    rmdir(dir);
    return rc;
}

static void write_file(const char *path, const void *data, size_t len) {
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    assert(fd >= 0);
    if (len) assert(write(fd, data, len) == (ssize_t)len);
    close(fd);
}

int main(void) {
    struct ff_options o;
    char error[512];

    /* ---- 1. 最小可用配置：默认值 ---- */
    {
        const char *cfg =
            "config service 'main'\n"
            "\toption enabled '1'\n"
            "config globals 'globals'\n"
            "\toption mode 'both'\n"
            "config interface\n"
            "\toption name 'eth0'\n"
            "\toption mode 'ethernet'\n"
            "\toption note 'WAN'\n"
            "config tcp 'tcp'\n"
            "\toption enabled '0'\n"
            "config udp 'udp'\n"
            "\toption enabled '0'\n";
        assert(!parse_uci(cfg, &o, error, sizeof(error)));
        assert(o.service_enabled == 1);
        assert(o.mode == FF_RUN_BOTH);
        assert(o.device_count == 1 && !strcmp(o.devices[0].name, "eth0"));
        assert(o.devices[0].mode == FF_ETHERNET && !strcmp(o.devices[0].note, "WAN"));
        assert(o.kernel.tcp_enabled == 0 && o.kernel.udp_enabled == 0);
        assert(o.kernel.directions == 3 && o.kernel.strip_tfo == 1 && o.kernel.tcp_batches == 3);
        assert(o.kernel.udp_both == 0 && o.kernel.udp_packets == 5 && o.kernel.udp_idle == 30);
        assert(o.kernel.ttl == 3 && o.kernel.repeat == 2 && o.kernel.estimate_hops == 1);
        assert(o.kernel.percent == 0 && o.kernel.rate == 1000 && o.kernel.burst == 2000);
        assert(o.kernel.allow_private == 0);
        assert(o.tcp_entries == 8192 && o.udp_entries == 8192 && o.lease == 10);
        assert(o.exemptions_enabled == 1 && o.exempt_count == 0);
    }

    /* ---- 2. 接口 enabled=0 被剔除；缺省 enabled=1 ---- */
    {
        const char *cfg =
            "config service 'main'\n\toption enabled '1'\n"
            "config interface\n\toption name 'eth0'\n\toption enabled '0'\n"
            "config interface\n\toption name 'eth1'\n"
            "config tcp 'tcp'\n\toption enabled '0'\n"
            "config udp 'udp'\n\toption enabled '0'\n";
        assert(!parse_uci(cfg, &o, error, sizeof(error)));
        assert(o.device_count == 1 && !strcmp(o.devices[0].name, "eth1"));
    }

    /* ---- 3. 全字段 UCI（tcp/udp 模板、自定义载荷、注入、运行、豁免） ---- */
    {
        char dir[] = "/tmp/fakeflow-payloads-XXXXXX";
        char d_tcp[160], d_udp[160], f_tcp[200], f_udp[200];
        unsigned char data[1201];
        char cfg[4096];
        int n;

        assert(mkdtemp(dir));
        assert(setenv("FAKEFLOW_PAYLOAD_DIR", dir, 1) == 0);
        snprintf(d_tcp, sizeof(d_tcp), "%s/tcp", dir);
        snprintf(d_udp, sizeof(d_udp), "%s/udp", dir);
        assert(mkdir(d_tcp, 0700) == 0 && mkdir(d_udp, 0700) == 0);
        snprintf(f_tcp, sizeof(f_tcp), "%s/pl.bin", d_tcp);
        snprintf(f_udp, sizeof(f_udp), "%s/pl.bin", d_udp);
        for (unsigned i = 0; i < sizeof(data); i++) data[i] = (unsigned char)i;
        write_file(f_tcp, data, 1200);
        write_file(f_udp, data, 1200);

        n = snprintf(cfg, sizeof(cfg),
            "config service 'main'\n\toption enabled '1'\n"
            "config globals 'globals'\n\toption mode 'ipv6'\n"
            "config interface\n\toption name 'eth0'\n\toption mode 'pppoe'\n\toption note 'wan'\n\toption enabled '1'\n"
            "config tcp 'tcp'\n\toption enabled '1'\n\toption directions 'active'\n\toption tfo 'keep'\n\toption max_batches '7'\n"
            "config udp 'udp'\n\toption enabled '1'\n\toption trigger 'both'\n\toption initial_packets '9'\n\toption idle_timeout '45'\n"
            "config tcp_payload 'p1'\n\toption enabled '1'\n\toption type 'http'\n\toption value 'a.example.com'\n\toption note 'h'\n"
            "config tcp_payload 'p2'\n\toption type 'custom'\n\toption file 'pl.bin'\n"
            "config udp_payload 'u1'\n\toption type 'sip'\n\toption value 'sip:a@b.com'\n"
            "config udp_payload 'u2'\n\toption type 'custom'\n\toption file 'pl.bin'\n"
            "config injection 'injection'\n\toption ttl '5'\n\toption repeat '4'\n\toption estimate_hops '0'\n"
            "\toption percent '20'\n\toption rate '5000'\n\toption burst '9000'\n\toption allow_private '1'\n"
            "config runtime 'runtime'\n\toption tcp_entries '1000'\n\toption udp_entries '2000'\n\toption lease '20'\n"
            "config exemptions 'exemptions'\n\toption enabled '1'\n"
            "config exempt 'r1'\n\toption enabled '1'\n\toption l4 'udp'\n\toption family 'ipv4'\n\toption dir 'both'\n"
            "\tlist src '10.0.0.0/8'\n\tlist src '192.168.0.0/16'\n\tlist dst '1.1.1.1'\n"
            "\tlist sport '53'\n\tlist sport '1000-2000'\n\tlist dport '53'\n\toption note 'dns'\n");
        assert(n > 0 && n < (int)sizeof(cfg));
        assert(!parse_uci(cfg, &o, error, sizeof(error)));

        assert(o.service_enabled == 1 && o.mode == FF_RUN_IPV6);
        assert(o.device_count == 1 && o.devices[0].mode == FF_PPPOE);
        assert(o.kernel.tcp_enabled == 1 && o.kernel.directions == 1);
        assert(o.kernel.strip_tfo == 0 && o.kernel.tcp_batches == 7);
        assert(o.kernel.udp_enabled == 1 && o.kernel.udp_both == 1);
        assert(o.kernel.udp_packets == 9 && o.kernel.udp_idle == 45);
        assert(o.kernel.ttl == 5 && o.kernel.repeat == 4 && o.kernel.estimate_hops == 0);
        assert(o.kernel.percent == 20 && o.kernel.rate == 5000 && o.kernel.burst == 9000);
        assert(o.kernel.allow_private == 1);
        assert(o.tcp_entries == 1000 && o.udp_entries == 2000 && o.lease == 20);
        assert(o.tcp_count == 2 && o.udp_count == 2);
        assert(o.tcp_pool[0].type == FF_PT_HTTP && !strcmp(o.tcp_pool[0].value, "a.example.com"));
        assert(o.tcp_pool[1].type == FF_PT_CUSTOM && !strcmp(o.tcp_pool[1].value, "pl.bin"));
        assert(o.tcp_published == 2 && o.udp_published == 2);
        assert(o.tcp_templates[0].len > 0);
        assert(o.tcp_templates[1].len == 1200 && !memcmp(o.tcp_templates[1].data, data, 1200));
        assert(o.udp_templates[1].len == 1200 && !memcmp(o.udp_templates[1].data, data, 1200));
        assert(o.exemptions_enabled == 1 && o.exempt_count == 1 && o.exempt_published == 1);
        assert(o.exempt[0].l4 == FF_L4_UDP && o.exempt[0].family == FF_FAM_IPV4 && o.exempt[0].dir == FF_DIR_BOTH);
        assert(o.exempt[0].src.count == 2 && !strcmp(o.exempt[0].src.v[1], "192.168.0.0/16"));
        assert(o.exempt[0].sport.count == 2 && !strcmp(o.exempt[0].sport.v[1], "1000-2000"));
        assert(!strcmp(o.exempt[0].note, "dns"));

        /* 总开关关闭：自定义规则不计入发布 */
        {
            struct ff_options o2;
            char cfg2[4096];
            char *p;
            snprintf(cfg2, sizeof(cfg2), "%s", cfg);
            p = strstr(cfg2, "config exemptions");
            assert(p);
            p = strstr(p, "enabled '1'");
            assert(p);
            p[9] = '0';
            assert(!parse_uci(cfg2, &o2, error, sizeof(error)));
            assert(o2.exemptions_enabled == 0 && o2.exempt_published == 0);
        }

        /* 自定义载荷大小边界 */
        write_file(f_tcp, data, 1201);
        assert(parse_uci(cfg, &o, error, sizeof(error)));   /* 1201 字节被拒 */
        write_file(f_tcp, data, 0);
        assert(parse_uci(cfg, &o, error, sizeof(error)));   /* 空文件被拒 */
        unlink(f_tcp);
        assert(parse_uci(cfg, &o, error, sizeof(error)));   /* 缺失文件被拒 */
        write_file(f_tcp, data, 1200);

        /* custom value 带路径分隔符：解析阶段拒 */
        {
            struct ff_options o3;
            const char *bad =
                "config service 'main'\n\toption enabled '1'\n"
                "config interface\n\toption name 'eth0'\n"
                "config tcp 'tcp'\n"
                "config tcp_payload 'p'\n\toption type 'custom'\n\toption value '../etc/passwd'\n"
                "config udp 'udp'\n\toption enabled '0'\n";
            assert(parse_uci(bad, &o3, error, sizeof(error)));
        }

        unsetenv("FAKEFLOW_PAYLOAD_DIR");
        unlink(f_udp);
        rmdir(d_tcp); rmdir(d_udp); rmdir(dir);
    }

    /* ---- 4. 内置豁免 JSON 输出 ---- */
    {
        char *buf = NULL;
        size_t len = 0;
        FILE *fp = open_memstream(&buf, &len);
        assert(fp);
        assert(!ff_dump_builtin(fp));
        fclose(fp);
        assert(len > 0 && strstr(buf, "\"layer\":\"Protocol\""));
        free(buf);
    }

    /* ---- 5. 非法配置清单 ---- */
    {
        const char *invalid[] = {
            /* 未知 section / 未知选项 / 重复节 */
            "config foo 'x'\n\toption a '1'\nconfig service 'main'\n\toption enabled '1'\n",
            "config service 'main'\n\toption enabled '1'\n\toption nope '1'\n",
            "config service 'main'\n\toption enabled '1'\nconfig service 's2'\n\toption enabled '0'\n",
            /* 服务启用但无监听接口 */
            "config service 'main'\n\toption enabled '1'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            /* 接口：空 name / 非法字符 / 重复 / 模式非法 / 未知选项 */
            "config service 'main'\n\toption enabled '1'\nconfig interface\n\toption mode 'ethernet'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            "config service 'main'\n\toption enabled '1'\nconfig interface\n\toption name 'eth 0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            "config service 'main'\n\toption enabled '1'\nconfig interface\n\toption name 'eth0'\nconfig interface\n\toption name 'eth0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            "config service 'main'\n\toption enabled '1'\nconfig interface\n\toption name 'eth0'\n\toption mode 'wifi'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            "config service 'main'\n\toption enabled '1'\nconfig interface\n\toption name 'eth0'\n\toption enabled 'maybe'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            /* 混用 pppoe + l3 */
            "config service 'main'\n\toption enabled '1'\n"
            "config interface\n\toption name 'eth0'\n\toption mode 'pppoe'\n"
            "config interface\n\toption name 'eth1'\n\toption mode 'l3'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n",
            /* tcp：方向/tfo/max_batches 非法 */
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption directions 'in'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption tfo 'preserve'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption max_batches '33'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption max_batches 'x'\n",
            /* udp：trigger/initial_packets/idle_timeout 非法 */
            "config service 'main'\n\toption enabled '0'\nconfig udp 'udp'\n\toption trigger 'ingress'\n",
            "config service 'main'\n\toption enabled '0'\nconfig udp 'udp'\n\toption initial_packets '0'\n",
            "config service 'main'\n\toption enabled '0'\nconfig udp 'udp'\n\toption idle_timeout '3601'\n",
            /* 注入：越界、burst < repeat */
            "config service 'main'\n\toption enabled '0'\nconfig injection 'injection'\n\toption ttl '0'\n",
            "config service 'main'\n\toption enabled '0'\nconfig injection 'injection'\n\toption repeat '9'\n",
            "config service 'main'\n\toption enabled '0'\nconfig injection 'injection'\n\toption percent '100'\n",
            "config service 'main'\n\toption enabled '0'\nconfig injection 'injection'\n\toption rate '0'\n",
            "config service 'main'\n\toption enabled '0'\nconfig injection 'injection'\n\toption estimate_hops 'x'\n",
            "config service 'main'\n\toption enabled '0'\nconfig injection 'injection'\n\toption repeat '4'\n\toption burst '3'\n",
            /* runtime 越界 */
            "config service 'main'\n\toption enabled '0'\nconfig runtime 'runtime'\n\toption tcp_entries '63'\n",
            "config service 'main'\n\toption enabled '0'\nconfig runtime 'runtime'\n\toption udp_entries '1048577'\n",
            "config service 'main'\n\toption enabled '0'\nconfig runtime 'runtime'\n\toption lease '3'\n",
            /* 模板：缺 type / 类型非法 / 协议不匹配 / 缺 value / 内容非法 / 自定义带路径 */
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\n"
            "config tcp_payload 'p'\n\toption value 'a.example.com'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\n"
            "config tcp_payload 'p'\n\toption type 'ftp'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\n"
            "config tcp_payload 'p'\n\toption type 'sip'\n\toption value 'sip:a@b'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\n"
            "config tcp_payload 'p'\n\toption type 'http'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\n"
            "config tcp_payload 'p'\n\toption type 'http'\n\toption value 'bad host'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\n"
            "config tcp_payload 'p'\n\toption type 'custom'\n\toption value '../etc/passwd'\n",
            /* 启用 TCP 却无启用模板 */
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '1'\nconfig udp 'udp'\n\toption enabled '0'\n",
            /* 豁免：枚举非法 / family any 带地址 / CIDR 非法 / 端口非法 / 超过 8 值 */
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\toption l4 'icmp'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\toption family 'dual'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\toption dir 'in'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\toption family 'any'\n\tlist src '10.0.0.0/8'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\toption family 'ipv4'\n\tlist src '10.0.0.0/33'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\tlist dport '70000'\n",
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n"
            "config exempt 'r'\n\tlist sport '1'\n\tlist sport '2'\n\tlist sport '3'\n\tlist sport '4'\n\tlist sport '5'\n\tlist sport '6'\n\tlist sport '7'\n\tlist sport '8'\n\tlist sport '9'\n",
            /* 非 UCI --config 路径拒 */
            "",
        };
        char err2[512];
        for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
            struct ff_options bad;
            int rc;
            if (i + 1 == sizeof(invalid) / sizeof(invalid[0])) {
                rc = ff_config_read("/tmp/whatever.toml", &bad, err2, sizeof(err2));
                assert(rc);
                continue;
            }
            rc = parse_uci(invalid[i], &bad, err2, sizeof(err2));
            if (rc == 0) {
                fprintf(stderr, "expected invalid case %u to fail\n", i);
                assert(0);
            }
        }
    }

    /* ---- 6. 超过上限：9 个接口 / 9 条 TCP 模板 / 33 条豁免 ---- */
    {
        char cfg[8192];
        size_t off = 0;
        off += (size_t)snprintf(cfg + off, sizeof(cfg) - off,
            "config service 'main'\n\toption enabled '1'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n");
        for (int i = 0; i < 9; i++)
            off += (size_t)snprintf(cfg + off, sizeof(cfg) - off,
                "config interface\n\toption name 'eth%d'\n", i);
        assert(parse_uci(cfg, &o, error, sizeof(error)));

        off = (size_t)snprintf(cfg, sizeof(cfg),
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n");
        for (int i = 0; i < 9; i++)
            off += (size_t)snprintf(cfg + off, sizeof(cfg) - off,
                "config tcp_payload 'p%d'\n\toption type 'http'\n\toption value 'a%d.example.com'\n", i, i);
        assert(parse_uci(cfg, &o, error, sizeof(error)));

        off = (size_t)snprintf(cfg, sizeof(cfg),
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n");
        for (int i = 0; i < 33; i++)
            off += (size_t)snprintf(cfg + off, sizeof(cfg) - off, "config exempt 'e%d'\n", i);
        assert(parse_uci(cfg, &o, error, sizeof(error)));
    }

    /* ---- 7. 小于等于上限：8 接口 / 8 模板 / 32 豁免通过 ---- */
    {
        char cfg[8192];
        size_t off = 0;
        off += (size_t)snprintf(cfg + off, sizeof(cfg) - off,
            "config service 'main'\n\toption enabled '1'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n");
        for (int i = 0; i < 8; i++)
            off += (size_t)snprintf(cfg + off, sizeof(cfg) - off,
                "config interface\n\toption name 'eth%d'\n", i);
        assert(!parse_uci(cfg, &o, error, sizeof(error)));
        assert(o.device_count == 8);

        off = (size_t)snprintf(cfg, sizeof(cfg),
            "config service 'main'\n\toption enabled '0'\nconfig tcp 'tcp'\n\toption enabled '0'\nconfig udp 'udp'\n\toption enabled '0'\n");
        for (int i = 0; i < 32; i++)
            off += (size_t)snprintf(cfg + off, sizeof(cfg) - off, "config exempt 'e%d'\n", i);
        assert(!parse_uci(cfg, &o, error, sizeof(error)));
        assert(o.exempt_count == 32);
    }

    printf("PASS: UCI 直接解析/默认值/上限/枚举/模板/内置豁免输出\n");
    return 0;
}
