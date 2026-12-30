#!/usr/bin/env bash

# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeff Curless
# See the LICENSE file in the project root for the full license text.

# Run every check for sysmon: build with warnings as errors, the tests, and
# clang-tidy (about a minute and a half on a Pi 5).
#
# Usage:  ./run_tests.sh [ctest args...]
#   e.g.  ./run_tests.sh -R rollingchart
#
# The build goes in build/.  Tests and clang-tidy both run even if the other
# fails; the script exits non-zero if anything failed or isn't installed.

set -u

cd "$(dirname "$(readlink -f "$0")")" || exit 1

jobs=$(nproc)
failed=()

run() {
    local name=$1; shift
    printf '\n==== %s ====\n' "$name"
    if "$@"; then
        printf '%s: OK\n' "$name"
    else
        printf '%s: FAILED\n' "$name"
        failed+=("$name")
    fi
}

build() {
    cmake -B build -DBUILD_TESTING=ON -DSYSMON_WERROR=ON >/dev/null && cmake --build build -j "$jobs"
}

tidy() {
    printf '%s\n' src/*.cpp icons/*.cpp | xargs -P "$jobs" -n 1 clang-tidy -p build --quiet 2>/dev/null
}

run build build
if [ ${#failed[@]} -ne 0 ]; then
    echo "Failed: build"
    exit 1
fi

run tests ctest --test-dir build -j "$jobs" --output-on-failure "$@"

if command -v clang-tidy >/dev/null; then
    run clang-tidy tidy
else
    printf '\n==== clang-tidy ====\nclang-tidy is not installed (sudo apt install clang-tidy)\n'
    failed+=(clang-tidy)
fi

printf '\n==== Summary ====\n'
if [ ${#failed[@]} -eq 0 ]; then
    echo "All checks passed."
    exit 0
fi
echo "Failed: ${failed[*]}"
exit 1
