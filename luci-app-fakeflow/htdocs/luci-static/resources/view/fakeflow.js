'use strict';
'require view';
'require form';
'require uci';
'require rpc';
'require ui';
'require poll';
'require tools.widgets as widgets';
'require fakeflow.config as cfg';

/*
 * FakeFlow 页面（原生 CBI 写法，与 luci-app-fakehttp 同一套控件与排版）：
 *   - form.Map + NamedSection / GridSection，仅加载 view/fakeflow.css（轻量样式，不改主题骨架）；
 *   - 设置项 = form.Flag / form.ListValue / form.Value，说明走 option.description；
 *   - 列表 = form.GridSection（增删 + 拖动排序），多值 = form.DynamicList；
 *   - 状态监测 / 内置豁免 / 日志 / 载荷上传 用原生 cbi-section + table.table 组装；
 *   - 保存走 OpenWrt 标准 uci 保存/保存并应用（页面只读 uci.load + 默认保存动作）。
 */

var callGet = rpc.declare({ object: 'luci.fakeflow', method: 'get', expect: { '': {} } });
var callStatus = rpc.declare({ object: 'luci.fakeflow', method: 'status', expect: { '': {} } });
var callLogs = rpc.declare({ object: 'luci.fakeflow', method: 'logs', params: [ 'lines' ], expect: { '': {} } });
var callUpload = rpc.declare({ object: 'luci.fakeflow', method: 'upload', params: [ 'proto', 'filename', 'data' ], expect: { '': {} } });
var callFiles = rpc.declare({ object: 'luci.fakeflow', method: 'files', params: [ 'proto' ], expect: { '': {} } });
var callFileDelete = rpc.declare({ object: 'luci.fakeflow', method: 'file_delete', params: [ 'proto', 'name' ], expect: { '': {} } });
var callFileRename = rpc.declare({ object: 'luci.fakeflow', method: 'file_rename', params: [ 'proto', 'old', 'new' ], expect: { '': {} } });

var UCI_CFG = 'fakeflow';

/* 已上传载荷文件（按协议），load() 时填充，供模板下拉使用 */
var PAYLOAD_FILES = { tcp: [], udp: [] };

/* 两个模板池各自的 file 下拉选项实例（ListValue），文件清单变化时更新其候选 */
var fileOptions = { tcp: null, udp: null };

/* 状态块当前节点与最近一次 get 数据：状态轮询直接替换它，不再靠 DOM 选择器找 */
var statusNode = null;
var statusGet = {};
var statusPollFn = null;


/* ---------- 通用小工具 ---------- */

/* rpcd 的 status 用 1/0，get 用 true/false，判断要为两者都留口 */
function truthy(v) {
	return v === true || v === 1 || v === '1';
}

/* ---------- 状态监测（原生 cbi-section） ---------- */

/* 四个可折叠只读块（计数器 / 内置豁免 / 载荷文件 / 运行日志）共用的结构：
   cbi-section-node > cbi-value > details，summary 的对齐与上下间距交给主题，
   内容（表格/pre）在 cbi-value 内容区内全宽，不贴边。 */
function buildDetailsBlock(summaryText, content) {
	/* summaryText 可以是字符串，也可以是调用方已经建好的 <summary> 节点（载荷文件列表要更新计数） */
	var sumEl = (summaryText && summaryText.nodeType === 1)
		? summaryText
		: E('summary', {}, [ summaryText ]);
	return E('div', { 'class': 'cbi-value' }, [
		E('details', { 'class': 'fakeflow-details' }, [
			sumEl,
			content
		])
	]);
}

function buildStatus(get, st) {
	var service = (get && get.service) || {};
	var counters = (st && st.counters) || {};
	var running = st ? truthy(st.running) : truthy(service.running);
	/* 优先级：配置校验失败 > 运行状态；运行中绿色、停止/配置错误红色 */
	var stateEl;
	if (st && st.config_ok === false) {
		var errText = (st.config_error || '').trim();
		stateEl = E('strong', { 'class': 'fakeflow-state fakeflow-state-error' }, [
			_('Configuration error'),
			errText ? ': ' + errText : ''
		]);
	}
	else if (running)
		stateEl = E('strong', { 'class': 'fakeflow-state fakeflow-state-ok' }, [ _('Running') ]);
	else
		stateEl = E('strong', { 'class': 'fakeflow-state fakeflow-state-error' }, [ _('Stopped') ]);

	var state = E('p', {}, [ stateEl ]);

	var cards = [
		[ 'fake_submit_ok', _('fake packets submitted') ],
		[ 'tcp_synack_eligible', _('TCP handshakes injectable') ],
		[ 'udp_early_seen', _('UDP initial packets') ],
		[ 'builder_failed', _('fake build failures') ]
	];
	var grid = E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr' }, cards.map(function(c) {
			var v = counters[c[0]];
			return E('th', { 'class': 'th' }, [
				E('strong', {}, [ v === undefined || v === null ? '—' : String(v) ]),
				E('br'),
				E('small', {}, [ c[1] ])
			]);
		}))
	]);

	return E('div', { 'class': 'cbi-section' }, [
		E('h3', {}, [ _('Status') ]),
		E('div', { 'class': 'cbi-section-node' }, [
			state,
			grid
		])
	]);
}

/* ---------- 内置豁免表（数据来自 rpcd get.builtin） ---------- */

