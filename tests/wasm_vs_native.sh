#!/bin/bash
# usage: tests/wasm_vs_native.sh NATIVE_GRAINOFSALT WASM_GRAINOFSALT.js -- outputs must be byte-identical
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
native=$(realpath "$1")
wasm=$(realpath "$2")
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

one() {
    local tag=$1 cipher=$2; shift 2
    "$native" --crypto "$root/ciphers/$cipher.cipher" --outname "$out/$tag-native/x" "$@" > /dev/null
    node "$root/tests/run_wasm.mjs" "$wasm" "$root/ciphers/$cipher.cipher" "$out/$tag-wasm" -- "$@"
    for d in native wasm; do
        for f in "$out/$tag-$d"/*; do grep -v "^c original command line" "$f" > "$f.cmp"; done
    done
    local n=0 bad=0
    for f in "$out/$tag-native"/*.cmp; do
        n=$((n + 1))
        cmp -s "$f" "$out/$tag-wasm/$(basename "$f")" || bad=1
    done
    if [ "$n" -gt 0 ] && [ "$bad" = 0 ] && [ "$(ls "$out/$tag-wasm"/*.cmp | wc -l)" = "$n" ]; then
        echo "OK   $tag ($n files)"
    else
        echo "FAIL $tag"
        return 1
    fi
}
export -f one
export root native wasm out

xargs -P "$(lscpu -p=core | grep -v '^#' | sort -u | wc -l)" -L 1 bash -c 'one "$@"' _ <<EOF
g1 grain --outputs 160 --probBits 70 --num 2 --format both
g2 grain --outputs 100 --init yes --probBits 0 --num 2 --format both
t1 trivium --outputs 200 --probBits 155 --xorclauses --num 2 --format both
b1 bivium --outputs 177 --probBits 56 --linearize --base-shift 20,20 --num 2 --format both
c1 crypto1 --outputs 56 --karnaugh 8 --probBits 10 --permutateVars --permutateClauses --seed 5 --num 2 --format both
h1 hitag2 --outputs 56 --probBits 18 --debug --noextmonomials --nopropagate --xorcut 4 --format both
EOF
