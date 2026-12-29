#!/bin/sh
# 直接把工作区代码铺到测试机（跳过打 apk），用于日常改代码后的快速验证。
#
# 用法：
#   scripts/deploy-lab.sh               # 只铺前端 / rpcd / 脚本（秒级）
#   scripts/deploy-lab.sh --with-bin    # 连守护进程二进制和 BPF 对象一起铺（先在编译机增量编译）
#
# 环境变量：
#   LAB_HOST   测试机（默认 root@10.100.0.253）
#   BUILDER    编译机（默认 root@10.100.3.100），--with-bin 时用
#   OPENWRT_LAB253_PASS  测试机口令（从 /root/.hermes/.env 读）
set -e

LAB="${LAB_HOST:-root@10.100.0.253}"
BUILDER="${BUILDER:-root@10.100.3.100}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
ASK="${SSH_ASKPASS:-/root/.hermes/bin/askpass.sh}"
BUILDER_KEY="$REPO/../.keys/builder_id"
SSH_OPTS="-o NumberOfPasswordPrompts=1 -o PubkeyAuthentication=no"
SSH_OPTS_BUILDER="-i $BUILDER_KEY -o IdentitiesOnly=yes -o UserKnownHostsFile=/root/.hermes/cache/scratch/known_hosts_builder"
WITH_BIN=0
WITH_I18N=0
for a in "$@"; do
	case "$a" in
		--with-bin) WITH_BIN=1 ;;
		--with-i18n) WITH_I18N=1 ;;
		esac
done

# 测试机口令（ssh 口令登录 + askpass）
if [ -z "$OPENWRT_LAB253_PASS" ] && [ -f /root/.hermes/.env ]; then
	OPENWRT_LAB253_PASS=$(grep -m1 '^OPENWRT_LAB253_PASS=' /root/.hermes/.env | cut -d= -f2-)
	export OPENWRT_LAB253_PASS
fi

lab_run()  { env SSH_ASKPASS="$ASK" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 setsid -w ssh $SSH_OPTS "$LAB" "$@"; }
lab_copy() { env SSH_ASKPASS="$ASK" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 setsid -w scp -q -O $SSH_OPTS "$1" "$LAB:$2"; }
bd_run()   { ssh $SSH_OPTS_BUILDER "$BUILDER" "$@"; }
bd_copy()  { scp -q $SSH_OPTS_BUILDER "$BUILDER:$1" "$2"; }

need_builder=0
[ "$WITH_BIN" = "1" ] && need_builder=1
[ "$WITH_I18N" = "1" ] && need_builder=1
if [ "$need_builder" = "1" ]; then
	echo "== 0/3 同步源码到编译机"
	tar czf /tmp/ffsync.tgz -C "$REPO" fakeflow luci-app-fakeflow
	scp -q $SSH_OPTS_BUILDER /tmp/ffsync.tgz "$BUILDER:/tmp/ffsync.tgz"
	bd_run "cd /home/builder/openwrt/package && rm -rf fakeflow luci-app-fakeflow && tar xzf /tmp/ffsync.tgz"
	echo "   已同步"
fi

