#!/bin/bash
# Builds the MTS-ESP Library Linux installer: bundles install.sh, MTS-ESP.conf, and the libMTS.so
# build for each Linux architecture preset (linux-x64, linux-x86, linux-arm64, linux-armhf) into a
# single MtsEspLibrary_v<version>_linux.tar.gz. If any are missing, the name lists the ones it
# contains instead, e.g. MtsEspLibrary_v<version>_linux_x64_arm64.tar.gz.
#
# The four architectures are typically cross-compiled on different machines/toolchains rather than
# co-built on one, so this script packages whichever presets have actually been built rather than
# requiring all four. At least one must be present.
# Build the presets you need first, e.g.:
#   cmake --preset linux-x64 && cmake --build --preset linux-x64
#   cmake --preset linux-x86 && cmake --build --preset linux-x86      (needs gcc-multilib/g++-multilib)
#   cmake --preset linux-arm64 && cmake --build --preset linux-arm64  (needs an aarch64 cross toolchain)
#   cmake --preset linux-armhf && cmake --build --preset linux-armhf  (needs an armhf cross toolchain)
#
# By default the final tarball, an archive of the per-arch libMTS.so builds and an archive of their
# libMTS.so.debug symbol files also replace the contents of libMTS/dist/linux/, ready to attach to a
# GitHub release, pass --no-dist to skip that. This
# needs all four architectures, so that a partial build can't replace a complete installer. If you only
# ship some of them, pass --allow-partial-dist and libMTS/dist/linux/ will hold just those.
#
# Also reports the newest glibc each library needs, and libstdc++ if it links that, since it won't load
# on distros with older ones. See BUILD.md.
set -euo pipefail

DIST=1
ALLOW_PARTIAL_DIST=0
while [ $# -gt 0 ]; do
    case "$1" in
        --no-dist) DIST=0; shift ;;
        --allow-partial-dist) ALLOW_PARTIAL_DIST=1; shift ;;
        *) echo "ERROR: unknown argument: $1" >&2; exit 1 ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LIB_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"

declare -A ARCH_PRESETS=([x64]=linux-x64 [x86]=linux-x86 [arm64]=linux-arm64 [armhf]=linux-armhf)
# ELF header values for each architecture: class (1 is 32-bit, 2 is 64-bit) and machine
declare -A ARCH_CLASSES=([x64]=2 [x86]=1 [arm64]=2 [armhf]=1)
declare -A ARCH_MACHINES=([x64]=62 [x86]=3 [arm64]=183 [armhf]=40)

# Stops unless a library really is a build for its architecture, for example one built by hand. All 
# four architectures are little-endian, and the first 52 bytes of a library hold the whole of a
# 32-bit ELF header and the fields read here from a 64-bit one.
check_library() {
    local arch="$1" lib="$2" problem="" header
    read -r -a header <<< "$(od -An -tu1 -v -N52 "$lib" | tr '\n' ' ')"

    if [ "${#header[@]}" -lt 52 ] || [ "${header[*]:0:4}" != "127 69 76 70" ]; then
        problem="not an ELF file"
    elif [ "${header[4]}" != "${ARCH_CLASSES[$arch]}" ]; then
        problem="ELF class ${header[4]}, expected ${ARCH_CLASSES[$arch]}"
    elif [ "$((header[18] + header[19] * 256))" != "${ARCH_MACHINES[$arch]}" ]; then
        problem="ELF machine $((header[18] + header[19] * 256)), expected ${ARCH_MACHINES[$arch]}"
    elif [ "$arch" = armhf ] && [ "$((header[37] & 4))" -eq 0 ]; then
        # EF_ARM_ABI_FLOAT_HARD (0x400) in e_flags, which starts at byte 36 of a 32-bit header
        problem="not built for the hard-float ABI"
    fi

    if [ -n "$problem" ]; then
        echo "ERROR: $lib isn't an $arch build ($problem). Delete it and build the preset matching this library's architecture." >&2
        exit 1
    fi
}

# The build writes libMTS.so.debug beside the library. Checking the build ids, when readelf is
# available, catches one left over from a different build, which couldn't be used to debug this one.
build_id() {
    readelf -nW "$1" 2>/dev/null | sed -n 's/.*Build ID: *//p'
}

check_symbols() {
    local preset="$1" lib="$2" id
    if [ ! -f "$lib.debug" ]; then
        echo "ERROR: $lib.debug not found, delete $LIB_DIR/build/$preset and build it again with the $preset preset" >&2
        exit 1
    fi
    command -v readelf >/dev/null || return 0
    id="$(build_id "$lib")"
    if [ -z "$id" ] || [ "$id" != "$(build_id "$lib.debug")" ]; then
        echo "ERROR: $lib.debug doesn't match $lib, delete $LIB_DIR/build/$preset and build it again with the $preset preset" >&2
        exit 1
    fi
}

# The newest version a library needs of those starting with the given prefix, e.g. GLIBC
newest_version() {
    local lib="$1" prefix="$2"
    readelf -VW "$lib" | grep -oE "${prefix}_[0-9.]+" | sed "s/^${prefix}_//" | sort -uV | tail -n 1 || true
}

