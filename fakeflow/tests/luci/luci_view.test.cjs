/*
 * FakeFlow 页面静态检查 + 配置模型单测。
 * 运行：node fakeflow/tests/luci/luci_view.test.cjs   （工作目录=仓库根）
 *
 * view/fakeflow.js 已改为原生 LuCI CBI（form.Map / form.GridSection / form.DynamicList），
 * 本地没有 LuCI 的 form.js / uci.js，渲染路径只能在真机验证；这里检查：
 *   1) 页面源码真的是原生写法（无自造 CSS / 无 chips / 用 form.Map + GridSection）；
 *   2) 视图里的每条 _() 文案在 po/zh_Hans/fakeflow.po 里都有中文译文；
 *   3) config.js 的 CIDR / 端口校验；
 *   4) 随包发布的 menu.d / acl.d JSON 可解析。
 */
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');

const ROOT = path.resolve(__dirname, '..', '..', '..');
const RES = path.join(ROOT, 'luci-app-fakeflow', 'htdocs', 'luci-static', 'resources');
const VIEW = path.join(RES, 'view', 'fakeflow.js');
const PO = path.join(ROOT, 'luci-app-fakeflow', 'po', 'zh_Hans', 'fakeflow.po');

const viewSrc = fs.readFileSync(VIEW, 'utf8');
const configSrc = fs.readFileSync(path.join(RES, 'fakeflow', 'config.js'), 'utf8');

/* ---------------- 1. 视图结构断言 ---------------- */

assert.ok(/new form\.Map\(/.test(viewSrc), '必须用 form.Map');
assert.ok(/form\.GridSection/.test(viewSrc), '列表必须用 form.GridSection');
assert.ok(/form\.DynamicList/.test(viewSrc), '多值字段必须用 form.DynamicList');
assert.ok(/widgets\.DeviceSelect/.test(viewSrc), '接口字段必须用 DeviceSelect');
assert.ok(!/STYLE\s*=\s*\[/.test(viewSrc), '不得自带 CSS 样式表');
assert.ok(!/class:\s*'chips'/.test(viewSrc) && !/\bchips\(/.test(viewSrc), '不得有自造 chips 组件');
assert.ok(!/\.fakeflow-page/.test(viewSrc), '不得注入页面作用域样式');
assert.ok(/uci\.load\(/.test(viewSrc), '配置读取必须走 uci.load（标准保存链路）');
assert.ok(!/__ffPolled/.test(viewSrc), '轮询不得再用 window 全局标记');
assert.ok(!/handleSave/.test(viewSrc), '不得再自定义保存处理');
assert.ok(/method: 'upload', params: \[\s*'proto',\s*'filename',\s*'data'\s*\]/.test(viewSrc), 'upload 的 rpc 参数须含 proto');

/* ---------------- 2. 文案与 PO 对齐 ---------------- */

const po = fs.readFileSync(PO, 'utf8');
const entries = {};
{
	const re = /^msgid "((?:[^"\\]|\\.)*)"\nmsgstr "((?:[^"\\]|\\.)*)"/gm;
	let m;
	while ((m = re.exec(po))) entries[m[1].replace(/\\"/g, '"').replace(/\\\\/g, '\\')] = m[2];
}
const msgids = [];
for (const m of (viewSrc + configSrc).matchAll(/_\s*\(\s*'((?:[^'\\]|\\.)*)'\s*\)/g)) {
	const s = m[1];
	if (!msgids.includes(s)) msgids.push(s);
}
const missing = msgids.filter(s => !(s in entries) || entries[s] === '');
assert.deepEqual(missing, [], 'PO 缺少译文: ' + missing.join(' | '));
const IDENTITY_OK = new Set([ 'FakeFlow', 'IPv4+IPv6', 'TCP', 'UDP', 'L4', 'TCP Fast Open' ]);
const same = msgids.filter(s => entries[s] === s && /^[A-Za-z]/.test(s) && !IDENTITY_OK.has(s));
assert.deepEqual(same, [], '英文 msgid 的译文仍是英文: ' + same.join(' | '));
console.log('PO 对齐：' + msgids.length + ' 条视图文案全部有中文译文');

/* ---------------- 3. config.js 校验单测 ---------------- */

/* 只加载本仓库自己的源文件（与旧版测试同法），不接收任何外部输入 */
const cfg = new Function('baseclass', '_', configSrc)({ extend: x => x }, s => s);

assert.equal(cfg.cidrError('10.0.0.0/8', 'ipv4'), '');
assert.notEqual(cfg.cidrError('2001:db8::/32', 'ipv4'), '');
assert.notEqual(cfg.cidrError('1.1.1.1', 'ipv6'), '');
assert.notEqual(cfg.cidrError('10.0.0.0/33', 'ipv4'), '');
assert.notEqual(cfg.cidrError('10.0.0.999', 'ipv4'), '');
/* IPv6 结构收紧：只允许一个 ::、每组 1-4 位十六进制、组数对 */
assert.equal(cfg.cidrError('2001:db8::1/64', 'ipv6'), '');
assert.equal(cfg.cidrError('::1', 'ipv6'), '');
assert.equal(cfg.cidrError('fe80::/10', 'ipv6'), '');
assert.equal(cfg.cidrError('1:2:3:4:5:6:7:8', 'ipv6'), '');
assert.notEqual(cfg.cidrError('1::2::3', 'ipv6'), '', '两个 :: 要拒');
assert.notEqual(cfg.cidrError('12345::', 'ipv6'), '', '组超 4 位要拒');
assert.notEqual(cfg.cidrError(':::', 'ipv6'), '', '三个冒号要拒');
assert.notEqual(cfg.cidrError('1:2:3:4:5:6:7', 'ipv6'), '', '无 :: 只有 7 组要拒');
assert.notEqual(cfg.cidrError('1:2:3:4:5:6:7:8:9', 'ipv6'), '', '9 组要拒');
assert.notEqual(cfg.cidrError('2001:db8::/129', 'ipv6'), '', '前缀 >128 要拒');
assert.notEqual(cfg.cidrError('2001:db8::1/64/2', 'ipv6'), '', '两个斜杠要拒');
assert.equal(cfg.portError('53'), '');
assert.equal(cfg.portError('1000-2000'), '');
assert.notEqual(cfg.portError('0'), '');
assert.notEqual(cfg.portError('70000'), '');
assert.notEqual(cfg.portError('2000-1000'), '');

/* ---------------- 4. 随包 JSON ---------------- */

for (const rel of [ [ 'root', 'usr', 'share', 'luci', 'menu.d', 'luci-app-fakeflow.json' ],
                    [ 'root', 'usr', 'share', 'rpcd', 'acl.d', 'luci-app-fakeflow.json' ] ])
	JSON.parse(fs.readFileSync(path.join(ROOT, 'luci-app-fakeflow', ...rel), 'utf8'));

console.log('PASS: 原生 LuCI 视图静态检查 + PO 对齐 + config.js 校验单测通过');
