#!/bin/sh
set -eu
tmp=$(mktemp -d "${TMPDIR:-/tmp}/emonesp-check.XXXXXXXX")
trap 'if [ -f "$tmp/check" ]; then unlink "$tmp/check"; fi; rmdir "$tmp"' EXIT
"${CXX:-c++}" -std=c++11 -O2 "$(dirname "$0")/image_check.cpp" -o "$tmp/check"
"$tmp/check" "$@"
