#!/bin/bash
# Builds the MTS-ESP Library macOS installer: libMTS.dylib is signed with the
# Developer ID Application certificate, pkgbuild produces a component package
# from it, productbuild assembles it (per distribution.xml) into the product
# package, productsign signs that with the Developer ID Installer
# certificate, and notarytool submits it to Apple for notarization.
#
# Notarization needs an Apple ID, app-specific password and team ID. Rather
# than passing these as arguments (visible in shell history/process list), the
# default is a keychain profile created once via:
#   xcrun notarytool store-credentials "MTS-ESP-Notarization" \
#       --apple-id <apple-id> --team-id <team-id> --password <app-specific-password>
# --apple-id/--team-id/--password remain available as an override, e.g. for a
# CI machine with no keychain to store a profile in.
#
# By default the final installer, an archive of the signed dylib and an archive of its .dSYM symbol
# file are also copied to libMTS/dist/macos/, ready to attach to a GitHub release; pass --no-dist to
# skip that.
set -euo pipefail

APP_SIGN_IDENTITY="Developer ID Application"
PKG_SIGN_IDENTITY="Developer ID Installer"
KEYCHAIN_PROFILE="MTS-ESP-Notarization"
APPLE_ID=""
TEAM_ID=""
APP_PASSWORD=""
SIGN=1
NOTARIZE=1
DIST=1

while [ $# -gt 0 ]; do
    case "$1" in
        --no-sign) SIGN=0; shift ;;
        --no-notarize) NOTARIZE=0; shift ;;
        --no-dist) DIST=0; shift ;;
        --keychain-profile) KEYCHAIN_PROFILE="$2"; shift 2 ;;
        --apple-id) APPLE_ID="$2"; shift 2 ;;
        --team-id) TEAM_ID="$2"; shift 2 ;;
        --password) APP_PASSWORD="$2"; shift 2 ;;
        *) echo "ERROR: unknown argument: $1" >&2; exit 1 ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LIB_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"
REPO_ROOT="$(cd "$LIB_DIR/.." && pwd)"

for tool in pkgbuild productbuild codesign dwarfdump; do
    command -v "$tool" >/dev/null || { echo "ERROR: $tool not found (install Xcode Command Line Tools)" >&2; exit 1; }
done

PRODUCTSIGN=/usr/bin/productsign

if [ "$SIGN" -eq 1 ]; then
    [ -x "$PRODUCTSIGN" ] || { echo "ERROR: $PRODUCTSIGN not found" >&2; exit 1; }

    MISSING_IDENTITIES=()
    for identity in "$APP_SIGN_IDENTITY" "$PKG_SIGN_IDENTITY"; do
        security find-identity -v -p basic 2>/dev/null | grep -q "$identity" || MISSING_IDENTITIES+=("$identity")
    done

    if [ "${#MISSING_IDENTITIES[@]}" -gt 0 ]; then
        printf 'No "%s" signing identity found in the keychain.\n' "${MISSING_IDENTITIES[@]}" >&2
        if [ -t 0 ]; then
            read -r -p "Build an unsigned package instead? [y/N] " REPLY
            case "$REPLY" in
                [yY]*) SIGN=0 ;;
                *) echo "Aborting. Install the certificate, or pass --no-sign to build unsigned without asking." >&2; exit 1 ;;
            esac
        else
            echo "ERROR: not running interactively; pass --no-sign to build unsigned" >&2
            exit 1
        fi
    fi
fi

if [ "$SIGN" -eq 0 ] && [ "$NOTARIZE" -eq 1 ]; then
    echo "Skipping notarization since code signing is disabled (notarization requires a signed package)." >&2
    NOTARIZE=0
fi

if [ "$NOTARIZE" -eq 1 ]; then
    xcrun --find notarytool >/dev/null 2>&1 || { echo "ERROR: notarytool not found (requires Xcode 13+ command line tools)" >&2; exit 1; }

    if [ -n "$APPLE_ID" ] || [ -n "$TEAM_ID" ] || [ -n "$APP_PASSWORD" ]; then
        if [ -z "$APPLE_ID" ] || [ -z "$TEAM_ID" ] || [ -z "$APP_PASSWORD" ]; then
            echo "ERROR: --apple-id, --team-id and --password must all be given together" >&2
            exit 1
        fi
        NOTARY_AUTH_ARGS=(--apple-id "$APPLE_ID" --team-id "$TEAM_ID" --password "$APP_PASSWORD")
    else
        NOTARY_AUTH_ARGS=(--keychain-profile "$KEYCHAIN_PROFILE")
    fi
fi

DYLIB="$LIB_DIR/build/macos/libMTS.dylib"
if [ ! -f "$DYLIB" ]; then
    echo "ERROR: $DYLIB not found, build it first (cmake --preset macos && cmake --build --preset macos)" >&2
    exit 1
fi
for arch in x86_64 arm64; do
    if ! lipo "$DYLIB" -verify_arch "$arch"; then
        echo "ERROR: $DYLIB doesn't contain $arch, build it with the macos preset" >&2
        exit 1
    fi
done

# The build writes the .dSYM beside the dylib. Checking the UUIDs catches one left over from a
# different build, which couldn't be used to read crash reports from this one.
DSYM="$DYLIB.dSYM"
if [ ! -d "$DSYM" ]; then
    echo "ERROR: $DSYM not found, delete libMTS/build/macos and build it again with the macos preset" >&2
    exit 1