function buildBuiltinTable(list) {
	if (!Array.isArray(list))
		return E('div', { 'class': 'cbi-section-descr' }, [ _('Unable to read built-in exemptions.') ]);

	var head = E('tr', { 'class': 'tr cbi-section-table-titles' }, [
		E('th', { 'class': 'th', 'width': '40' }, [ '#' ]),
		E('th', { 'class': 'th', 'width': '90' }, [ _('Layer') ]),
		E('th', { 'class': 'th' }, [ _('Condition') ]),
		E('th', { 'class': 'th', 'width': '240' }, [ _('Description') ])
	]);
	var body = E('tbody', { 'class': 'tbody cbi-section-tbody' });
	list.forEach(function(it, i) {
		body.appendChild(E('tr', { 'class': 'tr cbi-section-table-row' }, [
			E('td', { 'class': 'td' }, [ String(i + 1) ]),
			E('td', { 'class': 'td' }, [ _(it.layer || '') ]),
			E('td', { 'class': 'td' }, [ _(it.condition || '') ]),
			E('td', { 'class': 'td' }, [ _(it.description || '') ])
		]));
	});
	/* 用 cbi-section-table 全套 class（主题给它 width:100% 和表格样式），否则 .table 只有内容宽、右侧留白 */
	return E('table', { 'class': 'table cbi-section-table' }, [
		E('thead', { 'class': 'thead cbi-section-thead' }, [ head ]),
		body
	]);
}

/* ---------- 内置豁免 / 上传 / 日志（原生 section 节点） ---------- */


/* 内置豁免：独立成块、默认折叠，交给页签把它排到自定义规则之后 */
function buildBuiltinSection(list) {
	return E('div', { 'class': 'cbi-section' }, [
		E('h3', {}, [ _('Built-in exemptions') ]),
		E('div', { 'class': 'cbi-section-node' }, [
			buildDetailsBlock(_('Built-in exemptions (read-only)'), buildBuiltinTable(list))
		])
	]);
}


/* ---------- 载荷文件管理：列表 / 上传 / 重命名 / 删除（被模板引用的不可删） ---------- */

function formatSize(n) {
	if (n == null) return '—';
	if (n < 1024) return n + ' B';
	return (n / 1024).toFixed(1) + ' KB';
}

/* rpcd files 返回的清单 → PAYLOAD_FILES、ListValue 的 keylist/vallist（原地改，弹窗克隆共享同一数组） */
function setPayloadFiles(files) {
	var names = { tcp: [], udp: [] };
	(files || []).forEach(function(f) {
		if (names[f.proto])
			names[f.proto].push(f.name);
	});
	['tcp', 'udp'].forEach(function(proto) {
		PAYLOAD_FILES[proto] = names[proto].slice();
		var o = fileOptions[proto];
		if (!o)
			return;
		if (!Array.isArray(o.keylist))
			o.keylist = [];
		if (!Array.isArray(o.vallist))
			o.vallist = [];
		o.keylist.length = 0;
		o.vallist.length = 0;
		names[proto].forEach(function(n) { o.value(n, n); });
	});
}

/* 统一的提示条 */
function notify(msg, level) {
	ui.addNotification(null, E('p', {}, [ msg ]), level);
}

/* rpcd 返回英文 msgid + 参数，由 PO 翻译成当前语言 */
function serverMsg(res, fallback) {
	if (!res || !res.message)
		return fallback || '';
	var msg = _(res.message);
	var args = res.message_args;
	if (Array.isArray(args) && args.length && typeof msg.format === 'function') {
		try { return msg.format.apply(msg, args); } catch (e) { return msg; }
	}
	return msg;
}

/* LuCI 原生模态确认（替代浏览器 confirm） */
function modalConfirm(title, message, okLabel, styleClass, onOk) {
	ui.showModal(title, [
		E('p', {}, [ message ]),
		E('div', { 'class': 'right' }, [
			E('button', { 'class': 'btn cbi-button', 'click': ui.hideModal }, [ _('Cancel') ]),
			' ',
			E('button', { 'class': 'btn cbi-button ' + styleClass, 'click': function() { ui.hideModal(); onOk(); } }, [ okLabel ])
		])
	]);
}

/* LuCI 原生模态重命名（替代浏览器 prompt） */
function modalRename(current, onOk) {
	var inp = E('input', { 'type': 'text', 'class': 'cbi-input-text', 'value': current });
	ui.showModal(_('Rename to'), [
		E('div', { 'class': 'cbi-value' }, [
			E('label', { 'class': 'cbi-value-title' }, [ _('New name') ]),
			E('div', { 'class': 'cbi-value-field' }, [ inp ])
		]),
		E('div', { 'class': 'right' }, [
			E('button', { 'class': 'btn cbi-button', 'click': ui.hideModal }, [ _('Cancel') ]),
			' ',
			E('button', { 'class': 'btn cbi-button cbi-button-positive important', 'click': function() {
				var nn = (inp.value || '').trim();
				ui.hideModal();
				if (!nn || nn === current) return;
				onOk(nn);
			} }, [ _('Rename') ])
		])
	]);
}

/* 豁免规则校验：family 取当前表单里的下拉值（CBI 只在保存时才写 uci，读 uci 拿到的是保存前的旧值，
   新建规则时还是 null）；取不到再回落 uci 存量，最后按 any 处理 */
function cidrValidator(section_id, value) {
	/* DynamicList 空值 = 任意：控件初始校验会对空值也调 validator，必须放行 */
	if (value === undefined || value === null || String(value).trim() === '')
		return true;
	var family = null;
	if (this && this.section && typeof this.section.formvalue === 'function')
		family = this.section.formvalue(section_id, 'family');
	if (!family)
		family = uci.get(UCI_CFG, section_id, 'family') || 'any';
	var err = cfg.cidrError(value, family);
	return err ? err : true;
}

function portValidator(section_id, value) {
	if (value === undefined || value === null || String(value).trim() === '')
		return true;
	var err = cfg.portError(value);
	return err ? err : true;
}

