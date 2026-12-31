#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

fail() { echo "check: $*" >&2; exit 1; }

command -v node >/dev/null 2>&1 || fail "node is required"

sh -n fakeflow/files/fakeflow.init
sh -n luci-app-fakeflow/root/etc/uci-defaults/80_fakeflow
node --check luci-app-fakeflow/htdocs/luci-static/resources/view/fakeflow.js
node --check luci-app-fakeflow/htdocs/luci-static/resources/fakeflow/config.js

node tests/source-contract.test.cjs
node tests/view-contract.test.cjs

echo "check: passed (shell/JavaScript syntax and Node contract tests)"
