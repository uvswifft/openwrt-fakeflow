/* 页面渲染冒烟测试：在 node 里用最小桩（form/uci/rpc/ui/poll/widgets/dom/E）跑 view/fakeflow.js 的 render()/原生页签/decorate()，
 * 检查 form.Map / GridSection / DynamicList 的调用顺序、页签分组与标准保存链路接线，不依赖 LuCI 本体。
 * 只加载本仓库自己的源文件（new Function 仅用于加载本地文件，不接外部输入）。
 * 运行：node fakeflow/tests/luci/view_render.test.cjs */
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');

const ROOT = path.resolve(__dirname, '..', '..', '..');
const RES = path.join(ROOT, 'luci-app-fakeflow/htdocs/luci-static/resources');
const SRC = fs.readFileSync(path.join(RES, 'view/fakeflow.js'), 'utf8');
const CFG = fs.readFileSync(path.join(RES, 'fakeflow/config.js'), 'utf8');

/* ---- 最小 DOM ---- */
class El {
	constructor(tag) {
		this.tag = tag;
		this.nodeType = 1;
		this.children = [];
		this.attrs = {};
		this.parent = null;
		this.textContent = '';
	}
	get childNodes() { return this.children; }
	get firstChild() { return this.children[0]; }
	get parentNode() { return this.parent; }
	get classList() {
		const self = this;
		return {
			contains: cls => (self.attrs.class || '').split(/\s+/).includes(cls),
			add: cls => { self.attrs.class = (self.attrs.class || '') + ' ' + cls; },
			remove: cls => { self.attrs.class = (self.attrs.class || '').split(/\s+/).filter(c => c && c !== cls).join(' '); }
		};
	}
	appendChild(c) { if (c && c.parent && c.parent !== this && c.parent.removeChild) c.parent.removeChild(c); this.children.push(c); if (c && typeof c === 'object') c.parent = this; return c; }
	removeChild(c) { const i = this.children.indexOf(c); if (i >= 0) this.children.splice(i, 1); return c; }
	insertBefore(c, ref) {
		if (c && c.parent && c.parent !== this && c.parent.removeChild) c.parent.removeChild(c);
		const i = this.children.indexOf(ref);
		if (i < 0) this.children.push(c); else this.children.splice(i, 0, c);
		if (c && typeof c === 'object') c.parent = this;
		return c;
	}
	replaceChild(n, o) { const i = this.children.indexOf(o); if (i >= 0) this.children[i] = n; n.parent = this; return o; }
	setAttribute(k, v) { this.attrs[k] = v; }
	getAttribute(k) { return this.attrs[k] === undefined ? null : this.attrs[k]; }
	querySelector(sel) {
		const cls = sel.replace(/^\./, '');
		const walk = (n) => {
			for (const c of n.children) {
				if (typeof c !== 'object' || c === null) continue;
				if (c.classList.contains(cls)) return c;
				const r = walk(c);
				if (r) return r;
			}
			return null;
		};
		return walk(this);
	}
}
function E(tag, attrs, children) {
	const e = new El(tag);
	for (const k in (attrs || {})) if (k !== 'click') e.setAttribute(k, attrs[k]);
	const list = Array.isArray(children) ? children : [children];
	for (const c of list) {
		if (c === null || c === undefined) continue;
		if (typeof c === 'object') e.appendChild(c);
		else e.textContent += String(c);
	}
	return e;
}

