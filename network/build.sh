#!/usr/bin/env bash
# Run as a normal user. Network privileges are only needed by run.py.
set -euo pipefail
cd "$(dirname "$0")"
here=$PWD
out=$(realpath -m "$1")
mkdir -p "$out"
src=$(mktemp -d)
trap 'rm -rf -- "$src"' EXIT
export CGO_ENABLED=1
# musl defaults to a small pthread stack. The C++ traversal has two
# 65 KiB subtree buffers in addition to the cgo and OpenSSL frames.
cxx=${CXX:-g++}
"$cxx" -std=c++17 -march=native -O3 -fPIC -c direct.cpp -o "$src/direct.o"
ar rcs "$src/libdirect.a" "$src/direct.o"
CGO_LDFLAGS="-L$src -ldirect -lstdc++ -lcrypto" go build -ldflags=-extldflags=-Wl,-z,stack-size=2097152 -o "$out/direct" wire.go direct.go
if [[ ${DIRECT_ONLY:-0} == 1 ]]; then exit 0; fi
get_repo() {
  local url=$1 revision=$2 path=$3
  if [[ ! -d "$path" ]]; then
    git init -q "$path"
    git -C "$path" fetch --depth=1 "$url" "$revision"
    git -C "$path" checkout -q --detach FETCH_HEAD
  fi
  test "$(git -C "$path" rev-parse HEAD)" = "$revision"
  git -C "$path" archive HEAD | tar -x -C "$4"
}
mkdir "$src/col" "$src/tap"
get_repo https://github.com/dedis/apir-code.git 7a7f2041bc1e0907ef089f8e8e55252ef7f18e0f "${APIR_SRC:-$out/apir-code}" "$src/col"
get_repo https://github.com/laurahetz/TAPIR.git d114f0d24c658c277aa6b11b6faf3f1677374c14 "${TAPIR_SRC:-$out/TAPIR}" "$src/tap"
cd "$src/col"
go build -mod=readonly -o "$out/colombo" "$here/wire.go" "$here/colombo.go"
cd "$src/tap"
# Keep just the types, interfaces and Merkle VC. Exclude the unrelated
# Pointproofs stack and the upstream multi-protocol factories.
mv pir allpir
mkdir pir
sed '/^\/\/ Enum for different PIR types/,$d' allpir/pir.go >pir/pir.go
cp allpir/apir_tapir.go pir/
mv modules/vc/pointproof.go .
sed -i '/case VC_PointProof:/,/return vc/d' modules/vc/vc.go
go build -mod=readonly -o "$out/tapir" "$here/wire.go" "$here/tapir.go"
if [[ ${SKIP_DPF:-0} != 1 ]]; then
  bash "$here/dpf.sh" "$out" "$here"
fi