fi
if [ "$(dwarfdump --uuid "$DYLIB" | awk '{print $2, $3}')" != "$(dwarfdump --uuid "$DSYM" | awk '{print $2, $3}')" ]; then
    echo "ERROR: $DSYM doesn't match $DYLIB, delete libMTS/build/macos and build it again with the macos preset" >&2
    exit 1
fi

VERSION="$(grep MTS_ESP_LIB_VERSION_STRING "$REPO_ROOT/include/version.h" | sed -E 's/.*"([^"]+)".*/\1/')"

PKG_ID="com.oddsound.mtsesp.libmts"
BUILD_DIR="$SCRIPT_DIR/build"
STAGE_DIR="$BUILD_DIR/root"
SCRIPTS_DIR="$BUILD_DIR/scripts"
RESOURCES_DIR="$BUILD_DIR/resources"
COMPONENT_PKG="$BUILD_DIR/MtsEspLibraryComponent.pkg"
UNSIGNED_PKG="$BUILD_DIR/MtsEspLibrary_v${VERSION}_unsigned.pkg"
OUTPUT_PKG="$BUILD_DIR/MtsEspLibrary_v${VERSION}.pkg"

rm -rf "$BUILD_DIR"
mkdir -p "$STAGE_DIR" "$SCRIPTS_DIR" "$RESOURCES_DIR"

cp "$DYLIB" "$STAGE_DIR/libMTS.dylib"
chmod 755 "$STAGE_DIR/libMTS.dylib"

if [ "$SIGN" -eq 1 ]; then
    # --options runtime and --timestamp are required for the dylib to be notarizable
    codesign --force --options runtime --timestamp --sign "$APP_SIGN_IDENTITY" "$STAGE_DIR/libMTS.dylib"
fi

# for developers to bundle the library directly, starting from nothing so only the current
# version's files remain rather than accumulating one per build
DIST_DIR="$LIB_DIR/dist/macos"
DIST_LIBRARY="$DIST_DIR/MtsEspLibrary_v${VERSION}_macos_libraries.zip"
DIST_SYMBOLS="$DIST_DIR/MtsEspLibrary_v${VERSION}_macos_symbols.zip"
if [ "$DIST" -eq 1 ]; then
    rm -rf "$DIST_DIR"
    mkdir -p "$DIST_DIR"
    zip -q -j "$DIST_LIBRARY" "$STAGE_DIR/libMTS.dylib"
    # ditto keeps the .dSYM bundle's structure, and signing doesn't change the UUIDs it's matched by
    ditto -c -k --keepParent "$DSYM" "$DIST_SYMBOLS"
fi

# staged here (rather than checked into the repo) so libMTS/res/MTS-ESP.conf stays the single source
# of truth; the postinstall script only copies it into place if a conf doesn't already exist
cp "$LIB_DIR/res/MTS-ESP.conf" "$SCRIPTS_DIR/MTS-ESP.conf"
cp "$SCRIPT_DIR/scripts/postinstall" "$SCRIPTS_DIR/postinstall"
chmod 755 "$SCRIPTS_DIR/postinstall"

# the installer's license and conclusion pages
cp "$REPO_ROOT/LICENSE" "$RESOURCES_DIR/LICENSE"
cp "$SCRIPT_DIR/resources/conclusion.txt" "$RESOURCES_DIR/conclusion.txt"

pkgbuild \
    --root "$STAGE_DIR" \
    --install-location "/Library/Application Support/MTS-ESP" \
    --identifier "$PKG_ID" \
    --version "$VERSION" \
    --ownership recommended \
    --scripts "$SCRIPTS_DIR" \
    "$COMPONENT_PKG"

productbuild \
    --distribution "$SCRIPT_DIR/distribution.xml" \
    --package-path "$BUILD_DIR" \
    --resources "$RESOURCES_DIR" \
    "$UNSIGNED_PKG"

if [ "$SIGN" -eq 1 ]; then
    # productsign refuses to sign in place, so it writes to a separate output path
    "$PRODUCTSIGN" --sign "$PKG_SIGN_IDENTITY" "$UNSIGNED_PKG" "$OUTPUT_PKG"
else
    mv "$UNSIGNED_PKG" "$OUTPUT_PKG"
    echo "WARNING: built without code signing" >&2
fi

echo "Built $OUTPUT_PKG"
if [ "$DIST" -eq 1 ]; then
    if [ "$SIGN" -eq 1 ]; then
        echo "Signed dylib archived to $DIST_LIBRARY"
    else
        echo "Unsigned dylib archived to $DIST_LIBRARY"
    fi
    echo "Symbols archived to $DIST_SYMBOLS"
fi

if [ "$NOTARIZE" -eq 1 ]; then
    NOTARY_LOG="$BUILD_DIR/notarytool.log"
    echo "Submitting for notarization, this can take a while (log: $NOTARY_LOG)..."
    if xcrun notarytool submit "$OUTPUT_PKG" "${NOTARY_AUTH_ARGS[@]}" --wait --output-format json >"$NOTARY_LOG" 2>&1; then
        xcrun stapler staple "$OUTPUT_PKG" >>"$NOTARY_LOG" 2>&1
        echo "Notarized and stapled $OUTPUT_PKG"
    else
        echo "ERROR: notarization failed, see $NOTARY_LOG" >&2
        exit 1
    fi
fi

if [ "$DIST" -eq 1 ]; then
    # done last so it picks up the notarization staple above, if any
    DIST_PKG="$DIST_DIR/$(basename "$OUTPUT_PKG")"
    cp "$OUTPUT_PKG" "$DIST_PKG"
    echo "Installer copied to $DIST_PKG"
fi
