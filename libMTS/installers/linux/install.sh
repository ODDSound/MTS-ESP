#!/bin/bash
# Installs (or uninstalls) the MTS-ESP dynamic library at the fixed paths client/ and source/
# dlopen()/read against (see top-level README "libMTS" section):
#   library: /usr/local/lib/libMTS.so
#   config:  /usr/local/etc/MTS-ESP.conf (only consulted if present, not required)
#
# This script ships inside the MtsEspLibrary_v<version>_linux*.tar.gz produced by build.sh, next to
# a MTS-ESP.conf and a lib/<arch>/libMTS.so for each architecture that tarball was built with.
# Extract the archive and run this script from inside it, it doesn't work standalone.
#
# Usage: sudo ./install.sh [--uninstall]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

UNINSTALL=0
while [ $# -gt 0 ]; do
    case "$1" in
        --uninstall) UNINSTALL=1; shift ;;
        *) echo "ERROR: unknown argument: $1" >&2; exit 1 ;;
    esac
done

if [ "$EUID" -ne 0 ]; then
    echo "ERROR: must be run as root, e.g. sudo $0" >&2
    exit 1
fi

LIB_DEST=/usr/local/lib/libMTS.so
CONF_DEST=/usr/local/etc/MTS-ESP.conf

if [ "$UNINSTALL" -eq 1 ]; then
    rm -f "$LIB_DEST" "$CONF_DEST"
    echo "MTS-ESP uninstalled"
    exit 0
fi

# uname -m reports the kernel, which can be 64-bit under a 32-bit OS (e.g. some Raspberry Pi setups)
# whose programs couldn't load a 64-bit library. getconf reports the bitness of the installed
# software, so uname -m only decides the CPU family, and the bitness if getconf isn't available.
MACHINE="$(uname -m)"
case "$MACHINE" in
    x86_64) FAMILY=x86; BITS=64 ;;
    i686|i386) FAMILY=x86; BITS=32 ;;
    aarch64) FAMILY=arm; BITS=64 ;;
    armv8l|armv7l|armv6l) FAMILY=arm; BITS=32 ;;
    *)
        echo "ERROR: unsupported architecture $MACHINE; build libMTS from source instead (see BUILD.md)" >&2
        exit 1
        ;;
esac
BITS="$(getconf LONG_BIT 2>/dev/null || echo "$BITS")"

case "$FAMILY-$BITS" in
    x86-64) ARCH=x64 ;;
    x86-32) ARCH=x86 ;;
    arm-64) ARCH=arm64 ;;
    arm-32) ARCH=armhf ;;
    *)
        echo "ERROR: unsupported architecture $MACHINE with $BITS-bit software; build libMTS from source instead (see BUILD.md)" >&2
        exit 1
        ;;
esac

LIB_SRC="$SCRIPT_DIR/lib/$ARCH/libMTS.so"
if [ ! -f "$LIB_SRC" ]; then
    echo "ERROR: this package doesn't include a build for $ARCH ($LIB_SRC not found)" >&2
    exit 1
fi

UPGRADING=0
[ -f "$LIB_DEST" ] && UPGRADING=1

# in a subshell so a restrictive umask can't create directories other users' hosts can't read
(umask 022 && mkdir -p /usr/local/lib /usr/local/etc)
install -m 755 "$LIB_SRC" "$LIB_DEST"

# don't overwrite an existing configuration on install
if [ ! -f "$CONF_DEST" ]; then
    install -m 644 "$SCRIPT_DIR/MTS-ESP.conf" "$CONF_DEST"
fi

echo "MTS-ESP installed to $LIB_DEST"

# Any process already running keeps the previously installed version of the library loaded, and
# won't share tuning with processes using this version until it's restarted.
if [ "$UPGRADING" -eq 1 ]; then
    echo
    echo "MTS-ESP library updated. Please restart any DAW or plug-in host that is currently open."
fi