/* ---- form 桩 ---- */
const calls = { sections: [], options: [] };
class Option {
	constructor(kind, name, title) {
		this.kind = kind;
		this.option = name;
		this.name = name;
		this.title = title;
		this.values = [];
		calls.options.push({ kind: kind.name || kind, name, title, opt: this });
	}
	value(v) { this.values.push(v); return this; }
	depends(...a) { this.dependsArgs = a; return this; }
}
class Section {
	constructor(kind, id, stype, title) {
		this.kind = kind;
		this.id = id;
		this.sectiontype = stype;
		this.stype = stype;
		this.title = title;
		this.opts = [];
		this.children = this.opts;
		calls.sections.push({ kind: kind.name || kind, id, stype, title, sec: this });
	}
	option(kind, name, ...rest) {
		if (kind.name === 'SectionValue') {
			const o = new Option(kind, name, rest[2]);
			o.secId = this.id;
			this.opts.push(o);
			o.subsection = new Section(rest[0], rest[1], rest[1], rest[2]);
			return o;
		}
		const o = new Option(kind, name, rest[0]);
		o.secId = this.id;
		this.opts.push(o);
		return o;
	}
}
class MapStub {
	constructor(cfg, title, desc) {
		this.cfg = cfg;
		this.title = title;
		this.desc = desc;
		this.secs = [];
	}
	section(kind, type, a, b) {
		/* GridSection 匿名段：sectiontype 就是调用时传的 type（与 LuCI 行为一致） */
		const s = kind.name === 'GridSection'
			? new Section(kind, type, type, a)
			: new Section(kind, type, a, b);
		this.secs.push(s);
		return s;
	}
	renderContents() {
		const root = this.root ??= new El('div');
		root.attrs.class = 'cbi-map';
		while (root.children.length) root.removeChild(root.children[0]);
		const mkSec = s => {
			const sec = E('div', { class: 'cbi-section' }, [ E('h3', {}, [ s.title || s.id ]) ]);
			sec._inst = s;
			return sec;
		};
		if (this.tabbed) {
			const panes = new Map();
			const menu = E('ul', { class: 'cbi-tabmenu' });
			for (const s of this.secs) {
				let pane = panes.get(s.sectiontype);
				if (!pane) {
					pane = E('div', { 'data-tab': s.sectiontype, 'data-tab-title': s.title || s.sectiontype });
					panes.set(s.sectiontype, pane);
					menu.appendChild(E('li', { 'data-tab': s.sectiontype, class: 'cbi-tab-disabled' }));
				}
				pane.appendChild(mkSec(s));
			}
			root.appendChild(menu);
			root.appendChild(E('div', { class: 'cbi-map-tabbed' }, [ ...panes.values() ]));
		} else {
			for (const s of this.secs) root.appendChild(mkSec(s));
		}
		root.appendChild(E('div', { class: 'cbi-page-actions' }));
		return root;
	}
	render() { return Promise.resolve(this.renderContents()); }
}
const mkCls = (Base, name) => {
	class C extends Base {}
	Object.defineProperty(C, 'name', { value: name });
	C.extend = o => {
		class X extends Base {}
		Object.defineProperty(X, 'name', { value: name });
		Object.assign(X.prototype, o);
		return X;
	};
	return C;
};
const formStub = {
	Map: MapStub,
	NamedSection: mkCls(Section, 'NamedSection'),
	GridSection: mkCls(Section, 'GridSection'),
	Flag: mkCls(Option, 'Flag'),
	ListValue: mkCls(Option, 'ListValue'),
	Value: mkCls(Option, 'Value'),
	DynamicList: mkCls(Option, 'DynamicList'),
	HiddenValue: mkCls(Option, 'HiddenValue'),
	SectionValue: mkCls(Option, 'SectionValue'),
	DummyValue: mkCls(Option, 'DummyValue')
};

/* ---- 其它桩 ---- */
const uciStub = { load: () => Promise.resolve(), sections: () => [], get: () => undefined, set: () => {} };
const rpcLog = [];
const rpcStub = { declare: d => (...args) => { rpcLog.push([ d.method ].concat(args)); return Promise.resolve({ ok: true }); } };
const uiStub = { addNotification() {}, showModal(t) { this.modal = t; }, hideModal() { this.modal = null; }, tabs: { initTabGroup() {} } };
const pollStub = { calls: 0, fn: null, add(fn, ms) { this.calls++; this.fn = fn; this.interval = ms; } };
const widgetsStub = { DeviceSelect: class DeviceSelect extends Option {} };
const domStub = { findClassInstance: el => (el && el._inst) || null };
const documentStub = { querySelector: () => null };
const tabStore = { 'fakeflow-current-tab': 'udp' };
const windowStub = { setTimeout: fn => 0, __ffPolled: false, sessionStorage: { getItem: k => tabStore[k] ?? null, setItem: (k, v) => { tabStore[k] = v; } } };

