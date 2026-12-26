#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
if [[ $# -gt 1 || ( $# -eq 1 && $1 != --release ) ]]; then
    echo 'Usage: bash tools/vscode/package.sh [--release]' >&2
    exit 2
fi
node --test test/*.test.js
mkdir -p ../../build
cp ../../LICENSE.md LICENSE.md
trap 'rm -f LICENSE.md media/vendor/{xterm.js,xterm.css,addon-fit.js,xterm.LICENSE,addon-fit.LICENSE}' EXIT
bash terminal.sh
if command -v vsce >/dev/null; then
    pack=(vsce)
else
    pack=(npx --yes @vscode/vsce@3.6.2)
fi
artifact="../../build/ztachip.vsix"
"${pack[@]}" package --no-dependencies --out "$artifact"
if [[ ${1:-} == --release ]]; then
    cp "$artifact" ztachip.vsix
    echo "Updated tools/vscode/ztachip.vsix"
fi
