const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(__dirname, '..');
const read = (p) => fs.readFileSync(path.join(root, p), 'utf8');

const uci = read('fakeflow/files/fakeflow.config');
const parser = read('fakeflow/ebpf/user/config.c');
const daemon = read('fakeflow/ebpf/user/lifecycle.c');
const init = read('fakeflow/files/fakeflow.init');
const view = read('luci-app-fakeflow/htdocs/luci-static/resources/view/fakeflow.js');
const readme = read('README.md');

assert.match(uci, /config injection 'injection'[\s\S]*?option allow_management '0'/);
assert.match(parser, /"allow_management"/);
assert.match(parser, /get_bool\(s, "allow_management", 0, &o->allow_management/);
assert.match(daemon, /options->allow_management != 0/);
assert.match(daemon, /allow_management=1 in \/etc\/config\/fakeflow/);
assert.match(init, /config_get_bool value injection allow_management 0/);
assert.match(init, /FAKEFLOW_ALLOW_MANAGEMENT="\$allow_management"/);
assert.match(view, /s\.option\(form\.Flag, 'allow_management'/);
assert.match(readme, /`injection\.allow_management`/);
assert.match(readme, /uci set [a-zA-Z0-9_]+\.main\.enabled='1'/);
assert.match(readme, /uci set [a-zA-Z0-9_]+\.injection\.allow_management='1'/);

console.log('source-contract: passed');