function payloadValueValidator(section_id, value) {
	if (value === undefined || value === null || value === '')
		return true;
	var type = null;
	try { type = this.section.formvalue(section_id, 'type'); } catch (e) {}
	if (type == null)
		type = uci.get(UCI_CFG, section_id, 'type');
	if (type === 'custom')
		return true;
	var s = String(value);
	if (type === 'sip' && s.indexOf('sip:') !== 0)
		return _('SIP URI must start with sip:');
	if (s.length > 254)
		return _('Content must be at most 254 characters.');
	if (/[^\x21-\x7e]/.test(s))
		return _('Content must be printable ASCII without spaces.');
	return true;
}

/* 备注上限：daemon 的 FF_NOTE_LEN=96 是字节数（UTF-8），不是字符数 */
function byteLength(value) {
	var s = String(value);
	if (typeof TextEncoder !== 'undefined')
		return new TextEncoder().encode(s).length;
	return unescape(encodeURIComponent(s)).length;
}

function noteValidator(section_id, value) {
	if (value === undefined || value === null || value === '')
		return true;
	return byteLength(value) > 96 ? _('Note must be at most 96 bytes.') : true;
}

/* DynamicList 单字段最多 max 个值：validator 按单个候选值回调，
   formvalue 取当前已有列表，再判断“现有 + 新值”是否超限 */
function listLimitValidator(inner, max, message) {
	return function(section_id, value) {
		var r = inner ? inner.call(this, section_id, value) : true;
		if (r !== true)
			return r;
		if (value === undefined || value === null || String(value).trim() === '')
			return true;
		var cur = [];
		try {
			cur = this.section.formvalue(section_id, this.option);
		} catch (e) {}
		if (cur == null)
			cur = [];
		if (!Array.isArray(cur))
			cur = [ cur ];
		var exists = cur.some(function(v) { return String(v) === String(value); });
		if (cur.length + (exists ? 0 : 1) > max)
			return message;
		return true;
	};
}

/* GridSection 行数上限：在 handleAdd（点「添加」时）就拦住，不产生第 max+1 条 */
function limitAdd(s, max, message) {
	var orig = s.handleAdd;
	s.handleAdd = function(ev, name) {
		if (this.cfgsections().length >= max) {
			notify(message, 'warning');
			if (ev && ev.preventDefault)
				ev.preventDefault();
			return Promise.resolve();
		}
		return orig ? orig.apply(this, arguments) : Promise.resolve();
	};
}

/* 列表序号列（#）：按当前 section 顺序实时算出，调序/增删后重渲染自动重算；不参与保存 */
function addSeqOption(s) {
	var o = s.option(form.DummyValue, '_seq', '#');
	o.editable = false;
	var seqText = function(section_id) {
		var list = this.section.cfgsections();
		var i = list.indexOf(section_id);
		return i < 0 ? '' : String(i + 1);
	};
	o.textvalue = seqText;
	/* 编辑弹窗（NamedSection）也会渲染不可编辑选项：DummyValue.renderWidget 取的是
	   cfgvalue，不覆盖会输出 null（页面上显示 "# null"） */
	o.cfgvalue = seqText;
	o.parse = function() { return Promise.resolve(); };
	/* 弹窗（NamedSection）走 opt.render()：直接返回空节点，不在编辑弹窗显示 # 行；
	   表格行内是 renderTextValue → textvalue，不经过这里 */
	o.render = function() { return Promise.resolve(E([])); };
	return o;
}

/* TCP / UDP 两个模板池：通过 SectionValue 嵌入 TCP/UDP 页签（一个页签一个 section，
   不再靠 decorate 手工挪 pane） */
function addPayloadGrid(parent, opts) {
	var s, sv;
	if (parent && typeof parent.option === 'function') {
		sv = parent.option(form.SectionValue, '__' + opts.stype + '__', form.GridSection, opts.stype, opts.title);
		s = sv.subsection;
	} else {
		s = parent.section(form.GridSection, opts.stype, opts.title);
	}
	s.addremove = true;
	s.sortable = true;
	s.anonymous = true;
	s.nodescriptions = true;
	s.modaltitle = opts.modaltitle;
	addSeqOption(s);
	limitAdd(s, 8, _('At most 8 payload templates per protocol.'));
	/* 与「监听接口」表一致的只读列表：字段都显示成文本列，修改必须点「编辑」进入弹窗；
	   GridSection 对非 editable 选项走 renderTextValue → textvalue（Flag/Value/ListValue 都有默认实现） */
	var o = s.option(form.Flag, 'enabled', _('Enabled'));
	o.default = '1';
	o.editable = true;   /* 启用列保留行内勾选，其余列只读 */
	o.rmempty = false;
	o.description = _('Disabled entries stay in the list but are skipped when rotating templates.');
	var typeLabels = {};
	o = s.option(form.ListValue, 'type', _('Type'));
	opts.types.forEach(function(t) { typeLabels[t[0]] = t[1]; o.value(t[0], t[1]); });
	o.default = opts.types[0][0];
	o.rmempty = false;
	o.textvalue = function(section_id) {
		var v = this.cfgvalue(section_id);
		if (v == null)
			v = this.default;
		return (typeLabels[v] != null) ? typeLabels[v] : v;
	};
	o.description = (opts.pool === 'tcp')
		? _('Payload type: HTTP/TLS fake domain or a custom uploaded file.')
		: _('Payload type: SIP URI or a custom uploaded file.');
	o = s.option(form.Value, 'value', _('Content'));
	o.validate = payloadValueValidator;
	o.rmempty = false;
	o.placeholder = opts.placeholder;
	o.depends({ type: 'custom', '!reverse': true });   /* LuCI 的否定写法 */
	/* 只读列：类型=custom 时内容项不适用，显示 -（而不是 none） */
	o.textvalue = function(section_id) {
		if (uci.get(UCI_CFG, section_id, 'type') === 'custom')
			return '-';
		var v = this.cfgvalue(section_id);
		return (v == null || v === '') ? 'none' : String(v);
	};
	o.description = (opts.pool === 'tcp')
		? _('Fake domain for HTTP/TLS payloads (HTTP Host / TLS SNI); ignored for custom files.')
		: _('SIP URI for SIP payloads, e.g. sip:user@example.com; ignored for custom files.');
	o = s.option(form.ListValue, 'file', _('File'));
	o.rmempty = false;
	o.depends('type', 'custom');
	/* 只读列：类型不是 custom 时文件项不适用，显示 -（而不是 none） */
	o.textvalue = function(section_id) {
		if (uci.get(UCI_CFG, section_id, 'type') !== 'custom')
			return '-';
		var v = this.cfgvalue(section_id);
		return (v == null || v === '') ? 'none' : String(v);
	};
	o.description = _('Uploaded file under /etc/fakeflow/payloads/<proto>/ used as raw payload.');
	fileOptions[opts.pool] = o;
	PAYLOAD_FILES[opts.pool].forEach(function(n) { o.value(n, n); });
	o = s.option(form.Value, 'note', _('Note'));
	o.validate = noteValidator;
	o.description = _('Free-form note shown only on this page and stored in the config.');
	return s;
}

