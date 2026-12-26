#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Optional Linux desktop permissions for the standard Digilent board.
set -euo pipefail

if (( EUID != 0 || $# != 0 )); then
    echo "Usage: sudo ./tools/openocd/setup-usb.sh" >&2
    exit 2
fi
command -v udevadm >/dev/null || { echo "USB setup requires udevadm." >&2; exit 1; }
source_rule="$(dirname "$0")/../toolchain/70-ztachip.rules"
rule=/etc/udev/rules.d/70-ztachip.rules
if [[ -e $rule || -L $rule ]]; then
    if [[ -L $rule ]] || ! cmp -s "$source_rule" "$rule"; then
        echo "Existing rule differs. Review $rule before changing it." >&2
        exit 1
    fi
else
    install -D -m 644 "$source_rule" "$rule"
fi
udevadm control --reload-rules
echo "Reconnect the Digilent USB device or reattach it to the VM."
