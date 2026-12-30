#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Ubuntu x86-64 toolchain, model converters and VS Code setup.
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
    echo '       ./install-toolchain.sh --update [--no-system]'
    echo '       ./install-toolchain.sh --check'
    echo '  A full install replaces the toolchain directory and sets up model converters.'
    echo '  --update     After git pull, update the VS Code extension and model converters.'
    echo '  --check      Verify the installation without changing it.'
    echo '  --no-system  Skip Ubuntu package setup. Use preinstalled prerequisites.'
    echo '  ZTA_TOOLCHAIN_HOME sets the installation directory (default /opt/ztachip).'
}
for option in "$@"; do
    case "$option" in
        --check|--update)
            [[ $mode == install ]] || die "Choose either --check or --update."
            mode=${option#--} ;;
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
if [[ $mode == install && $EUID != 0 ]]; then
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
    as_user make --no-print-directory -C "$sdk/SW/models" check-setup
    echo "Active toolchain: $(readlink -f "$home/current")"
    exit
fi

# Install converter dependencies as the caller. Only an explicit Generate
# or make command should download weights or replace existing ZUF files.
setup_converters() {
    as_user make --no-print-directory -C "$sdk/SW/models" setup
}
# Install into the developer's extension directory, even under sudo.
# Command-line users can install VS Code later and rerun --update.
finish_setup() {
    if as_user sh -c 'command -v code >/dev/null'; then
        as_user code --install-extension "$sdk/tools/vscode/ztachip.vsix" --force
        if ! as_user code --list-extensions | grep -Fxi 'ms-vscode.cpptools' >/dev/null; then
            as_user code --install-extension ms-vscode.cpptools ||
                echo 'C/C++ debugging support was unavailable. Retry ./install-toolchain.sh --update when online.' >&2
        fi
        echo 'Open the project in VS Code or run Developer: Reload Window.'
    else
        echo 'VS Code was not found. To enable the IDE later, install VS Code and run ./install-toolchain.sh --update.'
    fi
    echo 'To generate models, use ZTA Control > Model > Generate or run make -C SW/models all.'
    echo 'For FPGA, check Copy to TFTP and choose the server directory before generating.'
}
if [[ $mode == update ]]; then
    # Older SDK installations predate the model converters. Elevate only
    # the Ubuntu package install if this dependency is missing.
    if ! as_user python3 -c 'import venv, ensurepip' >/dev/null 2>&1; then
        [[ $system == yes ]] || die "Install python3-venv before running --update --no-system."
        ask "Install the missing Ubuntu package python3-venv?" || die "Update cancelled."
        sudo apt-get update
        sudo apt-get install --yes --no-remove --no-install-recommends python3-venv
    fi
    setup_converters
    finish_setup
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
    packages=(ca-certificates curl git build-essential cmake flex bison python3 python3-venv python3-numpy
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

# Check the converters before replacing a working installation.
setup_converters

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
finish_setup
echo 'ZTACHIP toolchain ready. After git pull, run ./install-toolchain.sh --update.'