function buildUploadSection(onConfigChanged) {
	var fileIn = E('input', { type: 'file' });
	var protoSel = E('select', { 'class': 'cbi-input-select' }, [
		E('option', { 'value': 'tcp' }, [ 'TCP' ]),
		E('option', { 'value': 'udp' }, [ 'UDP' ])
	]);
	var listBody = E('tbody', { 'class': 'tbody cbi-section-tbody' });
	var summary = E('summary', {}, [ _('File list') + ' (0)' ]);

	var table = E('table', { 'class': 'table cbi-section-table' }, [
		E('thead', { 'class': 'thead cbi-section-thead' }, [ E('tr', { 'class': 'tr cbi-section-table-titles' }, [
			E('th', { 'class': 'th', 'width': '90' }, [ _('Protocol') ]),
			E('th', { 'class': 'th' }, [ _('File') ]),
			E('th', { 'class': 'th fakeflow-num', 'width': '100' }, [ _('Size') ]),
			E('th', { 'class': 'th fakeflow-num', 'width': '160' }, [ _('Referenced by templates') ]),
			E('th', { 'class': 'th fakeflow-num', 'width': '190' }, [ _('Actions') ])
		]) ]),
		listBody
	]);

	function reload() {
		return callFiles('').then(function(res) {
			var files = (res && res.files) || [];
			setPayloadFiles(files);
			summary.textContent = _('File list') + ' (' + files.length + ')';
			while (listBody.firstChild)
				listBody.removeChild(listBody.firstChild);
			if (!files.length) {
				listBody.appendChild(E('tr', { 'class': 'tr cbi-section-table-row' }, [
					E('td', { 'class': 'td', 'colspan': '5' }, [ E('em', {}, [ _('(empty)') ]) ])
				]));
				return;
			}
			files.forEach(function(f) {
				var inUse = (f.refs || 0) > 0;

				var renameBtn = E('button', {
					'class': 'cbi-button',
					'click': function(ev) {
						ev.preventDefault();
						modalRename(f.name, function(nn) {
							callFileRename(f.proto, f.name, nn).then(function(r) {
								notify(serverMsg(r, _('Done.')), (r && r.ok) ? 'info' : 'danger');
								if (r && r.ok && typeof onConfigChanged === 'function')
									onConfigChanged();
								else
									reload();
							}).catch(function() {
								notify(_('Request failed.'), 'danger');
							});
						});
					}
				}, [ _('Rename') ]);

				var delBtn = E('button', {
					'class': 'cbi-button cbi-button-remove',
					'disabled': inUse ? '' : null,
					'title': inUse ? _('Still referenced by templates') : null,
					'click': function(ev) {
						ev.preventDefault();
						modalConfirm(_('Delete'), _('Delete %s?').format(f.proto + '/' + f.name), _('Delete'), 'cbi-button-negative important', function() {
							callFileDelete(f.proto, f.name).then(function(r) {
								notify(serverMsg(r, _('Done.')), (r && r.ok) ? 'info' : 'danger');
								reload();
							}).catch(function() {
								notify(_('Request failed.'), 'danger');
							});
						});
					}
				}, [ _('Delete') ]);

				listBody.appendChild(E('tr', { 'class': 'tr cbi-section-table-row' }, [
					E('td', { 'class': 'td' }, [ f.proto.toUpperCase() ]),
					E('td', { 'class': 'td' }, [ E('code', {}, [ f.name ]) ]),
					E('td', { 'class': 'td fakeflow-num' }, [ formatSize(f.size) ]),
					E('td', { 'class': 'td fakeflow-num' }, [ inUse ? String(f.refs) : '—' ]),
					E('td', { 'class': 'td fakeflow-num fakeflow-nowrap' }, [ renameBtn, ' ', delBtn ])
				]));
			});
		}).catch(function() {
			summary.textContent = _('File list') + ' (0)';
			while (listBody.firstChild)
				listBody.removeChild(listBody.firstChild);
			listBody.appendChild(E('tr', { 'class': 'tr cbi-section-table-row' }, [
				E('td', { 'class': 'td', 'colspan': '5' }, [ E('em', {}, [ _('Unable to read payload files.') ]) ])
			]));
		});
	}

	var uploadBtn = E('button', {
		'class': 'cbi-button cbi-button-action',
		'click': function(ev) {
			ev.preventDefault();
			var f = fileIn.files && fileIn.files[0];
			if (!f) { notify(_('Please choose a file first.'), 'warning'); return; }
			if (f.size < 1) { notify(_('Payload must not be empty.'), 'danger'); return; }
			if (f.size > 1200) { notify(_('Payload must be at most 1200 bytes.'), 'danger'); return; }
			var name = f.name;
			var proto = protoSel.value;
			var reader = new FileReader();
			reader.onload = function() {
				var data = String(reader.result).replace(/^data:[^,]*,/, '');
				callUpload(proto, name, data).then(function(res) {
					notify(serverMsg(res, _('Uploaded.')), (res && res.ok) ? 'info' : 'danger');
					if (!(res && res.ok)) return;
					fileIn.value = '';
					reload();
				}).catch(function() {
					notify(_('Upload failed.'), 'danger');
				});
			};
			reader.readAsDataURL(f);
		}
	}, [ _('Upload') ]);

	reload();

	return E('div', { 'class': 'cbi-section' }, [
		E('h3', {}, [ _('Payload files') ]),
		E('div', { 'class': 'cbi-section-node' }, [
			E('div', { 'class': 'cbi-section-descr' }, [
				_('Custom payload file, 1-1200 bytes, stored in /etc/fakeflow/payloads/<proto>/. Uploading the same filename overwrites it; files still referenced by a template cannot be deleted.')
			]),
			buildDetailsBlock(summary, table),
			E('div', { 'class': 'cbi-value fakeflow-upload-row' }, [
				E('label', { 'class': 'cbi-value-title' }, [ _('Upload file') ]),
				E('div', { 'class': 'cbi-value-field fakeflow-upload-controls' }, [ protoSel, fileIn, uploadBtn ])
			])
		])
	]);
}

