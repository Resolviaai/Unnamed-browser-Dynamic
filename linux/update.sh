#!/usr/bin/env bash
# Call with bash from anywhere inside the Linux working tree.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
cd -- "$root"
if [[ $EUID == 0 ]]; then
    echo "Run this helper as a normal desktop user." >&2
    exit 1
fi
pull=false
install=false
run=false
for option in "$@"; do
    case "$option" in
        --pull) pull=true ;;
        --install) install=true ;;
        --run) run=true ;;
        *) echo "Usage: bash linux/update.sh [--pull] [--install] [--run]" >&2; exit 2 ;;
    esac
done
if $pull; then
    branch=$(git branch --show-current)
    changes=$(git status --porcelain)
    if [[ $branch != main || -n $changes ]]; then
        echo "To pull, use a clean main checkout. Save local edits before updating." >&2
        exit 1
    fi
    git pull --ff-only origin main
fi
cmake -S linux -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/linux --parallel 2
ctest --test-dir build/linux --output-on-failure
if $install; then
    cmake --install build/linux --prefix "$HOME/.local"
fi
if $run; then
    exec ./build/linux/dynamic-browser
fi
