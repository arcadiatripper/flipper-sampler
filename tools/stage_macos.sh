#!/bin/bash
# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
# Stage a Universal beta package in a new directory without installing it.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
fail() { printf 'stage_macos: %s\n' "$*" >&2; exit 1; }
[ "$#" -eq 2 ] || fail 'expected BUILD NEW_DIRECTORY'
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$(cd "$1" && pwd)"
cache="$build/CMakeCache.txt"
version="$(sed -n 's/^project(flipper VERSION \([0-9.]*\)).*/\1/p' "$root/CMakeLists.txt")"
channel="$(sed -n 's/^set(FLIPPER_CHANNEL "\([^"]*\)").*/\1/p' "$root/CMakeLists.txt")"
product=flipper
id=com.tripper.flipper
grep -Fxq 'FLIPPER_MAC_LOCAL_UPGRADE:BOOL=ON' "$cache" || fail 'use FLIPPER_MAC_LOCAL_UPGRADE=ON'
[[ -n "$version" ]] && grep -Fxq "CMAKE_PROJECT_VERSION:STATIC=$version" "$cache" || fail 'version mismatch'
grep -Fxq 'CMAKE_BUILD_TYPE:STRING=Release' "$cache" || fail 'expected a Release build'
grep -Fxq 'FLIPPER_PUBLIC_UPDATES:BOOL=OFF' "$cache" || fail 'public updates must be off for the Beta'
cpus=(arm64 x86_64)
mkdir -- "$2" || fail 'use a new destination'
cd -- "$2"

stage_bundle() {
    local bundle="$product.$2" source="$build/flipper_artefacts/Release/$1/$product.$2"
    local resources="$bundle/Contents/Resources" cpu
    [[ -d "$source" && ! -L "$source" ]] || fail "missing or linked $bundle"
    local links
    links="$(find "$source" -type l -print)"
    [[ -z "$links" ]] || fail "links in $bundle"
    ditto "$source" "$bundle"
    local info="$bundle/Contents/Info.plist"
    [[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$info")" == "$id" &&
       "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$info")" == "$product" &&
       "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$info")" == "$version" ]] ||
       fail "unexpected product or version in $bundle"
    # Hosts need the numeric version. Keep the release channel in a separate, signed field.
    if /usr/libexec/PlistBuddy -c 'Print :TripperReleaseChannel' "$info" >/dev/null 2>&1; then
        [[ "$(/usr/libexec/PlistBuddy -c 'Print :TripperReleaseChannel' "$info")" == "${channel:-Stable}" ]] ||
            fail "unexpected channel in $bundle"
    else
        /usr/libexec/PlistBuddy -c "Add :TripperReleaseChannel string ${channel:-Stable}" "$info"
    fi
    mkdir -p "$resources"
    cp "$root/THIRD_PARTY_NOTICES.txt" "$root/LICENSE-AGPL.txt" "$resources/"
    cp "$root/LICENSE" "$resources/LICENSE-MIT-source.txt"
    codesign --force --sign - "$bundle"
    for cpu in "${cpus[@]}"; do
        codesign --verify --deep --strict --architecture "$cpu" "$bundle"
    done
    shasum -a 256 "$bundle/Contents/MacOS/$product" >> SHA256SUMS.txt
}

stage_bundle AU component
stage_bundle VST3 vst3
stage_bundle Standalone app
cp "$root/installer/install.command" "$root/LICENSE" "$root/LICENSE-AGPL.txt" "$root/THIRD_PARTY_NOTICES.txt" .
cp "$root/docs/INSTALL_mac.md" README.txt
chmod 755 install.command
shasum -a 256 -c SHA256SUMS.txt