function buildLogSection() {
	var pre = E('pre', { 'class': 'fakeflow-log' }, [ _('Loading…') ]);
	var node = E('div', { 'class': 'cbi-section' }, [
		E('h3', {}, [ _('Logs') ]),
		E('div', { 'class': 'cbi-section-node' }, [
			buildDetailsBlock(_('Last 60 lines'), pre)
		])
	]);
	return { node: node, pre: pre };
}

/* 数值输入：标准 form.Value 渲染的是 type=text；这里只把 input 的 type 改成 number
   （范围校验仍由 o.datatype = 'range(lo,hi)' 负责），恢复上下箭头微调 */
var NumberValue = form.Value.extend({
	renderWidget: function(section_id, option_index, cfgvalue) {
		var node = this.super('renderWidget', [ section_id, option_index, cfgvalue ]);
		if (node && node.nodeType === 1) {
			var inp = (node.tagName === 'INPUT') ? node : node.querySelector('input');
			if (inp) {
				inp.setAttribute('type', 'number');
				inp.setAttribute('inputmode', 'numeric');
				var m = /^range\((\d+),(\d+)\)$/.exec(this.datatype || '');
				if (m) { inp.setAttribute('min', m[1]); inp.setAttribute('max', m[2]); }
			}
		}
		return node;
	}
});