# Only for information, as which distros to support is up to whoever is building. Needs readelf since
# it can read a library for any architecture, and it comes with the compilers these builds use.
# libstdc++ has its own versions, and a distro can have a new enough glibc but too old a libstdc++.
report_requirements() {
    local arch="$1" lib="$2" glibc dynamic glibcxx cxxabi
    command -v readelf >/dev/null || return 0

    glibc="$(newest_version "$lib" GLIBC)"
    echo "$arch library needs glibc ${glibc:-(unknown)} or newer"

    # Captured first, since with pipefail grep -q exiting early could make readelf fail the pipeline
    dynamic="$(readelf -dW "$lib")"
    if grep -q 'NEEDED.*\[libstdc++\.so' <<< "$dynamic"; then
        glibcxx="$(newest_version "$lib" GLIBCXX)"
        cxxabi="$(newest_version "$lib" CXXABI)"
        if [ -n "$glibcxx" ] || [ -n "$cxxabi" ]; then
            echo "$arch library needs libstdc++ with GLIBCXX ${glibcxx:-(any)} and CXXABI ${cxxabi:-(any)} or newer"
        else
            echo "$arch library needs libstdc++ (any version)"
        fi
    fi
}

FOUND_ARCHES=()
for arch in x64 x86 arm64 armhf; do
    preset="${ARCH_PRESETS[$arch]}"
    lib="$LIB_DIR/build/$preset/libMTS.so"
    if [ -f "$lib" ]; then
        check_library "$arch" "$lib"
        check_symbols "$preset" "$lib"
        FOUND_ARCHES+=("$arch")
    else
        echo "WARNING: $LIB_DIR/build/$preset/libMTS.so not found, skipping $arch (build with: cmake --preset $preset && cmake --build --preset $preset)" >&2
    fi
done

if [ "${#FOUND_ARCHES[@]}" -eq 0 ]; then
    echo "ERROR: no Linux builds found under $LIB_DIR/build/linux-*; build at least one preset first" >&2
    exit 1
fi

PARTIAL=0
[ "${#FOUND_ARCHES[@]}" -lt "${#ARCH_PRESETS[@]}" ] && PARTIAL=1

if [ "$DIST" -eq 1 ] && [ "$PARTIAL" -eq 1 ] && [ "$ALLOW_PARTIAL_DIST" -eq 0 ]; then
    echo "ERROR: only found ${FOUND_ARCHES[*]}, so not updating $LIB_DIR/dist/linux/. Build the missing presets, or pass --no-dist to skip updating it, or --allow-partial-dist if you only ship these architectures." >&2
    exit 1
fi

VERSION="$(grep MTS_ESP_LIB_VERSION_STRING "$LIB_DIR/../include/version.h" | sed -E 's/.*"([^"]+)".*/\1/')"

BUILD_DIR="$SCRIPT_DIR/build"
STAGE_NAME="MtsEspLibrary_v${VERSION}_linux"
if [ "$PARTIAL" -eq 1 ]; then
    for arch in "${FOUND_ARCHES[@]}"; do
        STAGE_NAME+="_$arch"
    done
fi
STAGE_DIR="$BUILD_DIR/$STAGE_NAME"
OUTPUT_TARBALL="$BUILD_DIR/$STAGE_NAME.tar.gz"

rm -rf "$BUILD_DIR"
mkdir -p "$STAGE_DIR"

cp "$SCRIPT_DIR/install.sh" "$STAGE_DIR/install.sh"
chmod 755 "$STAGE_DIR/install.sh"
cp "$LIB_DIR/res/MTS-ESP.conf" "$STAGE_DIR/MTS-ESP.conf"

DIST_DIR="$LIB_DIR/dist/linux"

# Start from nothing, so the libraries and the installer always come from the same run. This also
# stops older installers accumulating, one per build.
if [ "$DIST" -eq 1 ]; then
    rm -rf "$DIST_DIR"
    mkdir -p "$DIST_DIR"
fi

for arch in "${FOUND_ARCHES[@]}"; do
    mkdir -p "$STAGE_DIR/lib/$arch"
    cp "$LIB_DIR/build/${ARCH_PRESETS[$arch]}/libMTS.so" "$STAGE_DIR/lib/$arch/libMTS.so"
done

tar --owner=0 --group=0 --numeric-owner -czf "$OUTPUT_TARBALL" -C "$BUILD_DIR" "$STAGE_NAME"

echo "Built $OUTPUT_TARBALL (architectures: ${FOUND_ARCHES[*]})"
for arch in "${FOUND_ARCHES[@]}"; do
    report_requirements "$arch" "$STAGE_DIR/lib/$arch/libMTS.so"
done

if [ "$DIST" -eq 1 ]; then
    # for developers to bundle the libraries directly, one directory per architecture
    DIST_LIBRARIES="$DIST_DIR/${STAGE_NAME}_libraries.tar.gz"
    tar --owner=0 --group=0 --numeric-owner -czf "$DIST_LIBRARIES" -C "$STAGE_DIR/lib" "${FOUND_ARCHES[@]}"
    echo "Libraries archived to $DIST_LIBRARIES"

    # symbol files for reading crash reports and debugging, laid out the same way
    SYMBOLS_STAGE="$BUILD_DIR/symbols"
    for arch in "${FOUND_ARCHES[@]}"; do
        mkdir -p "$SYMBOLS_STAGE/$arch"
        cp "$LIB_DIR/build/${ARCH_PRESETS[$arch]}/libMTS.so.debug" "$SYMBOLS_STAGE/$arch/libMTS.so.debug"
    done
    DIST_SYMBOLS="$DIST_DIR/${STAGE_NAME}_symbols.tar.gz"
    tar --owner=0 --group=0 --numeric-owner -czf "$DIST_SYMBOLS" -C "$SYMBOLS_STAGE" "${FOUND_ARCHES[@]}"
    echo "Symbols archived to $DIST_SYMBOLS"

    DIST_TARBALL="$DIST_DIR/$STAGE_NAME.tar.gz"
    cp "$OUTPUT_TARBALL" "$DIST_TARBALL"
    echo "Installer copied to $DIST_TARBALL"
fi
