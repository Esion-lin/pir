#!/usr/bin/env bash
# Only the regular DPF and its transitive dependencies are needed.
# Called by build.sh in a temporary git archive of TAPIR.
set -euo pipefail
export CXX=${DPF_CXX:-clang++}
out=$1
here=$2
deps=${DPF_CACHE:-$out/deps}
mkdir -p "$deps"
fetch() {
  local path="$deps/$1.tar.gz"
  if [[ ! -f "$path" ]]; then
    curl -fLsS --retry 3 "https://codeload.github.com/$2/tar.gz/$3" -o "$path"
  fi
  echo "$4  $path" | sha256sum -c -
  mkdir "$1"
  tar xzf "$path" --strip-components=1 -C "$1"
}
fetch ote osu-crypto/libOTe a403ec37c6a32148648b7d8fd66dc35318d9f99d 0ed2b787a25feffa7df34d23449486f23fdaf09f0b57adf011a16583f95d60c9
fetch ct ladnir/cryptotools 56f85f6e5a270f6444701f286e34d9fac151c82b 076a435cb4926120a5beefcf110182d81e06c96e1d6f96704abd7508a00448fb
fetch coproto ladnir/coproto adcfcc47e86190fd26be49d37caefcff9020f6b9 2d35ce11511f3c705c436abe24a7be10d4b69b8f49bc50d44e3ccf27507920bc
fetch macoro ladnir/macoro 6869ffa31f9e94211815f9fc3921d2a924ab8646 df52bd380ee4ba704e615abf7574a9017733cf811cfaa0daa0f452a8d85a6225
fetch function2 Naios/function2 02ca99831de59c7c3a4b834789260253cace0ced d562a393dcc57cca69e4e57cbacc2a07a11384f6e77d4bd35f7146a07adbdf59
cmake -P "$here/config.cmake"
cp allpir/apir_dpf128.go pir/
# Replace only the hardcoded libOTe paths and link flags in the cgo preamble.
sed -i '/^#cgo /d' modules/osu_crypto/osu_dpf.go
flags="-std=c++20 -march=native -O3 -DNDEBUG -I$PWD/ct -I$PWD/ote -I$PWD/macoro -I$PWD/coproto -I$PWD/function2/include"
for f in ct/cryptoTools/{Common/{Defines,block,BitVector,Log},Crypto/{PRNG,AES}}.cpp coproto/coproto/{Common/{error_code,Util},Socket/SocketScheduler}.cpp; do
  echo "$f"
done | xargs -P 3 -n1 "${CXX:-g++}" $flags -fPIC -c
ar rcs libdpf.a ./*.o
CGO_CXXFLAGS="$flags" CGO_LDFLAGS="-L$PWD -ldpf -lstdc++" go build -mod=readonly -o "$out/dpf" "$here/wire.go" "$here/dpf.go"
