#!/bin/bash
set -eo pipefail
out=${1:?supply an output directory}
mkdir -p build "$out"
case "$(uname -m)" in arm64|aarch64) arch=-mcpu=native;; *) arch=-march=native;; esac
link=()
if [ "$(uname)" != Darwin ]; then link=(-lcrypto); fi
for mode in native san portable; do
case $mode in
 native) flags=(-O3 "$arch");;
 san) flags=(-O1 "$arch" -fsanitize=address,undefined -fno-omit-frame-pointer);;
 portable) flags=(-O2 -DPORTABLE);;
esac
"${CXX:-c++}" -std=c++17 -Wall -Wextra "${flags[@]}" check.cpp "${link[@]}" -o build/test-$mode
build/test-$mode > "$out/check-$mode.txt"
cat "$out/check-$mode.txt"
done
