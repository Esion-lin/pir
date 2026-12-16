#!/bin/bash
set -eo pipefail
out=${1:?supply an output directory}
mkdir -p build "$out"
case "$(uname -m)" in arm64|aarch64) arch=-mcpu=native;; *) arch=-march=native;; esac
link=()
if [ "$(uname)" != Darwin ]; then link=(-lcrypto); fi
cc=${CXX:-c++}
"$cc" --version > "$out/compiler.txt"; uname -m >> "$out/compiler.txt"
echo "-std=c++17 -O3 $arch -Wall -Wextra" >> "$out/compiler.txt"
for target in example ipc; do
 "$cc" -std=c++17 -O3 "$arch" -Wall -Wextra "$target.cpp" "${link[@]}" -o "build/$target"
done
build/example > "$out/example.txt"
run_point(){
 echo "$1 x $2, $3 rounds" >&2
 build/ipc "$1" "$2" "$3" > "$out/point-$1-$2.csv"
}
for h in 18 20 22 24; do run_point "$((1<<h))" 32 "${TRIALS:-21}"; done
for pair in '16384 2048' '4096 32768' '512 65536' '512 1048576'; do
  run_point $pair "${LONG_TRIALS:-15}"
done
