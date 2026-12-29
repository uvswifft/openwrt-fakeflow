#!/bin/sh
# 回归闸门：观测程序（ff_ingress/ff_egress）绝不允许出现 TC_ACT_SHOT。
# 被观测的是真实业务流量（可能含管理口），任何 DROP 都会变成「随机丢包」这类
# 无法远程排查的故障。假包构造程序（ff_builder）在自建 dummy 上跑，允许 SHOT。
set -e
f="$(dirname "$0")/../ebpf/bpf/observer.bpf.c"
# 去掉纯注释行（* / /* // 开头）再找，避免注释里的说明文字误报。
hit="$(awk '!/^[[:space:]]*(\*|\/\*|\/\/)/' "$f" | grep -n "TC_ACT_SHOT" || true)"
if [ -n "$hit" ]; then
	printf '%s\n' "$hit" >&2
	echo "FAIL: observer.bpf.c 代码里出现 TC_ACT_SHOT（观测程序必须只返回 TC_ACT_UNSPEC）" >&2
	exit 1
fi
echo "PASS: observer.bpf.c 无 TC_ACT_SHOT"