const body = SRC.replace(/\breturn view\.extend\(/, 'return (');
const view = new Function('view', 'form', 'uci', 'rpc', 'ui', 'poll', 'widgets', 'cfg', 'dom', 'E', 'L', 'window', 'document', '_',
	body)({ extend: o => o }, formStub, uciStub, rpcStub, uiStub, pollStub, widgetsStub,
	new Function('baseclass', '_', CFG)({ extend: x => x }, s => s),
	domStub, E, {}, windowStub, documentStub, s => s);

/* ---- 跑 render ---- */
(async () => {
const node = await view.render([ {}, { ok: true, service: {}, builtin: [] }, { running: false }, { files: [] }, { files: [] } ]);
assert.ok(node instanceof El, 'render 返回节点');
assert.ok(node.querySelector('.cbi-page-actions'), '有原生操作条');

const types = calls.sections.map(s => s.id);
assert.equal(types.length, 10, 'section 数量: ' + types.length);
assert.deepEqual(types, [ 'main', 'interface', 'tcp', 'tcp_payload', 'udp', 'udp_payload', 'exemptions', 'exempt', 'injection', 'runtime' ], 'section 顺序/类型');
assert.equal(view.map.tabbed, true, '使用原生 Map.tabbed');
assert.ok(!types.includes('payload'), '不再用旧 payload + pool 分段');

const opts = calls.options;

/* 运行模式 / 开机启动 挂在服务（main）下、排在启用服务之后，但 UCI 仍写 globals 段 */
const mainOpts = opts.filter(o => o.opt.secId === 'main');
assert.deepEqual(mainOpts.map(o => o.name), [ 'enabled', 'mode' ], 'main section 选项顺序');
assert.ok(!opts.some(o => o.name === 'autostart'), '不再有开机启动设置项');
assert.equal(mainOpts.find(x => x.name === 'mode').opt.ucisection, 'globals', 'mode 读写仍落在 globals 段');
const exemptionsOpts = opts.filter(o => o.opt.secId === 'exemptions');
assert.deepEqual(exemptionsOpts.map(o => o.name), [ 'enabled', '__exempt_rules__' ], '豁免总开关 + 原生嵌套规则表');
const count = kind => opts.filter(o => o.kind === kind).length;
assert.equal(count('DeviceSelect'), 1, '接口用 DeviceSelect');
assert.equal(count('DynamicList'), 4, '豁免四元组用 DynamicList');
assert.equal(count('HiddenValue'), 0, '模板池不再用隐藏 pool 字段');
assert.ok(opts.some(o => o.name === 'enabled' && o.kind === 'Flag'), 'Flag 使用');
assert.ok(opts.some(o => o.name === 'max_batches' && o.kind === 'Value'), '数值项基于 form.Value');
assert.ok(opts.some(o => o.name === 'mode' && o.kind === 'ListValue'), '下拉项使用 ListValue');

/* tfo 取值与契约一致：strip-syn | keep（不是旧的 strip） */
const tfoOpt = opts.find(o => o.name === 'tfo');
assert.deepEqual(tfoOpt.opt.values, [ 'strip-syn', 'keep' ], 'tfo 选项值对齐契约');
assert.equal(tfoOpt.opt.default, 'strip-syn', 'tfo 默认 strip-syn');

/* 两个模板池共用一个生成函数：类型选项与默认值各自正确 */
const typeOpts = opts.filter(o => o.name === 'type' && o.kind === 'ListValue');
assert.equal(typeOpts.length, 2, '两个模板池各有 type 下拉');
assert.deepEqual(typeOpts[0].opt.values, [ 'http', 'tls', 'custom' ], 'TCP 模板类型');
assert.equal(typeOpts[0].opt.default, 'http');
assert.deepEqual(typeOpts[1].opt.values, [ 'sip', 'custom' ], 'UDP 模板类型');
assert.equal(typeOpts[1].opt.default, 'sip');
assert.equal(opts.filter(o => o.name === 'pool').length, 0, '两个模板池不再有 pool 选项');

/* 豁免规则：family=any（IPv4+IPv6）时地址字段强制任意（隐藏并清存量） */
const addrOpts = opts.filter(o => o.name === 'src' || o.name === 'dst');
assert.equal(addrOpts.length, 2, '豁免规则各有 src / dst 地址字段');
for (const o of addrOpts)
	assert.deepEqual(o.opt.dependsArgs, [ { family: 'any', '!reverse': true } ], o.name + ' 在 family=any 时隐藏');

/* 序号列（#）：两个模板池 + 豁免规则三张表都有；豁免规则多一个摘要列 */
assert.equal(count('DummyValue'), 4, '4 个 # 序号列（接口/两张模板/豁免）');
const seqOpts = opts.filter(o => o.kind === 'DummyValue' && o.name === '_seq');
assert.equal(seqOpts.length, 4);
for (const o of seqOpts) {
	assert.equal(o.title, '#');
	assert.equal(o.opt.editable, false, '序号列不可编辑');
}
{
	const so = seqOpts[0].opt;
	const ctx = { section: { cfgsections: () => [ 'a', 'b' ] } };
	assert.equal(so.textvalue.call(ctx, 'b'), '2', '序号列 textvalue');
	assert.equal(so.cfgvalue.call(ctx, 'b'), '2', '序号列 cfgvalue（编辑弹窗不再显示 null）');
	const rr = await so.render(0, 'b', false);
	assert.ok(rr && Array.isArray(rr.children) && rr.children.length === 0, '编辑弹窗 render 返回空节点，不显示 # 行');
}
assert.equal(opts.filter(o => o.name === '_summary').length, 0, '不再有摘要列');
/* 豁免规则：与监听接口/模板池一致，除启用外都是只读列 */
{
	const exEn = opts.find(o => o.name === 'enabled' && o.opt.secId === 'exempt');
	assert.ok(exEn && exEn.opt.editable === true && !exEn.opt.modalonly, '豁免 enabled 行内可编辑');
	for (const name of [ 'l4', 'family', 'dir', 'src', 'dst', 'sport', 'dport', 'note' ]) {
		const hit = opts.find(o => o.name === name && o.opt.secId === 'exempt');
		assert.ok(hit && !hit.opt.editable && !hit.opt.modalonly, '豁免 ' + name + ' 只读列');
	}
	const l4opt = opts.find(o => o.name === 'l4' && o.opt.secId === 'exempt').opt;
	const ctx = { cfgvalue: () => 'udp', default: 'any' };
	assert.equal(l4opt.textvalue.call(ctx, 'r1'), 'UDP', 'L4 只读列显示可读标签');
	const sportOpt = opts.find(o => o.name === 'sport' && o.opt.secId === 'exempt').opt;
	assert.equal(sportOpt.textvalue.call({ cfgvalue: () => [] }, 'r1'), 'any', '空列表（默认任意）显示 any');
	assert.equal(sportOpt.textvalue.call({ cfgvalue: () => [ '53', '1024-65535' ] }, 'r1'), '53, 1024-65535', '列表拼接');
}
/* 监听接口：新增 # 序号列 + 行内可勾的启用列，其余（接口/模式/备注）只读 */
{
	const ifaceEn = opts.find(o => o.name === 'enabled' && o.opt.secId === 'interface');
	assert.ok(ifaceEn && ifaceEn.opt.editable === true && !ifaceEn.opt.modalonly, '监听接口 enabled 行内可编辑');
	assert.equal(ifaceEn.opt.default, '1');
	for (const name of [ 'name', 'mode', 'note' ]) {
		const hit = opts.find(o => o.name === name && o.opt.secId === 'interface');
		assert.ok(hit && !hit.opt.editable && !hit.opt.modalonly, '监听接口 ' + name + ' 只读');
	}
	assert.ok(seqOpts.some(o => o.opt.secId === 'interface'), '监听接口有 # 序号列');
}

/* 模板池只读列：内容/文件按类型显示 -（不适用） */
{
	const valOpt = opts.find(o => o.name === 'value' && o.opt.secId === 'tcp_payload').opt;
	const fileOpt = opts.find(o => o.name === 'file' && o.opt.secId === 'tcp_payload').opt;
	const ctx = (type, v) => ({ cfgvalue: () => v });
	const mk = (fn, type, v) => { const oldGet = uciStub.get; uciStub.get = (c, s, o) => (o === 'type' ? type : undefined); try { return fn.call(ctx(type, v), 't1'); } finally { uciStub.get = oldGet; } };
	assert.equal(mk(valOpt.textvalue, 'http', 'www.example.com'), 'www.example.com', 'http 显示内容');
	assert.equal(mk(valOpt.textvalue, 'custom', 'ignored'), '-', 'custom 时内容显示 -');
	assert.equal(mk(valOpt.textvalue, 'http', undefined), 'none', '内容缺失显示 none');
	assert.equal(mk(fileOpt.textvalue, 'custom', 'foo.bin'), 'foo.bin', 'custom 显示文件');
	assert.equal(mk(fileOpt.textvalue, 'sip', 'foo.bin'), '-', '非 custom 时文件显示 -');
	assert.equal(mk(fileOpt.textvalue, 'custom', undefined), 'none', '文件缺失显示 none');
}

/* 模板池：与监听接口一致的只读列（# / 启用 / 类型 / 内容 / 文件 / 备注），非 editable 非 modalonly */
for (const secId of [ 'tcp_payload', 'udp_payload' ]) {
	for (const name of [ 'type', 'value', 'file', 'note' ]) {
		const hit = opts.filter(o => o.name === name && o.opt.secId === secId);
		assert.ok(hit.length === 1, secId + '.' + name + ' 存在');
		assert.ok(!hit[0].opt.modalonly && !hit[0].opt.editable, secId + '.' + name + ' 是只读列（改值走编辑按钮）');
	}
	const en = opts.find(o => o.name === 'enabled' && o.opt.secId === secId);
	assert.ok(en && en.opt.editable === true && !en.opt.modalonly, secId + '.enabled 行内可编辑');
}
/* 设置项说明文字（R2b.4 / R4.4）：模板池 / 豁免规则 / 监听接口的选项都要有 description */
for (const name of [ 'name', 'mode', 'type', 'value', 'file', 'l4', 'family', 'dir', 'src', 'dst', 'sport', 'dport' ]) {
	const hit = opts.filter(o => o.name === name);
	assert.ok(hit.length > 0 && hit.every(o => typeof o.opt.description === 'string' && o.opt.description.length > 0),
		'选项 ' + name + ' 缺少说明文字');
}
for (const o of opts.filter(o => o.name === 'note' || o.name === 'enabled'))
	assert.ok(typeof o.opt.description === 'string' && o.opt.description.length > 0, o.name + ' 缺少说明文字');

/* 保存重渲染前重读 get（内置豁免随 daemon 现状更新） */
assert.ok(/return callGet\(\)\.then\(function\(g\)[\s\S]*?statusGet = g/.test(SRC), 'renderContents 包装里要重读 get');
assert.ok(/buildBuiltinSection\(statusGet\.builtin\)/.test(SRC), '内置豁免表用最新的 get 数据');
assert.ok(SRC.includes('table cbi-section-table'), '内置豁免表用全宽 cbi-section-table');
assert.equal((SRC.match(/buildDetailsBlock\(/g) || []).length, 4, '三个折叠块都走 buildDetailsBlock（定义 1 + 调用 3）');
{
	const fnSrc = SRC.match(/function buildDetailsBlock[\s\S]*?\n\}\n/)[0];
	const bdb = new Function('E', fnSrc + '\nreturn buildDetailsBlock;')(E);
	const sEl = E('summary', {}, [ 'File list (0)' ]);
	const blk = bdb(sEl, E('div'));
	assert.equal(blk.children[0].children[0], sEl, '传入 summary 节点时直接使用，不再套一层 summary');
	const blk2 = bdb('Last 60 lines', E('pre'));
	assert.equal(blk2.children[0].children[0].textContent, 'Last 60 lines', '传字符串时生成 summary');
}

/* addSeqOption：按当前 section 顺序实时算序号 */
{
	const fnSrc = SRC.match(/function addSeqOption[\s\S]*?\n\}\n/)[0];
	const fakeSec = {
		option(kind, name, title) { return (this.o = { kind, name, title }); },
		cfgsections() { return [ 'r_b', 'r_a', 'r_c' ]; }
	};
	const addSeq = new Function('form', '_', fnSrc + '\nreturn addSeqOption;')({ DummyValue: 'DummyValue' }, s => s);
	const seqOpt = addSeq(fakeSec);
	const ctx = { section: fakeSec };
	assert.equal(seqOpt.kind, 'DummyValue');
	assert.equal(seqOpt.textvalue.call(ctx, 'r_a'), '2', '序号随 cfgsections 顺序计算');
	assert.equal(seqOpt.textvalue.call(ctx, 'r_c'), '3');
	assert.equal(seqOpt.textvalue.call(ctx, 'gone'), '');
	assert.ok(seqOpt.parse() instanceof Promise, 'parse 为 no-op Promise，不写 uci');
}

/* ---- 页签与标准保存链路 ---- */
const tb = node.querySelector('.cbi-map-tabbed');
assert.ok(tb, '原生 Map.tabbed 生成 cbi-map-tabbed 容器');
const tabs = tb.children.map(c => c.getAttribute('data-tab'));
assert.deepEqual(tabs, [ 'service', 'interface', 'tcp', 'udp', 'exemptions', 'injection', 'runtime' ], '原生 7 个页签（模板池/豁免规则已用 SectionValue 原生归属）: ' + tabs.join(','));
const menuEl = node.querySelector('.cbi-tabmenu');
assert.equal(menuEl.children.length, tabs.length, 'tabmenu 页签项与原生 pane 数量一致');
assert.ok(!tabs.includes('tcp_payload') && !tabs.includes('udp_payload') && !tabs.includes('exempt'), '不再产生子 section 的独立页签');
const tcpPane = tb.children.find(c => c.getAttribute('data-tab') === 'tcp');
const udpPane = tb.children.find(c => c.getAttribute('data-tab') === 'udp');
const exPane = tb.children.find(c => c.getAttribute('data-tab') === 'exemptions');
assert.equal(tcpPane.children.length, 1, 'TCP 页签只有一个原生顶层 pane 节点');
assert.equal(udpPane.children.length, 1, 'UDP 页签只有一个原生顶层 pane 节点');
assert.equal(exPane.children[0]._inst && exPane.children[0]._inst.id, 'exemptions', '豁免页签顶层 section 为 exemptions');
assert.ok(!/mergeMap|currentTab|data-tab-active/.test(SRC), 'decorate 不再手工合并 pane/恢复 active tab');
const exSecs = calls.sections.filter(s => s.id === 'exemptions' || s.id === 'exempt');
assert.equal(exSecs[0].title, 'Exemptions', '豁免页签标题保持 Exemptions');
assert.equal(exSecs[1].title, 'Exemption rules', '规则表 section 标题为 Exemption rules（与总开关分成两块）');
assert.ok(!exSecs[1].sec.hidetitle, '规则表显示自己的 h3，与 TCP/UDP 一样分成两个区块');
const exRulesOpt = opts.find(o => o.name === '__exempt_rules__');
assert.equal(exRulesOpt.opt.subsection, exSecs[1].sec, '规则表 GridSection 通过 SectionValue 原生嵌入 exemptions section');
const kids = node.children;
const iMenu = kids.findIndex(c => c.classList.contains('cbi-tabmenu'));
const iTab = kids.findIndex(c => c.classList.contains('cbi-map-tabbed'));
const iStatus = kids.indexOf(node.querySelector('.cbi-section'));
assert.ok(iMenu >= 0 && iTab === iMenu + 1, 'tabmenu 紧邻 cbi-map-tabbed（ui.tabs 靠 nextElementSibling 找 pane 容器）');
assert.ok(iStatus >= 0 && iStatus < iMenu, '状态块在 tabmenu 之前，不夹在 menu 与页签容器之间');
const exemptPane = tb.children.find(c => c.getAttribute('data-tab') === 'exemptions');
assert.ok(exemptPane && exemptPane.children.some(c => c.classList.contains('cbi-section')), '内置豁免块挂在 exemptions 页签');
assert.ok(exemptPane.children.length >= 2, 'exemptions 页签含规则表 + 内置豁免只读块');
assert.ok(node.querySelector('.cbi-section'), '状态块挂在 map 根下');
assert.equal(typeof view.map.renderContents, 'function', 'renderContents 存在');
assert.equal(view.map.__ffWrapped, true, '只接管一次 Map.renderContents');
assert.equal(typeof view.handleSave, 'undefined', '不再有自定义 handleSave');
assert.equal(pollStub.calls, 1, '状态轮询注册一次');
assert.equal(pollStub.interval, 5, '轮询间隔 5 秒');

/* ---- setPayloadFiles：上传/删除/重命名后刷新内部候选与 ListValue keylist ---- */
{
	const src = SRC.match(/function setPayloadFiles[\s\S]*?\n\}\n/)[0];
	const files2 = { tcp: [ 'old.bin' ], udp: [] };
	const opts2 = {
		tcp: { keylist: [ 'old.bin' ], vallist: [ 'old.bin' ], value(k, v) { this.keylist.push(k); this.vallist.push(v); } },
		udp: { value(k, v) { (this.keylist ??= []).push(k); (this.vallist ??= []).push(v); } }
	};
	const setPayloadFiles = new Function('PAYLOAD_FILES', 'fileOptions',
		src + '\nreturn setPayloadFiles;')(files2, opts2);
	setPayloadFiles([ { proto: 'tcp', name: 'new.bin' }, { proto: 'tcp', name: 'cur.bin' }, { proto: 'udp', name: 'u.bin' } ]);
	assert.deepEqual(files2.tcp, [ 'new.bin', 'cur.bin' ], 'PAYLOAD_FILES 按协议更新');
	assert.deepEqual(files2.udp, [ 'u.bin' ]);
	assert.deepEqual(opts2.tcp.keylist, [ 'new.bin', 'cur.bin' ], 'ListValue 内部 keylist 原地重建');
	assert.deepEqual(opts2.tcp.vallist, [ 'new.bin', 'cur.bin' ]);
	assert.deepEqual(opts2.udp.keylist, [ 'u.bin' ]);
}

/* ---- buildStatus：去掉开机启动，运行中绿/已停止红/配置错误红 ---- */
{
	const fnSrc = SRC.match(/function truthy[\s\S]*?\n\}\n/)[0] + SRC.match(/function buildDetailsBlock[\s\S]*?\n\}\n/)[0] + SRC.match(/function buildStatus[\s\S]*?\n\}\n/)[0];
	const buildStatus = new Function('E', '_', fnSrc + '\nreturn buildStatus;')(E, s => s);
	const stEl = el => el.children[1].children[0].children[0];  // div.cbi-section > div.cbi-section-node > p > strong
	let s1 = buildStatus({ service: {} }, { running: true, config_ok: true, counters: {} });
	assert.equal(stEl(s1).textContent, 'Running', '运行中');
	assert.ok(String(stEl(s1).attrs.class || '').includes('fakeflow-state-ok'), '运行中用语义 class 表示绿色状态');
	assert.equal(s1.children[1].children[0].children.length, 1, '状态行只剩状态文字（不再有开机启动）');
	let s2 = buildStatus({ service: {} }, { running: false, config_ok: true, counters: {} });
	assert.equal(stEl(s2).textContent, 'Stopped', '已停止');
	assert.ok(String(stEl(s2).attrs.class || '').includes('fakeflow-state-error'), '已停止用语义 class 表示红色状态');
	let s4 = buildStatus({ service: {} }, { running: true, config_ok: true, counters: { fake_submit_ok: 12, tcp_synack_eligible: 3, udp_early_seen: 7, builder_failed: 1 } });
	const ths = s4.children[1].children[1].children[0].children;
	assert.deepEqual(ths.map(th => th.children[0].textContent), [ '12', '3', '7', '1' ], '四个监测卡片分别映射 fake_submit_ok/tcp_synack_eligible/udp_early_seen/builder_failed');
	let s3 = buildStatus({ service: {} }, { running: true, config_ok: false, counters: {} });
	assert.equal(stEl(s3).textContent, 'Configuration error', '配置存在错误');
	assert.ok(String(stEl(s3).attrs.class || '').includes('fakeflow-state-error'), '配置错误用语义 class 且优先于运行中');
}

