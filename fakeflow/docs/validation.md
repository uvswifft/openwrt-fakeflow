# 验证记录与边界

本文记录当前仓库（1.0 / OpenWrt 25.12）做过的验证；当前结论见仓库根 `PROGRESS.md`。

## 本地自动化

| 检查 | 命令 / 内容 |
|---|---|
| BPF 对象 | OpenWrt 标准 `include/bpf.mk`：`$(CLANG) -target $(BPF_ARCH)-linux-gnu $(BPF_CFLAGS)` + `llvm-opt -O1` + `llvm-dis` + `llvm-llc -mcpu=v3` + `llvm-strip --strip-debug`（bpf-headers 提供内核头；-O2 会触发 6.12 verifier 零长度读，故按主线 tcp-in-udp 用 -O1） |
| 用户态 | `gcc -Wall -Wextra -Werror`（clang 同）零告警；`-lbpf -lelf -lz` |
| C 单测 | `tests/config_test.c`：UCI 直接解析、默认值、上限 8/8/32、每字段 8 值、枚举、模板构造（含自定义载荷）、内置豁免输出 |
| 安全闸门 | `bash tests/check_no_drop.sh`（observer 不得出现 `TC_ACT_SHOT`） |
| shell/ucode | `sh -n`：`files/fakeflow.init`；rpcd 插件 `/usr/share/rpcd/ucode/luci.fakeflow` 用 `ucode <file>` 语法检查 + 真机 `ubus call` 逐方法实测 |
| 页面 | `node --check`；`node fakeflow/tests/luci/luci_view.test.cjs`（结构 + PO 对齐）；`view_render.test.cjs`（桩下 render/页签/校验/保存链路） |
| 打包 | 编译机 `make package/fakeflow/compile`、`make package/luci-app-fakeflow/compile`；`sh scripts/check.sh [--with-builder]` |

## 测试机验收（10.100.0.253）

veth 对 `ff0`↔`ff1`（203.0.113.9/24 ↔ 203.0.113.1/24）上抓包实测：
模板池 A/B 交替、调序后顺序翻转、`udp dport 53` 豁免 skip 增长而 fake 不增、
upload 1200/1201/空文件边界、同名覆盖、family/端口校验、reload 热切换世代、
运行模式 only-ipv4、`files` refs 与 file_delete/file_rename 引用保护；
eth0 全程未挂 TC，ping 无丢包。

## 未验证边界

- 真实运营商 DPI 效果、真实 PPPoE 协商、SQM/CAKE、多队列与各种 offload 组合。
- 小内存设备上 BPF 加载内存余量（512 MiB 测试机通过，128 MiB 级未测）。
- 真实浏览器（argon 主题）下页面全部交互的人工点验。
