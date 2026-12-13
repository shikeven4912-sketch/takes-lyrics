#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s "/path/to/Takes Lyrics.app"\n' "$0" >&2
    exit 2
fi

repo_dir=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
app=$1
extension="$app/Contents/PlugIns/Takes Lyrics.appex"

if [ ! -f "$extension/Contents/Info.plist" ]; then
    printf 'The AUv3 extension is missing from %s\n' "$app" >&2
    exit 1
fi

codesign --force --sign - --entitlements "$repo_dir/macos/TakesLyrics.entitlements" "$extension"
codesign --force --sign - --entitlements "$repo_dir/macos/TakesLyrics.entitlements" "$app"
codesign --verify --deep --strict "$app"
