/* SPDX-License-Identifier: GPL-2.0-only */
/* 计数器名表：单独成文件，让单元测试可以只链接它而不必链接 main.c。 */
#include "fakeflow.h"

const char *ff_stat_names[FF_STATS_MAX] = {
    "tcp_syn_seen", "tcp_synack_eligible", "tfo_stripped", "skip_synack_data",
    "udp_new_flow", "udp_early_seen", "udp_window_exhausted",
    "fake_attempt", "fake_build_ok", "fake_submit_ok", "clone_failed", "builder_failed",
    "skip_private_remote", "skip_near_peer", "ttl_unestimated", "skip_fragment",
    "skip_gso", "skip_layout", "map_insert_failed", "request_expired",
    "rate_limited", "lease_expired", "internal_loop_blocked", "skip_auth",
    "skip_mtu", "tfo_failed",
    "skip_exempt", "pool_empty"
};
