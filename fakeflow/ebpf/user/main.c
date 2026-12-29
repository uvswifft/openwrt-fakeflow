/* SPDX-License-Identifier: GPL-2.0-only */
#include "fakeflow.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FF_RUNTIME_DIR
#define FF_RUNTIME_DIR "/run/fakeflow"
#endif

static int usage(void) {
    fprintf(stderr,
        "Usage: fakeflow {check|validate|dump-builtin|run|status|stats|reload|stop|panic}\n"
        "                [--object FILE] [--runtime-dir DIR]\n"
        "                [--payload-dir DIR] [--json]\n"
        "  check        validate current UCI (/etc/config/fakeflow): 0 = ok, 1 = failed (one-line reason on stderr)\n"
        "  validate     same as check, also prints interface probe results\n"
        "  dump-builtin print built-in exemption list (JSON)\n"
        "  stats        print counters + generation + mode (JSON)\n"
        "  panic        detach leftover TC filters from the kernel (when the instance is dead or the NIC misbehaves)\n");
    return 2;
}

int main(int argc, char **argv) {
    const char *config = "@uci";   /* 直接读 /etc/config/fakeflow */
    const char *object = "/usr/lib/fakeflow/fakeflow.bpf.o";
    const char *runtime = FF_RUNTIME_DIR;
    const char *payload_dir = NULL;
    const char *command;

    if (argc < 2) return usage();
    command = argv[1];

    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--json")) continue;
        if (i + 1 == argc) return usage();
        if (!strcmp(argv[i], "--object")) object = argv[++i];
        else if (!strcmp(argv[i], "--runtime-dir")) runtime = argv[++i];
        else if (!strcmp(argv[i], "--payload-dir")) payload_dir = argv[++i];
        else return usage();
    }

    if (!strcmp(command, "run")) return ff_run(config, object, runtime);

    /* 急救入口：不依赖运行中的实例，直接把残留 TC filter 摘掉。 */
    if (!strcmp(command, "panic")) {
        if (ff_panic(runtime)) { fprintf(stderr, "panic: cleanup failed\n"); return 1; }
        printf("OK detached\n");
        return 0;
    }

    if (!strcmp(command, "dump-builtin")) return ff_dump_builtin(stdout) ? 1 : 0;

    if (!strcmp(command, "status") || !strcmp(command, "stats") ||
        !strcmp(command, "reload") || !strcmp(command, "stop")) {
        return ff_client(runtime, command);
    }

    if (!strcmp(command, "check") || !strcmp(command, "validate")) {
        struct ff_options o;
        char error[512];
        if (ff_config_read(config, &o, error, sizeof(error))) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        if (payload_dir) {
            if (strlen(payload_dir) >= sizeof(o.payload_dir)) {
                fprintf(stderr, "payload directory path too long\n");
                return 1;
            }
            snprintf(o.payload_dir, sizeof(o.payload_dir), "%s", payload_dir);
            if (ff_templates(&o, error, sizeof(error))) {
                fprintf(stderr, "%s\n", error);
                return 1;
            }
        }
        if (!strcmp(command, "check")) return ff_check_ex(&o, 0, 0) ? 1 : 0;
        return ff_check(&o) ? 1 : 0;
    }

    return usage();
}
