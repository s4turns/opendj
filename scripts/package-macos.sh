#!/bin/bash
#
# Build OpenDJ in Release for Apple Silicon and Intel, and pack it into a disk
# image with the usual drag-to-Applications layout.
#
#   scripts/package-macos.sh
#   scripts/package-macos.sh --arch arm64 --onnxruntime ~/onnxruntime-osx-arm64-1.31.0
#
# Any option is passed on to build-macos.sh, so --arch, --onnxruntime,
# --openvino, --deployment-target and --clean all work here; the default is a
# universal build. Leaves dist/OpenDJ-<version>-macos-<arch>.dmg.
#
# The app is signed ad hoc, not with a Developer ID, and is not notarized, so
# the first launch has to be approved: Control-click the app, choose Open, then
# Open again. With an Apple Developer ID, set OPENDJ_SIGN_IDENTITY to its name
# ("Developer ID Application: ...") and the app and image are signed with it;
# notarizing is then `xcrun notarytool submit <dmg> --wait` and
# `xcrun stapler staple <dmg>`.
#
set -euo pipefail

fail() { echo "Error: $*" >&2; exit 1; }

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ "$(uname -s)" == Darwin ]] || fail "This script requires macOS."

architecture="universal"
onnxruntime_dir=""
build_args=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch) [[ $# -ge 2 ]] || fail "--arch needs a value."; architecture="$2"; shift 2 ;;
        --onnxruntime) [[ $# -ge 2 ]] || fail "--onnxruntime needs a value."
            onnxruntime_dir="$2"; build_args+=("$1" "$2"); shift 2 ;;
        --release|--debug|--run|--test) fail "$1 is decided by this script." ;;
        -h|--help) sed -n '3,20p' "${BASH_SOURCE[0]}" | sed 's/^# \?//'; exit 0 ;;
        *) build_args+=("$1"); shift ;;
    esac
done

version="$(sed -n 's/^[[:space:]]*VERSION[[:space:]]\{1,\}\([0-9][0-9.]*\).*/\1/p' "$repo_root/CMakeLists.txt" | head -n 1)"
[[ -n "$version" ]] || fail "Could not read the version from CMakeLists.txt."

"$repo_root/scripts/build-macos.sh" --release --test --arch "$architecture" ${build_args[@]+"${build_args[@]}"}

app="$repo_root/build-macos/$architecture/Release/OpenDJ_artefacts/Release/OpenDJ.app"
[[ -d "$app" ]] || fail "The build finished but $app is not there."

name="OpenDJ-$version-macos-$architecture"
dist="$repo_root/dist"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT

ditto "$app" "$stage/OpenDJ.app"

# ONNX Runtime is MIT licensed, which asks that its notice goes wherever the
# library does: into the app, which is what people keep, and beside it on the
# disk image, where they can see it. Before signing, as the app changes.
licences=()
if [[ -n "$onnxruntime_dir" ]]; then
    for notice in LICENSE ThirdPartyNotices.txt; do
        [[ -f "$onnxruntime_dir/$notice" ]] || fail "ONNX Runtime in $onnxruntime_dir has no $notice to pack with it."
    done
    notices="$stage/OpenDJ.app/Contents/Resources/Licences/ONNX Runtime"
    mkdir -p "$notices"
    cp "$onnxruntime_dir/LICENSE" "$notices/LICENSE.txt"
    cp "$onnxruntime_dir/ThirdPartyNotices.txt" "$notices/ThirdPartyNotices.txt"
    licences+=("$notices")
fi

if [[ -n "${OPENDJ_SIGN_IDENTITY:-}" ]]; then
    # Hardened runtime, which notarizing requires, with the one exception the
    # app needs: the microphone, for the mic mixer and broadcasts.
    entitlements="$stage/entitlements.plist"
    cat > "$entitlements" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>com.apple.security.device.audio-input</key>
    <true/>
</dict>
</plist>
PLIST
    codesign --force --deep --options runtime --timestamp \
        --entitlements "$entitlements" --sign "$OPENDJ_SIGN_IDENTITY" "$stage/OpenDJ.app"
    rm "$entitlements"
else
    codesign --force --deep --sign - "$stage/OpenDJ.app"
fi
codesign --verify --deep --strict "$stage/OpenDJ.app"

ln -s /Applications "$stage/Applications"
cp "$repo_root/LICENSE" "$stage/LICENSE.txt"
if [[ ${#licences[@]} -gt 0 ]]; then
    mkdir -p "$stage/Licences"
    cp -R "${licences[@]}" "$stage/Licences/"
fi

mkdir -p "$dist"
dmg="$dist/$name.dmg"
rm -f "$dmg"
hdiutil create -volname "OpenDJ $version" -srcfolder "$stage" -fs HFS+ -format UDZO -ov "$dmg"

if [[ -n "${OPENDJ_SIGN_IDENTITY:-}" ]]; then
    codesign --sign "$OPENDJ_SIGN_IDENTITY" --timestamp "$dmg"
fi

(cd "$dist" && shasum -a 256 "$name.dmg" > "$name.dmg.sha256")
echo "Packed $dmg ($(du -h "$dmg" | cut -f1))"
