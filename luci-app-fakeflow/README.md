# luci-app-fakeflow

LuCI 前端 + rpcd 后端，用于配置和控制 FakeFlow（TCP/UDP 伪装载荷注入，守护进程为 `fakeflow`）。

## 内容

| 路径 | 作用 |
| --- | --- |
| `htdocs/luci-static/resources/view/fakeflow.js` | 页面（原生 CBI：7 页签、只读列表、四个折叠只读块） |
| `htdocs/luci-static/resources/fakeflow/config.js` | 页面侧 CIDR / 端口校验（最终以 daemon `fakeflow check` 为准） |
| `root/usr/share/rpcd/ucode/luci.fakeflow` | rpcd ucode 插件，ubus 对象 `luci.fakeflow`（get/status/logs/files/upload/file_delete/file_rename） |
| `root/usr/share/rpcd/acl.d/luci-app-fakeflow.json` | ACL（read/write ubus + uci） |
| `root/usr/share/luci/menu.d/luci-app-fakeflow.json` | 菜单：服务 → FakeFlow |
| `root/etc/uci-defaults/80_fakeflow` | 首装兜底：建 `/etc/fakeflow/payloads` 并 chmod 0700（幂等） |
| `po/zh_Hans/fakeflow.po` | 中文翻译（以 `po/templates/fakeflow.pot` 为 msgid 源） |
| `po/templates/fakeflow.pot` | 翻译模板 |

## 构建

放入 OpenWrt 源码树（已安装 luci feed，如 `~/openwrt/feeds/luci`）：

```sh
make package/luci-app-fakeflow/compile
```

依赖 `+luci-base +fakeflow`；`fakeflow` 守护进程包提供 `/etc/config/fakeflow` 与 `fakeflow` 命令。

## 说明

- 保存走 OpenWrt 标准 uci 保存 / 保存并应用；页面不自写 `/etc/config/fakeflow`。
- 页面默认英文（源串英文），中文由 `luci-i18n-fakeflow-zh-cn`（lmo）提供。