echo "== 1/3 前端（view / config 模块）"
lab_run "mkdir -p /www/luci-static/resources/view /www/luci-static/resources/fakeflow"
for f in "$REPO"/luci-app-fakeflow/htdocs/luci-static/resources/view/*.js; do
	lab_copy "$f" "/www/luci-static/resources/view/$(basename "$f")"
	echo "   view/$(basename "$f")"
done
for f in "$REPO"/luci-app-fakeflow/htdocs/luci-static/resources/view/*.css; do
	[ -f "$f" ] || continue
	lab_copy "$f" "/www/luci-static/resources/view/$(basename "$f")"
	echo "   view/$(basename "$f")"
done
for f in "$REPO"/luci-app-fakeflow/htdocs/luci-static/resources/fakeflow/*.js; do
	lab_copy "$f" "/www/luci-static/resources/fakeflow/$(basename "$f")"
	echo "   fakeflow/$(basename "$f")"
done

echo "== 2/3 rpcd / ACL / 菜单 / 初始化脚本"
lab_run "mkdir -p /usr/share/rpcd/ucode; rm -f /usr/libexec/rpcd/fakeflow /usr/share/rpcd/ucode/fakeflow"
lab_copy "$REPO/luci-app-fakeflow/root/usr/share/rpcd/ucode/luci.fakeflow" /usr/share/rpcd/ucode/luci.fakeflow
lab_copy "$REPO/luci-app-fakeflow/root/usr/share/rpcd/acl.d/luci-app-fakeflow.json" /usr/share/rpcd/acl.d/luci-app-fakeflow.json
lab_copy "$REPO/luci-app-fakeflow/root/usr/share/luci/menu.d/luci-app-fakeflow.json" /usr/share/luci/menu.d/luci-app-fakeflow.json
[ -f "$REPO/fakeflow/files/fakeflow.init" ] && lab_copy "$REPO/fakeflow/files/fakeflow.init" /etc/init.d/fakeflow
# Argon 主题的 js-version 参与 LuCI 资源版本号（view/*.js?v=...-argon-<hash>、翻译 ?v=）；
# 铺完前端/PO 后按 view+config.js+PO 内容重新算一个，浏览器就会拿新 URL 而不是吃旧缓存。
RESVER=$( (cat "$REPO/luci-app-fakeflow/htdocs/luci-static/resources/view/fakeflow.js" \
	"$REPO/luci-app-fakeflow/htdocs/luci-static/resources/view/fakeflow.css" \
	"$REPO/luci-app-fakeflow/htdocs/luci-static/resources/fakeflow/config.js" \
	"$REPO/luci-app-fakeflow/po/zh_Hans/fakeflow.po") | sha256sum | cut -c1-16)
lab_run "[ -f /www/luci-static/argon/js-version ] && echo $RESVER > /www/luci-static/argon/js-version; chmod 755 /usr/share/rpcd/ucode/luci.fakeflow /etc/init.d/fakeflow 2>/dev/null; rm -f /tmp/luci-indexcache* /tmp/luci-modulecache/* 2>/dev/null; /etc/init.d/rpcd restart; echo '   rpcd restarted'"


if [ "$WITH_BIN" = "1" ]; then
	echo "== 3/3 守护进程二进制 + BPF 对象（编译机增量编译）"
	bd_run "cd /home/builder/openwrt && make package/fakeflow/compile V=s >/tmp/ff-fast.log 2>&1 && echo '   build ok'"
	PKG=$(bd_run "ls -dt /home/builder/openwrt/build_dir/target-x86_64_musl/fakeflow-*/ | head -1")
	bd_copy "${PKG%/}/fakeflow" /tmp/ff-bin
	bd_copy "${PKG%/}/fakeflow.bpf.o" /tmp/ff-bpf.o
	# 直接覆盖正在运行的二进制会报 "Text file busy"，先落到 /tmp，停服务后再 mv
	lab_copy /tmp/ff-bin /tmp/ff-bin.new
	lab_copy /tmp/ff-bpf.o /tmp/ff-bpf.o.new
	# 只有原本在跑才拉起（测试机默认 disable，不能靠 init.d enabled 判断）
	lab_run 'WAS=$(/usr/sbin/fakeflow status >/dev/null 2>&1 && echo 1 || echo 0); /etc/init.d/fakeflow stop >/dev/null 2>&1; mv -f /tmp/ff-bin.new /usr/sbin/fakeflow && mv -f /tmp/ff-bpf.o.new /usr/lib/fakeflow/fakeflow.bpf.o; chmod 755 /usr/sbin/fakeflow; [ "$WAS" = 1 ] && /etc/init.d/fakeflow start >/dev/null 2>&1; echo "   binary replaced (was_running=$WAS)"'
else
	echo "== 3/3 跳过二进制（需要时加 --with-bin）"
	lab_run "/usr/sbin/fakeflow status >/dev/null 2>&1 && /etc/init.d/fakeflow reload >/dev/null 2>&1; true"
fi

if [ "$WITH_I18N" = "1" ]; then
	echo "== i18n 编译 .lmo 并直接铺"
	bd_run "cd /home/builder/openwrt && make package/luci-app-fakeflow/compile V=s >/tmp/ff-i18n.log 2>&1 && echo '   lmo built'"
	LMO=$(bd_run "find /home/builder/openwrt/build_dir -name 'fakeflow.zh-cn.lmo' -newermt '-20 minutes' | head -1")
	[ -n "$LMO" ] || LMO=$(bd_run "find /home/builder/openwrt/build_dir -name 'fakeflow.zh-cn.lmo' | head -1")
	bd_copy "$LMO" /tmp/ff.lmo
	lab_copy /tmp/ff.lmo /usr/lib/lua/luci/i18n/fakeflow.zh-cn.lmo
	lab_run "rm -f /tmp/luci-indexcache*"
	echo "   fakeflow.zh-cn.lmo 已更新"
fi

echo "== 完成：浏览器 Ctrl+Shift+R 强刷页面即可"
