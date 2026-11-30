#!/usr/bin/env python3
# usage: check_cnf.py DIR -- each CNF must be SAT under the true state from its .output file, UNSAT with one bit flipped
import glob, os, sys
from pysat.formula import CNF
from pysat.solvers import Solver

cnfs = sorted(glob.glob(os.path.join(sys.argv[1], "*.cnf")))
if not cnfs:
    sys.exit(f"no CNF files in {sys.argv[1]}")

failed = 0
for f in cnfs:
    words = open(f[:-4] + ".output").read().split()
    state = [int(v) if b == "true" else -int(v) for v, b in zip(words[0::2], words[1::2])]
    flipped = [-state[0]] + state[1:]
    with Solver(name="cd19", bootstrap_with=CNF(from_file=f).clauses) as s:
        ok = state and s.solve(assumptions=state) and not s.solve(assumptions=flipped)
    print(("OK   " if ok else "FAIL ") + os.path.basename(f))
    failed += not ok
sys.exit(failed != 0)