return view.extend({
	load: function() {
		return Promise.all([
			uci.load(UCI_CFG),
			callGet().catch(function() { return {}; }),
			callStatus().catch(function() { return {}; }),
			callFiles('').catch(function() { return { files: [] }; })
		]);
	},

	render: function(data) {
		statusGet = data[1] || {};
		var allFiles = (data[3] && data[3].files) || [];
		PAYLOAD_FILES.tcp = allFiles.filter(function(f) { return f.proto === 'tcp'; }).map(function(f) { return f.name; });
		PAYLOAD_FILES.udp = allFiles.filter(function(f) { return f.proto === 'udp'; }).map(function(f) { return f.name; });
		var st = data[2] || {};
		var m, s, o;

		m = new form.Map(UCI_CFG, _('FakeFlow'),
			_('Configure TCP / UDP disguised payload injection; click Save & Apply to take effect.'));
		/* 原生页签：m.tabbed 让 form.Map 按 section 类型自己建 .cbi-map-tabbed 并初始化页签组 */
		m.tabbed = true;
		this.map = m;

		/* ===== 服务 ===== */
		s = m.section(form.NamedSection, 'main', 'service', _('Service'));
		o = s.option(form.Flag, 'enabled', _('Enable service'));
		o.default = '0';
		o.rmempty = false;
		o.description = _('When off, the injection process is not running; forwarding is unaffected.');
		/* 运行模式排在「启用服务」之后，但 UCI 里存 globals 段
		   （daemon 按 section 类型 globals 读；ucisection 让读写都落到 globals） */
		o = s.option(form.ListValue, 'mode', _('Run mode'));
		o.value('both', _('IPv4+IPv6'));
		o.value('ipv4', _('IPv4 only'));
		o.value('ipv6', _('IPv6 only'));
		o.default = 'both';
		o.rmempty = false;
		o.ucisection = 'globals';
		o.description = _('With a single-family mode the other family is not processed at all.');

		/* ===== 监听接口 ===== */
		s = m.section(form.GridSection, 'interface', _('Listening interfaces'));
		s.addremove = true;
		s.sortable = true;
		s.anonymous = true;
		s.nodescriptions = true;
		addSeqOption(s);
		o = s.option(form.Flag, 'enabled', _('Enabled'));
		o.default = '1';
		o.editable = true;   /* 启用列行内可勾，其余列只读 */
		o.rmempty = false;
		o.description = _('Disabled interfaces stay in the list but no hooks are attached; enabling the service needs at least one enabled interface.');
		o = s.option(widgets.DeviceSelect, 'name', _('Interface'));
		o.noaliases = true;
		o.nocreate = true;
		o.rmempty = false;
		o.description = _('Interface to attach the TC hooks to; loopback is not supported.');
		o = s.option(form.ListValue, 'mode', _('Mode'));
		o.value('ethernet', _('Ethernet'));
		o.value('pppoe', _('Physical PPPoE'));
		o.value('l3', _('L3 / logical PPP interface'));
		o.default = 'ethernet';
		o.rmempty = false;
		o.description = _('ethernet for normal NICs, pppoe for the physical side of PPPoE, l3 for L3/tun style logical interfaces.');
		o = s.option(form.Value, 'note', _('Note'));
		o.validate = noteValidator;
		o.description = _('Free-form note shown only on this page and stored in the config.');

		/* ===== TCP 参数 ===== */
		s = m.section(form.NamedSection, 'tcp', 'tcp', _('TCP'));
		o = s.option(form.Flag, 'enabled', _('Enable TCP'));
		o.default = '1';
		o.rmempty = false;
		o.description = _('When off, no fake packets are injected into TCP handshakes; UDP is unaffected.');
		o = s.option(form.ListValue, 'directions', _('Trigger direction'));
		o.value('both', _('Active and passive'));
		o.value('active', _('Active only'));
		o.value('passive', _('Passive only'));
		o.default = 'both';
		o.rmempty = false;
		o.description = _('Judged by the direction of the initial SYN: active = originated locally, passive = from peer (inbound).');
		o = s.option(form.ListValue, 'tfo', _('TCP Fast Open'));
		o.value('strip-syn', _('Replace kind 34 with NOP'));
		o.value('keep', _('Keep TFO'));
		o.default = 'strip-syn';
		o.rmempty = false;
		o.description = _('By default the kind 34 (TFO cookie) option of the first SYN is replaced with equal-length NOPs.');
		o = s.option(NumberValue, 'max_batches', _('Max batches per handshake'));
		o.datatype = 'range(1,32)';
		o.default = '3';
		o.rmempty = false;
		o.description = _('Range 1-32; retransmitted handshake batches are at least 200 ms apart.');

		/* ===== TCP 模板池（原生嵌入 TCP 页签） ===== */
		addPayloadGrid(s, {
			pool: 'tcp',
			stype: 'tcp_payload',
			title: _('TCP payload templates'),
			modaltitle: _('TCP payload template'),
			placeholder: 'www.example.com',
			types: [ [ 'http', 'HTTP' ], [ 'tls', 'TLS' ], [ 'custom', _('Custom file') ] ]
		});

		/* ===== UDP 参数 ===== */
		s = m.section(form.NamedSection, 'udp', 'udp', _('UDP'));
		o = s.option(form.Flag, 'enabled', _('Enable UDP'));
		o.default = '1';
		o.rmempty = false;
		o.description = _('When off, no fake packets are injected into UDP initial packets; TCP is unaffected.');
		o = s.option(form.ListValue, 'trigger', _('Trigger direction'));
		o.value('egress', _('Egress only'));
		o.value('both', _('Both directions'));
		o.default = 'egress';
		o.rmempty = false;
		o.description = _('In bidirectional mode, inbound packets only trigger fake packets after an outbound packet has been seen for the flow.');
		o = s.option(NumberValue, 'initial_packets', _('Initial packets'));
		o.datatype = 'range(1,32)';
		o.default = '5';
		o.rmempty = false;
		o.description = _('Shared counter in both directions. Fragmented UDP: only the first fragment counts.');
		o = s.option(NumberValue, 'idle_timeout', _('Idle reset time (s)'));
		o.datatype = 'range(1,3600)';
		o.default = '30';
		o.rmempty = false;
		o.description = _('After the flow is idle longer than this, it gets a fresh initial-injection window.');

		/* ===== UDP 模板池（原生嵌入 UDP 页签） ===== */
		addPayloadGrid(s, {
			pool: 'udp',
			stype: 'udp_payload',
			title: _('UDP payload templates'),
			modaltitle: _('UDP payload template'),
			placeholder: 'sip:user@example.com',
			types: [ [ 'sip', 'SIP' ], [ 'custom', _('Custom file') ] ]
		});

		/* ===== 豁免规则 ===== */
		/* 总开关 + 规则表同属 exemptions 页签：规则表用 SectionValue 原生嵌入，
		   不再由 decorate 手工把 exemptions pane 搬进 exempt pane */
		s = m.section(form.NamedSection, 'exemptions', 'exemptions', _('Exemptions'));
		o = s.option(form.Flag, 'enabled', _('Enable custom rules'));
		o.default = '1';
		o.rmempty = false;
		o.description = _('Master switch for all custom rules; each rule keeps its own state; built-in exemptions are unaffected.');

		var svRules = s.option(form.SectionValue, '__exempt_rules__', form.GridSection, 'exempt', _('Exemption rules'));
		s = svRules.subsection;
		s.addremove = true;
		s.sortable = true;
		s.anonymous = true;
		s.nodescriptions = true;
		s.modaltitle = _('Exemption rule');
		addSeqOption(s);
		limitAdd(s, 32, _('At most 32 exemption rules.'));
		o = s.option(form.Flag, 'enabled', _('Enabled'));
		o.default = '1';
		o.editable = true;   /* 启用列行内可勾，其余列只读 */
		o.rmempty = false;
		o.description = _('Disabled rules are kept but skipped when matching.');
		/* 与模板池/监听接口一致：除启用外都是只读文本列，修改必须点「编辑」进弹窗 */
		var l4Labels = { tcp: 'TCP', udp: 'UDP', any: _('any') };
		o = s.option(form.ListValue, 'l4', _('L4'));
		o.value('tcp', 'TCP');
		o.value('udp', 'UDP');
		o.value('any', _('any'));
		o.default = 'any';
		o.rmempty = false;
		o.textvalue = function(section_id) {
			var v = this.cfgvalue(section_id);
			if (v == null)
				v = this.default;
			return (l4Labels[v] != null) ? l4Labels[v] : v;
		};
		o.description = _('Which transport protocol the rule matches; any matches both TCP and UDP.');
		var famLabels = { ipv4: 'IPv4', ipv6: 'IPv6', any: _('IPv4+IPv6') };
		o = s.option(form.ListValue, 'family', _('Family'));
		o.value('ipv4', 'IPv4');
		o.value('ipv6', 'IPv6');
		o.value('any', _('IPv4+IPv6'));
		o.default = 'any';
		o.rmempty = false;
		o.textvalue = function(section_id) {
			var v = this.cfgvalue(section_id);
			if (v == null)
				v = this.default;
			return (famLabels[v] != null) ? famLabels[v] : v;
		};
		o.description = _('IP version the rule applies to; IPv4+IPv6 forces both address fields to any.');
		var dirLabels = { ingress: _('ingress'), egress: _('egress'), both: _('both') };
		o = s.option(form.ListValue, 'dir', _('Direction'));
		o.value('ingress', _('ingress'));
		o.value('egress', _('egress'));
		o.value('both', _('both'));
		o.default = 'egress';
		o.rmempty = false;
		o.textvalue = function(section_id) {
			var v = this.cfgvalue(section_id);
			if (v == null)
				v = this.default;
			return (dirLabels[v] != null) ? dirLabels[v] : v;
		};
		o.description = _('Match only traffic in this direction.');
		var listDisplay = function(section_id) {
			var v = this.cfgvalue(section_id);
			if (v == null || v === '' || (Array.isArray(v) && !v.length))
				return 'any';   /* 未写 = 默认任意，列表里显示 any 而不是 — */
			return Array.isArray(v) ? v.join(', ') : String(v);
		};
		/* IP 版本选 IPv4+IPv6 时两个地址字段强制为任意（隐藏、保存时清掉存量值）：daemon 不接受
		   family=any 下带地址的规则，所以这里用否定 depends 锁死 */
		o = s.option(form.DynamicList, 'src', _('Source IP'));
		o.validate = listLimitValidator(cidrValidator, 8, _('At most 8 values per field.'));
		o.depends({ family: 'any', '!reverse': true });
		o.textvalue = listDisplay;
		o.description = _('Source address CIDR; leave empty for any address. Hidden when family is IPv4+IPv6.');
		o = s.option(form.DynamicList, 'dst', _('Destination IP'));
		o.validate = listLimitValidator(cidrValidator, 8, _('At most 8 values per field.'));
		o.depends({ family: 'any', '!reverse': true });
		o.textvalue = listDisplay;
		o.description = _('Destination address CIDR; leave empty for any address. Hidden when family is IPv4+IPv6.');
		o = s.option(form.DynamicList, 'sport', _('Source port'));
		o.validate = listLimitValidator(portValidator, 8, _('At most 8 values per field.'));
		o.textvalue = listDisplay;
		o.description = _('Source port or range (a-b); leave empty for any port.');
		o = s.option(form.DynamicList, 'dport', _('Destination port'));
		o.validate = listLimitValidator(portValidator, 8, _('At most 8 values per field.'));
		o.textvalue = listDisplay;
		o.description = _('Destination port or range (a-b); leave empty for any port.');
		o = s.option(form.Value, 'note', _('Note'));
		o.validate = noteValidator;
		o.description = _('Free-form note shown only on this page and stored in the config.');

		/* ===== 注入参数 ===== */
		s = m.section(form.NamedSection, 'injection', 'injection', _('Injection parameters'));
		s.description = _('If unsure, keep the defaults, they are the recommended values.') + ' ' +
			_('Note: Fake TTL and Estimate peer distance do not conflict. Effective TTL = max(manual TTL, estimated hops x dynamic percent); when it reaches or exceeds the estimated hops, the injection is skipped this time.');
		o = s.option(NumberValue, 'ttl', _('Fake TTL'));
		o.datatype = 'range(1,255)';
		o.default = '3';
		o.rmempty = false;
		o.description = _('How many hops the fake packet may travel; smaller is safer, too large may reach the peer.');
		o = s.option(NumberValue, 'repeat', _('Copies per batch'));
		o.datatype = 'range(1,8)';
		o.default = '2';
		o.rmempty = false;
		o.description = _('How many fake packets are sent in a row; too many wastes bandwidth.');
		o = s.option(form.Flag, 'estimate_hops', _('Estimate peer hop distance'));
		o.default = '1';
		o.rmempty = false;
		o.description = _('Automatically estimate peer distance and skip injection when too close.');
		o = s.option(NumberValue, 'percent', _('Dynamic hop percent (%)'));
		o.datatype = 'range(0,99)';
		o.default = '0';
		o.rmempty = false;
		o.description = _('TTL is raised with distance automatically; 0 means use the fixed value above.');
		o = s.option(NumberValue, 'rate', _('Packets per second limit'));
		o.datatype = 'range(1,1000000)';
		o.default = '1000';
		o.rmempty = false;
		o.description = _('Maximum fake packets per second to avoid saturating bandwidth.');
		o = s.option(NumberValue, 'burst', _('Burst allowance'));
		o.datatype = 'range(1,1000000)';
		o.default = '2000';
		o.rmempty = false;
		o.description = _('Instant burst limit; must not be less than copies per batch.');
		o = s.option(form.Flag, 'allow_private', _('Allow private peers'));
		o.default = '0';
		o.rmempty = false;
		o.description = _('When on, private-network destinations are injected too; usually unnecessary.');
		o = s.option(form.Flag, 'allow_management', _('Allow management interface'));
		o.default = '0';
		o.rmempty = false;
		o.description = _('Allows attaching FakeFlow to the default-route interface; enabling this may interrupt remote management if the interface configuration is wrong.');

		/* ===== 运行参数 ===== */
		s = m.section(form.NamedSection, 'runtime', 'runtime', _('Runtime parameters'));
		o = s.option(NumberValue, 'tcp_entries', _('TCP flow table size'));
		o.datatype = 'range(64,1048576)';
		o.default = '8192';
		o.rmempty = false;
		o.description = _('Remembers which TCP flows were already injected; about 0.2 KB each.');
		o = s.option(NumberValue, 'udp_entries', _('UDP flow table size'));
		o.datatype = 'range(64,1048576)';
		o.default = '8192';
		o.rmempty = false;
		o.description = _('Same as above, for UDP flows.');
		o = s.option(NumberValue, 'lease', _('Lease time (s)'));
		o.datatype = 'range(4,60)';
		o.default = '10';
		o.rmempty = false;
		o.description = _('After the process dies unexpectedly, injection stops automatically beyond this time.');

		/* ---- 渲染后的附加块（状态 / 载荷文件 / 日志 / 内置豁免）：页签由原生 Map 负责 ---- */
		var decorate = function(mapEl) {
			var tabbed = mapEl.querySelector('.cbi-map-tabbed');
			/* 注意：ui.tabs 依赖「tabmenu 紧挨在 cbi-map-tabbed 之前」
			   （switchTab: tab.parentNode.nextElementSibling；updateTabs: pane.parentNode.previousElementSibling）。
			   状态块必须插在 tabmenu 之前，否则页签点不动、依赖切页也失效。 */
			var tabMenu = mapEl.querySelector('.cbi-tabmenu');
			if (L && L.resource) {
				var css = mapEl.querySelector('link[data-fakeflow-css]');
				if (!css) {
					css = E('link', { 'rel': 'stylesheet', 'href': L.resource('view/fakeflow.css'), 'data-fakeflow-css': '' });
					mapEl.insertBefore(css, mapEl.firstChild);
				}
			}
			statusNode = buildStatus(statusGet, st);
			if (tabMenu)
				mapEl.insertBefore(statusNode, tabMenu);
			else if (tabbed)
				mapEl.insertBefore(statusNode, tabbed);
			else
				mapEl.insertBefore(statusNode, mapEl.firstChild);

			/* 内置豁免只读表放进「豁免」页签（exemptions 页签原生嵌入规则表后） */
			if (tabbed) {
				var pane = null, kids = tabbed.childNodes || tabbed.children || [];
				for (var i = 0; i < kids.length; i++) {
					if (kids[i] && kids[i].getAttribute && kids[i].getAttribute('data-tab') === 'exemptions') {
						pane = kids[i];
						break;
					}
				}
				if (pane)
					pane.appendChild(buildBuiltinSection(statusGet.builtin));
			}

			var actions = mapEl.querySelector('.cbi-page-actions');
			var log = buildLogSection();

			function insertBeforeActions(el) {
				if (actions)
					mapEl.insertBefore(el, actions);
				else
					mapEl.appendChild(el);
			}

			insertBeforeActions(buildUploadSection(function() {
				/* rename 在 rpcd 里已直接改 UCI 模板引用；重新 load+render，避免表单里的旧文件名
				   在随后「保存并应用」时覆盖 rename 结果（active tab 由原生 ui.tabs 保持） */
				return m.load().then(function() { return m.renderContents(); }).catch(function() {});
			}));
			insertBeforeActions(log.node);

			if (!statusPollFn) {
				statusPollFn = function() {
					return callStatus().then(function(res) {
						if (!res || !statusNode)
							return;
						/* 页面已切走（节点脱离文档）：移出 poll 队列，别继续每 5 秒打 RPC */
						if (statusNode.isConnected === false) {
							poll.remove(statusPollFn);
							return;
						}
						if (!statusNode.parentNode)
							return;
						var next = buildStatus(statusGet, res);
						statusNode.parentNode.replaceChild(next, statusNode);
						statusNode = next;
					}).catch(function() {});
				};
				poll.add(statusPollFn, 5);
			}

			callLogs(60).then(function(res) {
				log.pre.textContent = (res && res.text) ? res.text : _('No logs.');
			}).catch(function() { log.pre.textContent = _('Unable to read logs.'); });

			return mapEl;
		};

		/* 只接管 Map.renderContents()：render()/save() 最后一步都是它。
		   原生已经建好页签并 initTabGroup，这里只补状态/文件/日志/内置豁免块；
		   保存后重取一次 get 让内置豁免跟着 daemon 现状更新（失败保留上次数据）。 */
		var first = true;
		var origRC = m.renderContents.bind(m);
		m.__ffWrapped = true;
		m.renderContents = function() {
			return Promise.resolve(origRC()).then(function(mapEl) {
				if (first) {
					first = false;
					return decorate(mapEl);
				}
				return callGet().then(function(g) {
					if (g && g.ok !== false)
						statusGet = g;
				}).catch(function() {}).then(function() {
					return decorate(mapEl);
				});
			});
		};

		return m.render();
	},

});
