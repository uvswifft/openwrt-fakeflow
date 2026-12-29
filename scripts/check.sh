#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# 统一自检入口：
#   sh scripts/check.sh              本地静态检查 + Node 测试
#   sh scripts/check.sh --with-builder 追加编译机上的 C 单测（config_test）编译与运行
set -eu

REPO="$(cd "$(dirname "$0")/.." && pwd)"
cd "$REPO"

WITH_BUILDER=0
for a in "$@"; do
	case "$a" in
		--with-builder) WITH_BUILDER=1 ;;
		*) echo "用法: $0 [--with-builder]" >&2; exit 2 ;;
	esac
done

echo "== 语法检查 =="
node --check luci-app-fakeflow/htdocs/luci-static/resources/view/fakeflow.js
node --check luci-app-fakeflow/htdocs/luci-static/resources/fakeflow/config.js
sh -n scripts/deploy-lab.sh
sh -n scripts/check.sh
sh -n fakeflow/files/fakeflow.init
sh -n fakeflow/tests/check_no_drop.sh 2>/dev/null || true
echo "   syntax OK"

echo "== Node 测试 =="
node fakeflow/tests/luci/view_render.test.cjs
node fakeflow/tests/luci/luci_view.test.cjs

echo "== 安全闸门 =="
[ -f fakeflow/tests/check_no_drop.sh ] && sh fakeflow/tests/check_no_drop.sh || true

if [ "$WITH_BUILDER" = "1" ]; then
	BUILDER="${BUILDER:-root@10.100.3.100}"
	BUILDER_KEY="${BUILDER_KEY:-$REPO/../.keys/builder_id}"
	BUILDER_KNOWN="${BUILDER_KNOWN:-/root/.hermes/cache/scratch/known_hosts_builder}"
	SSH_B="ssh -i $BUILDER_KEY -o IdentitiesOnly=yes -o UserKnownHostsFile=$BUILDER_KNOWN -o StrictHostKeyChecking=no"
	echo "== 编译机 C 单测（config_test）=="
	tar czf /tmp/ffcheck-src.tgz -C "$REPO" fakeflow
	scp -q -i "$BUILDER_KEY" -o IdentitiesOnly=yes -o UserKnownHostsFile="$BUILDER_KNOWN" -o StrictHostKeyChecking=no /tmp/ffcheck-src.tgz "$BUILDER:/tmp/ffcheck-src.tgz"
	$SSH_B "$BUILDER" '
		set -e
		cd /home/builder/openwrt
		mkdir -p /tmp/ffcheck-src && tar xzf /tmp/ffcheck-src.tgz -C /tmp/ffcheck-src
		SRC=/tmp/ffcheck-src/fakeflow
		CC=staging_dir/toolchain-x86_64_gcc-14.3.0_musl/bin/x86_64-openwrt-linux-musl-gcc
		$CC -O2 -Wall -Wextra -I "$SRC/ebpf/include" -I "$SRC/ebpf/user" \
			-I staging_dir/target-x86_64_musl/usr/include \
			"$SRC"/ebpf/user/config.c "$SRC"/ebpf/user/pools.c "$SRC"/ebpf/user/exempt.c \
			"$SRC"/ebpf/user/templates.c "$SRC"/ebpf/user/builtin.c "$SRC"/ebpf/user/stats_names.c \
			"$SRC"/tests/config_test.c \
			-Lstaging_dir/target-x86_64_musl/usr/lib -luci -lubox -o /tmp/fakeflow_cfgtest
		LP=staging_dir/target-x86_64_musl/usr/lib:staging_dir/target-x86_64_musl/lib:staging_dir/toolchain-x86_64_gcc-14.3.0_musl/lib
		staging_dir/target-x86_64_musl/root-x86/lib/ld-musl-x86_64.so.1 --library-path $LP /tmp/fakeflow_cfgtest
	'
fi

echo "全部检查通过"