/* ---- cidrValidator：family 取当前表单下拉值，而不是 uci 里已保存的旧值 ---- */
{
	const fnSrc = SRC.match(/function cidrValidator[\s\S]*?\n\}\n/);
	assert.ok(fnSrc, 'view 里能找到 cidrValidator');
	const cfgMod = new Function('baseclass', '_', CFG)({ extend: x => x }, s => s);
	const staleUci = { get: () => 'ipv6' };   /* 存量的旧值：如果被误用，下面 ipv4 表单用例会判错 */
	const validator = new Function('cfg', 'uci', 'UCI_CFG', fnSrc[0] + '\nreturn cidrValidator;')(cfgMod, staleUci, 'fakeflow');
	const form4 = { section: { formvalue: (sid, name) => name === 'family' ? 'ipv4' : undefined } };
	assert.notEqual(validator.call(form4, 'cfg1', '2001:db8::/32'), true, '表单 family=ipv4 时 IPv6 地址被拒');
	assert.equal(validator.call(form4, 'cfg1', '10.0.0.0/8'), true, '表单 family=ipv4 时 IPv4 地址通过');
	assert.equal(validator.call(form4, 'cfg1', ''), true, '空值（任意）必须通过，否则新建规则保存被拦');
	assert.equal(validator.call(form4, 'cfg1', undefined), true, '空值（无参）必须通过');
	const form6 = { section: { formvalue: () => 'ipv6' } };
	assert.equal(validator.call(form6, 'cfg1', '2001:db8::/32'), true, '表单 family=ipv6 时 IPv6 地址通过');
	assert.notEqual(validator.call(form6, 'cfg1', '10.0.0.0/8'), true, '表单 family=ipv6 时 IPv4 地址被拒');
	const noForm = { section: { formvalue: () => null } };
	assert.notEqual(validator.call(noForm, 'cfg1', '10.0.0.0/8'), true, '表单值取不到时回落到 uci 存量（ipv6）');
	assert.equal(validator.call(undefined, 'cfg1', '10.0.0.0/8'), validator.call(noForm, 'cfg1', '10.0.0.0/8'), '没有 this.section 时同样回落 uci');
	const portSrc = SRC.match(/function portValidator[\s\S]*?\n\}\n/)[0];
	const pv = new Function('cfg', '_', portSrc + '\nreturn portValidator;')(cfgMod, s => s);
	assert.equal(pv('cfg1', ''), true, '端口空值（任意）必须通过');
	assert.equal(pv('cfg1', '53'), true, '端口 53 通过');
	assert.notEqual(pv('cfg1', '70000'), true, '越界端口被拒');
}

