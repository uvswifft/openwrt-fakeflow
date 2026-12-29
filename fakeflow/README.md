# fakeflow — FakeFlow 守护进程（OpenWrt 25.x 包）

用 TC/eBPF 在 TCP 握手和 UDP 流初期注入低 TTL/Hop Limit 假载荷；原包走正常路径不被改动。
用户态用 C + libbpf，负责读配置、构造模板池、挂 TC（observer/builder）、租约与统计。

本目录是 **OpenWrt feed 里的包目录**，由 buildroot 编译，不是可独立 `make` 的工程：

```
fakeflow/
  Makefile            包配方（PKG_NAME/产物 fakeflow-*.apk，版本 1.0）
  ebpf/bpf/           observer.bpf.c、builder.bpf.c 及解析头
  ebpf/user/          main/config/templates/exempt/attach/lifecycle 等
  files/fakeflow.config   默认 UCI（装到 /etc/config/fakeflow）
  files/fakeflow.init     procd 脚本（装到 /etc/init.d/fakeflow）
  tests/              config_test.c（ASan/UBSan）、check_no_drop.sh 等
  docs/               ebpf-implementation-spec.md、validation.md
```

## 配置与运行

- 配置唯一来源是 UCI `/etc/config/fakeflow`（字段契约见 `docs/schema-v2.md`；模板池 ≤8/协议、豁免 ≤32 条）。
  daemon 启动/reload 时用 libuci 直接读 UCI 并解析校验（无内存 TOML 层），不落盘 TOML 文件。
- 自定义载荷文件放 `/etc/fakeflow/payloads/{tcp,udp}/`（1–1200 字节），UCI 模板 `type=custom` + `option file <文件名>`。
- 监听接口段（`{interface}`）支持 `option enabled '0'`：停用接口保留在列表但不挂 TC hook。
- 启停：`/etc/init.d/fakeflow start|stop|reload`（procd）；装包默认 `enable` 开机自启（是否拉起看 `main.enabled`，默认关）。
- 管理：页面 `/cgi-bin/luci/admin/services/fakeflow`（luci-app-fakeflow）或 `ubus call luci.fakeflow get/status/files ...`。

## 命令

```text
fakeflow check       # 校验当前 UCI；0=通过，1=失败
fakeflow validate    # 同 check + 接口探测
fakeflow run --object /usr/lib/fakeflow/fakeflow.bpf.o
fakeflow status      # JSON {"running":true,"generation":N,...}，退出码 0/1
fakeflow stats --json
fakeflow reload | stop | panic
fakeflow dump-builtin
```

## 编译与验证

在编译机的 OpenWrt 源码树里：feed 接入后 `make package/fakeflow/compile V=s`（需 OpenWrt 的 BPF 工具链/bpf-headers、libbpf/libelf/zlib）。
验证手段与边界见 `docs/validation.md`，当前验收结论见仓库根 `PROGRESS.md`。
