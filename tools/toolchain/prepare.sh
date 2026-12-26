#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Prepare a release entirely in the login user's cache.
set -euo pipefail
tools=$(cd "$(dirname "$0")" && pwd)
stage=$1
cache=${stage%/*}
revision=$2
while read -r hash name url; do
    [[ -n $hash && $hash != \#* ]] || continue
    file=$cache/$hash-$name
    if [[ ! -f $file ]] || ! echo "$hash  $file" | sha256sum -c --status; then
        echo "Downloading $name"
        curl -fL --retry 3 --connect-timeout 20 --proto '=https' --proto-redir '=https' \
            "$url" -o "$stage/$name.part"
        echo "$hash  $stage/$name.part" | sha256sum -c -
        mv -f "$stage/$name.part" "$file"
    fi
    ln -s "$file" "$stage/$name"
done < "$tools/sources"
buildlog=$cache/build.log
echo "Installing the compiler and building OpenOCD. Follow progress with tail -f $buildlog"
if ! bash "$tools/build.sh" "$stage" > "$buildlog" 2>&1; then
    tail -n 20 "$buildlog" >&2
    echo "Toolchain build failed. See $buildlog. The active release is unchanged." >&2
    exit 1
fi
echo "$revision" > "$stage/sdk/revision"