/* ---- 前端上限校验 helper：note 96 字节 / 单字段最多 8 值 / 空文件 ---- */
{
	const bStart = SRC.indexOf('function byteLength');
	const bEnd = SRC.indexOf('/* DynamicList 单字段', bStart);
	assert.ok(bStart > 0 && bEnd > bStart, '找到 byteLength/noteValidator');
	const noteValidator = new Function('_', SRC.slice(bStart, bEnd) + '\nreturn noteValidator;')(s => 'ERR');
	assert.equal(noteValidator('s', ''), true, '空备注通过');
	assert.equal(noteValidator('s', 'a'.repeat(96)), true, '96 ASCII 字节通过');
	assert.equal(noteValidator('s', 'a'.repeat(97)), 'ERR', '97 字节被拒');
	assert.equal(noteValidator('s', '中'.repeat(32)), true, '32 个中文=96 字节通过');
	assert.equal(noteValidator('s', '中'.repeat(33)), 'ERR', '33 个中文=99 字节被拒');

	const lStart = SRC.indexOf('function listLimitValidator');
	const lEnd = SRC.indexOf('/* GridSection 行数上限', lStart);
	assert.ok(lStart > 0 && lEnd > lStart, '找到 listLimitValidator');
	const listLimitValidator = new Function('_', SRC.slice(lStart, lEnd) + '\nreturn listLimitValidator;')(s => s);
	let cur = [ '1', '2' ];
	const ctx = { option: 'src', section: { formvalue: () => cur } };
	const lv = listLimitValidator(() => true, 8, 'MAX');
	assert.equal(lv.call(ctx, 's', '3'), true, '未满 8 值通过');
	cur = [ '1', '2', '3', '4', '5', '6', '7', '8' ];
	assert.equal(lv.call(ctx, 's', '9'), 'MAX', '第 9 个值被拒');
	assert.equal(lv.call(ctx, 's', '8'), true, '校验已在列表中的值不误拒');
	assert.ok(SRC.includes('f.size < 1'), '上传 0 字节文件在前端拦截');

	const pStart = SRC.indexOf('function payloadValueValidator');
	const pEnd = SRC.indexOf('/* 备注上限', pStart);
	assert.ok(pStart > 0 && pEnd > pStart, '找到 payloadValueValidator');
	const payloadValueValidator = new Function('_', 'uci', SRC.slice(pStart, pEnd) + '\nreturn payloadValueValidator;')(s => s, { get: () => undefined });
	const pctx = { section: { formvalue: () => 'sip' } };
	assert.equal(payloadValueValidator.call(pctx, 's', 'ddd'), 'SIP URI must start with sip:', 'SIP 值缺少 sip: 前缀被前端拦截');
	assert.equal(payloadValueValidator.call(pctx, 's', 'sip:ddd@example.com'), true, '合法 SIP URI 通过');
	pctx.section.formvalue = () => 'http';
	assert.equal(payloadValueValidator.call(pctx, 's', 'a b'), 'Content must be printable ASCII without spaces.', '含空格内容被拦截');
	pctx.section.formvalue = () => 'custom';
	assert.equal(payloadValueValidator.call(pctx, 's', 'ddd'), true, 'custom 模板不校验内容字段');
}

/* load(): 文件列表只发一次 RPC（proto='' 取全部），不再分 tcp/udp 两次 */
rpcLog.length = 0;
await view.load();
const fileCalls = rpcLog.filter(c => c[0] === 'files');
assert.equal(fileCalls.length, 1, 'load 只调一次 files');
assert.deepEqual(fileCalls[0].slice(1), [ '' ], 'files 传空 proto 取全部');

const stBefore = node.querySelector('.cbi-section');
assert.ok(stBefore, '有状态块');
await pollStub.fn();
const stAfter = node.querySelector('.cbi-section');
assert.notEqual(stAfter, stBefore, '轮询后状态块被原地替换');
assert.equal(stAfter.parent, node, '替换后的状态块仍挂在 map 根下');
assert.equal(pollStub.calls, 1, '再次刷新不重复注册轮询');
console.log('PASS: 原生 CBI 视图在桩下完成 render + 原生页签（' + types.length + ' sections / ' + opts.length + ' options），load 合并与状态轮询通过');
})().catch(e => { console.error(e); process.exit(1); });
