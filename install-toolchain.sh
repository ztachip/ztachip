#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# First-time setup or clean reinstall for Ubuntu x86-64.
set -euo pipefail
umask 022
cd "$(dirname "$0")"
sdk=$PWD
home=${ZTA_TOOLCHAIN_HOME:-/opt/ztachip}
tools=$sdk/tools/toolchain
system=yes
mode=install
die() { echo "$*" >&2; exit 1; }
ask() {
    local reply
    printf '%s [y/N] ' "$1"
    read -r reply && [[ $reply =~ ^([Yy]|[Yy][Ee][Ss])$ ]]
}
usage() {
    echo 'Usage: sudo ./install-toolchain.sh [--no-system]'
    echo '       ./install-toolchain.sh --check'
    echo '  Setup is only required once. Rerunning it replaces the entire toolchain directory.'
    echo '  --check      Verify the installation without changing it.'
    echo '  --no-system  Skip Ubuntu package setup. Use preinstalled prerequisites.'
    echo '  ZTA_TOOLCHAIN_HOME sets the installation directory (default /opt/ztachip).'
}
for option in "$@"; do
    case "$option" in
        --check) mode=check ;;
        --no-system) system=no ;;
        --help|-h) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done
[[ $(uname -sm) == "Linux x86_64" ]] || die "This toolchain requires x86-64 Linux."
[[ $home = /* && $home != / && $home != *[[:space:]]* ]] || die "Use an absolute installation path without spaces."
unset PYTHONHOME PYTHONPATH CROSS CROSS_COMPILE
export PYTHONNOUSERSITE=1 PYTHONDONTWRITEBYTECODE=1
# Enter sudo once for the installation. Keep the caller's account for all
# downloads, compilation and debugger checks.
if [[ $mode != check && $EUID != 0 ]]; then
    command -v sudo >/dev/null || die "Install sudo and rerun sudo ./install-toolchain.sh."
    exec sudo ZTA_TOOLCHAIN_HOME="$home" /bin/bash "$sdk/install-toolchain.sh" "$@"
fi
user_cmd=()
if (( EUID == 0 )); then
    [[ ${SUDO_UID:-0} =~ ^[1-9][0-9]*$ && -n ${SUDO_USER:-} ]] ||
        die "Run sudo ./install-toolchain.sh from your regular Linux account."
    [[ $(id -u "$SUDO_USER") == "$SUDO_UID" ]] || die "Cannot identify the sudo user."
    user_cmd=(runuser -u "$SUDO_USER" -- env -u SUDO_USER -u SUDO_UID -u SUDO_GID -u SUDO_COMMAND)
fi
as_user() { "${user_cmd[@]}" "$@"; }
check() { as_user python3 "$tools/check.py" "$1"; }
if [[ $mode == check ]]; then
    check "$home/current"
    echo "Active toolchain: $(readlink -f "$home/current")"
    exit
fi

# Lock the parent because the installation directory itself will be replaced.
parent=$(dirname -- "$home")
[[ $(realpath -m -- "$home") == "$home" && ! -L $home ]] ||
    die "Choose a direct path without symlinks or '..' for the toolchain."
mkdir -p -- "$parent"
exec 9<"$parent"
flock -n 9 || die "Another toolchain installation is running."
[[ $(pwd -P)/ != "$home/"* && ! -e $home/.git ]] ||
    die "The installation directory must be separate from the Git checkout."
if [[ -e $home ]]; then
    [[ -d $home ]] || die "$home is not a directory."
    if mountpoint -q "$home"; then die "Cannot replace a mount point at $home."; fi
    # Only the default directory is reserved for ZTACHIP. A custom prefix
    # must be empty or contain a release installed by this script.
    if [[ $home != /opt/ztachip && -n $(find "$home" -mindepth 1 -maxdepth 1 -print -quit) ]]; then
        active=$(readlink "$home/current" || :)
        [[ $active =~ ^releases/[0-9a-f]{16}\.[[:alnum:]]+$ && -f $home/$active/revision ]] ||
            die "Refusing to replace an unrecognized toolchain directory at $home."
    fi
    echo "Clean reinstall. All existing files in $home will be removed after validation."
fi

if [[ $system == yes ]]; then
    command -v apt-get >/dev/null || die "Use Ubuntu or install prerequisites and pass --no-system."
    packages=(ca-certificates curl git build-essential cmake flex bison python3 python3-numpy
        gdb verilator libsdl2-dev libmpc3 libmpfr6 libgmp10 libexpat1 libncursesw6 libtinfo6
        zlib1g autoconf automake libtool pkg-config texinfo libusb-1.0-0-dev libyaml-dev)
    missing=()
    for pkg in "${packages[@]}"; do
        if [[ $(dpkg-query -W -f='${db:Status-Status}' "$pkg" 2>/dev/null || :) != installed ]]; then
            missing+=("$pkg")
        fi
    done
    if (( ${#missing[@]} )); then
        echo "Missing Ubuntu packages: ${missing[*]}"
        ask "Update the APT index and install these dependencies?" || die "Setup cancelled. No packages installed."
        apt-get update
        apt-get install --yes --no-remove --no-install-recommends "${missing[@]}"
    fi
fi

# Always build in an empty directory. Only verified input archives are reused.
revision=$(cat "$tools"/{sources,gdb.sh,build.sh} | sha256sum | cut -c1-16)
cache=$(as_user sh -c 'printf "%s" "${XDG_CACHE_HOME:-$HOME/.cache}/ztachip/toolchain"')
[[ $(realpath -m -- "$cache")/ != "$home/"* ]] || die "Keep the download cache outside $home."
as_user mkdir -p "$cache"
stage=$(as_user mktemp -d "$cache/stage.XXXXXXXX")
swap=
cleanup() {
    if [[ -n $swap ]]; then
        # If activation was interrupted between the two renames, put the
        # working installation back before removing any temporary files.
        if [[ -d $swap/old && ! -e $home ]]; then
            mv -T -- "$swap/old" "$home" || die "Previous installation preserved at $swap/old."
        fi
        rm -rf --one-file-system -- "$swap"
    fi
    as_user rm -rf -- "$stage"
}
trap cleanup EXIT
as_user bash "$tools/prepare.sh" "$stage" "$revision"
check "$stage/sdk"

# Keep a unique compiler path so Make invalidates objects after a reinstall.
# Prepare the entire replacement on the destination filesystem first.
swap=$(mktemp -d "$parent/.ztachip-install.XXXXXXXX")
chmod 755 "$swap"
mkdir -p "$swap/new/releases"
release="releases/$revision.${swap##*.}"
cp -R --preserve=mode,timestamps,links "$stage/sdk" "$swap/new/$release"
ln -s "$release" "$swap/new/current"
check "$swap/new/current"
if [[ -d $home ]]; then mv -T -- "$home" "$swap/old"; fi
mv -T -- "$swap/new" "$home"
trap - EXIT
cleanup
echo "Installed a fresh toolchain at $home."
flock -u 9

cat <<'NEXT_STEPS'
ZTACHIP toolchain ready. Run ./install-toolchain.sh --check at any time.

Optional VS Code setup for later
  Install VS Code from https://code.visualstudio.com/download (Ubuntu x64 .deb).
  From the repository root, run these commands as your regular user without sudo.

    code --install-extension ms-vscode.cpptools
    code --install-extension ./tools/vscode/ztachip.vsix --force
    code .

For installation through the VS Code menus, see tools/vscode/README.md.
For optional FPGA board setup, see tools/toolchain/README.md.
NEXT_STEPS
