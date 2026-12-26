#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Run inside the VS Code task terminal. Keep Make's output and exit status
# intact so the Problems matcher and the F5 launch gate see the real result.
set -u
action=$1
shift
case "$action" in
    build|rebuild) ;;
    *) printf 'Unknown build action\n' >&2; exit 2 ;;
esac

# SDKs before 0.8.0 have no rebuild goal. Do not retry a failed rebuild
# as a normal build, or silently reuse the debug executable.
run_make() {
    if [[ $action == rebuild ]] && ! grep -Eq '^rebuild[[:space:]]*:' Makefile tools/project.mk; then
        if [[ " $* " == *" MODE=standalone-kernel "* ]]; then
            make -B build "$@"
        else
            make -B build "$@" DEBUG=no && make -B build "$@" DEBUG=yes
        fi
    else
        make "$action" "$@"
    fi
}

run_make "$@"
result=$?
if (( result == 0 )); then
    printf '\nZTACHIP %s COMPLETE - SUCCESS\n' "${action^^}"
else
    printf '\nZTACHIP %s COMPLETE - FAILED (exit %d)\n' "${action^^}" "$result"
fi
exit "$result"
