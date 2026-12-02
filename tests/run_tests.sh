#!/bin/bash
# usage: tests/run_tests.sh [path/to/grainofsalt]   (needs cryptominisat5 in PATH, or set CMS=path)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
bin=$(realpath "${1:-$root/build/grainofsalt}")
cms=${CMS:-cryptominisat5}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

# each CNF must be SAT under the true state from its .output, UNSAT with one state bit flipped
failed=0
for spec in "grain" "grain --init yes" "trivium" "bivium" "crypto1" "hitag2"; do
    set -- $spec
    cipher=$1; shift
    echo "== $spec"
    "$bin" --crypto "$root/ciphers/$cipher.cipher" "$@" --num 3 --probBits 0 --outname "$out/$cipher" > "$out/$cipher.log"
    for cnf in "$out/$cipher"-*.cnf; do
        awk '{print ($2 == "true") ? $1 : -$1}' "${cnf%.cnf}.output" > "$out/assump"
        awk 'NR == 1 {print -$1; next} {print}' "$out/assump" > "$out/flipped"
        sat=0; "$cms" --verb 0 --assump "$out/assump" "$cnf" > /dev/null || sat=$?
        unsat=0; "$cms" --verb 0 --assump "$out/flipped" "$cnf" > /dev/null || unsat=$?
        if [ "$sat" = 10 ] && [ "$unsat" = 20 ]; then
            echo "OK   $(basename "$cnf")"
        else
            echo "FAIL $(basename "$cnf") (true state: exit $sat, flipped: exit $unsat)"
            failed=1
        fi
    done
done
exit $failed
