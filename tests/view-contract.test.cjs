const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(__dirname, '..');
const source = fs.readFileSync(path.join(root, 'luci-app-fakeflow/htdocs/luci-static/resources/view/fakeflow.js'), 'utf8');

const options = Array.from(source.matchAll(/s\.option\(form\.Flag,\s*'([^']+)'/g), (m) => m[1]);
assert(options.includes('allow_management'), 'management override flag is present in the injection section');
assert.match(source, /Allow management interface/);
assert.match(source, /default-route interface; enabling this may interrupt remote management/);
assert.match(source, /s = m\.section\(form\.NamedSection, 'injection', 'injection'/);

console.log('view-contract: passed');
