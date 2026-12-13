#!/usr/bin/env bash
#
# Build OpenDJ in Release and pack it as an RPM for Fedora.
#
#   scripts/package-fedora.sh                 on Fedora: build here
#   scripts/package-fedora.sh --container     anywhere with Docker or Podman:
#                                             build inside a Fedora container
#   scripts/package-fedora.sh --container --fedora 43
#                                             ...for a particular release
#   scripts/package-fedora.sh --skip-tests    leave the tests out
#   scripts/package-fedora.sh --jobs N        parallel jobs (default: all)
#
# Leaves dist/opendj-<version>-1.fc<N>.x86_64.rpm. Install it with
#   sudo dnf install ./dist/opendj-*.rpm
# which also brings in the libraries it needs.
#
# The build goes in build-rpm/, so the everyday build/ is left alone, and it
# reuses the dependency sources already fetched into external/ when there are
# any. An RPM is built for one Fedora release; the file name says which.
#
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
use_container=0
fedora_release="latest"
run_tests=1
jobs=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --container)  use_container=1; shift ;;
        --fedora)     fedora_release="${2:?--fedora needs a release number}"; shift 2 ;;
        --skip-tests) run_tests=0; shift ;;
        --jobs)       jobs="${2:?--jobs needs a number}"; shift 2 ;;
        -h|--help)    sed -n '3,20p' "${BASH_SOURCE[0]}" | sed 's/^# \?//'; exit 0 ;;
        *)            echo "Unknown option: $1" >&2; exit 1 ;;
    esac
done

# ---------------------------------------------------------------------------
# In a container: copy the source in, run this script there, copy the RPM out.
# ---------------------------------------------------------------------------
if [[ $use_container -eq 1 ]]; then
    engine=""
    for candidate in podman docker; do
        if command -v "$candidate" >/dev/null 2>&1 && "$candidate" info >/dev/null 2>&1; then
            engine="$candidate"
            break
        fi
    done
    [[ -n "$engine" ]] || { echo "Neither Podman nor Docker is installed and running." >&2; exit 1; }

    # Git Bash on Windows would otherwise rewrite /work into a Windows path,
    # and Docker for Windows needs the host side spelled the Windows way.
    export MSYS_NO_PATHCONV=1
    host_dist="$repo_root/dist"
    mkdir -p "$host_dist"
    if command -v cygpath >/dev/null 2>&1; then
        host_dist="$(cygpath -w "$host_dist")"
    fi

    container="opendj-rpm-$$"
    trap '"$engine" rm -f "$container" >/dev/null 2>&1 || true' EXIT

    inner_args=()
    [[ $run_tests -eq 1 ]] || inner_args+=(--skip-tests)
    [[ -z "$jobs" ]] || inner_args+=(--jobs "$jobs")

    # The source goes in as a copy rather than a mount: the build writes into
    # it, and the build trees in external/ belong to the host's compiler.
    echo "Building in fedora:$fedora_release with $engine..."
    set +e
    tar -C "$repo_root" -cf - \
        --exclude=./.git --exclude='./build*' --exclude=./dist --exclude=./out \
        --exclude='./external/*-build' --exclude='./external/*-subbuild' . |
        "$engine" run -i --name "$container" "fedora:$fedora_release" bash -c \
            'mkdir -p /work && tar -xf - -C /work && /work/scripts/package-fedora.sh "$@"' \
            package-fedora "${inner_args[@]+"${inner_args[@]}"}"
    statuses=("${PIPESTATUS[@]}")
    set -e

    # GNU tar says 1 for "a file changed as we read it", which another build
    # writing into the tree at the same moment causes; only 2 is a failure.
    [[ ${statuses[0]} -le 1 ]] || { echo "Copying the source into the container failed." >&2; exit 1; }
    [[ ${statuses[1]} -eq 0 ]] || { echo "The build in the container failed." >&2; exit 1; }

    "$engine" cp "$container:/work/dist/." "$host_dist"
    ls -l "$repo_root"/dist/opendj-*.rpm
    exit 0
fi

# ---------------------------------------------------------------------------
# On Fedora itself.
# ---------------------------------------------------------------------------
[[ -f /etc/fedora-release ]] || {
    echo "This is not Fedora. Run with --container to build in a Fedora container." >&2
    exit 1
}

sudo=""
[[ $(id -u) -eq 0 ]] || sudo="sudo"

echo "Installing build dependencies..."
$sudo dnf install -y --setopt=install_weak_deps=False \
    gcc-c++ cmake ninja-build git pkgconf-pkg-config rpm-build \
    alsa-lib-devel pipewire-jack-audio-connection-kit-devel sqlite-devel libcurl-devel \
    freetype-devel fontconfig-devel \
    libX11-devel libXext-devel libXinerama-devel \
    libXrandr-devel libXcursor-devel libXcomposite-devel \
    mesa-libGL-devel mesa-libEGL-devel

build_dir="$repo_root/build-rpm"
jobs="${jobs:-$(nproc)}"

cmake_args=(
    -S "$repo_root" -B "$build_dir" -G Ninja
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX=/usr
    "-DFETCHCONTENT_BASE_DIR=$build_dir/_deps"
)

# Reuse sources that are already here rather than fetching them again.
for source in "$repo_root"/external/*-src; do
    [[ -d "$source" ]] || continue
    name="$(basename "$source" -src)"
    cmake_args+=("-DFETCHCONTENT_SOURCE_DIR_${name^^}=$source")
done

echo "Configuring..."
cmake "${cmake_args[@]}"

echo "Building with $jobs jobs..."
cmake --build "$build_dir" --parallel "$jobs"

if [[ $run_tests -eq 1 ]]; then
    ctest --test-dir "$build_dir" --output-on-failure
fi

echo "Packing..."
(cd "$build_dir" && cpack -G RPM)

mkdir -p "$repo_root/dist"
for rpm in "$build_dir"/opendj-*.rpm; do
    cp "$rpm" "$repo_root/dist/"
    (cd "$repo_root/dist" && sha256sum "$(basename "$rpm")" > "$(basename "$rpm").sha256")
    echo
    rpm -qip "$rpm"
    echo
    echo "Requires:"
    rpm -qpR "$rpm" | sed 's/^/  /'
    echo
    echo "Packed dist/$(basename "$rpm")"
done
