#!/bin/bash
# usage: tests/run_tests.sh [path/to/grainofsalt]   (needs python-sat)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
bin=$(realpath "${1:-$root/build/grainofsalt}")
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

# the binary reads cipher descriptions from the current directory
cd "$root/build"
while read -r cipher args; do
    echo "== $cipher $args"
    "$bin" --crypto "$cipher" $args --num 3 --probBits 0 --cnfDir "$out/$cipher" > "$out/$cipher.log"
    python3 "$root/tests/check_cnf.py" "$out/$cipher"
done <<EOF
grain   --outputs 160
trivium --outputs 200
bivium  --outputs 177
crypto1 --outputs 56 --karnaugh 8
hitag2  --outputs 56
EOF
