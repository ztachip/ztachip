#!/usr/bin/env bash
# Stage the pinned terminal runtime and its licenses in the package only.
set -euo pipefail
cd "$(dirname "$0")"
vendor=media/vendor
if [[ -z "${ZTA_NODE_MODULES:-}" ]]; then
    temp=$(mktemp -d)
    trap 'rm -rf "$temp"' EXIT
    npm install --prefix "$temp" --ignore-scripts --no-audit --no-fund --no-save \
        @xterm/xterm@6.0.0 @xterm/addon-fit@0.11.0
    ZTA_NODE_MODULES="$temp/node_modules"
fi
base="$ZTA_NODE_MODULES/@xterm"
mkdir -p "$vendor"
cp "$base/xterm/lib/xterm.js" "$base/xterm/css/xterm.css" "$base/addon-fit/lib/addon-fit.js" "$vendor/"
for name in xterm addon-fit; do
    cp "$base/$name/LICENSE" "$vendor/$name.LICENSE"
done
