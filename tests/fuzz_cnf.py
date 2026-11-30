#!/usr/bin/env python3
# Differential fuzzer: random cipher descriptions + options -> CNF, checked against an independent simulator.
# usage: fuzz_cnf.py BINARY [--seed N] [--iters N] [--failures DIR]
import argparse, os, random, shutil, subprocess, sys, tempfile, traceback
from pysat.formula import IDPool
from pysat.solvers import Solver

sys.setrecursionlimit(100000)


class Cipher:
    def __init__(self, rnd):
        r = rnd
        self.nsr = r.choice([1, 1, 2, 2, 3])
        self.sizes = [r.randint(3, 14) for _ in range(self.nsr)]
        self.nfilt = r.choice([0, 0, 1, 2])
        # base-shift reverses feedback backwards in time: forbid index-0 refs (other than the
        # mandatory linear srI-0) and filters in feedback, so the reversal is well-founded
        self.shiftable = r.random() < 0.35
        self.init_clock = 0 if self.shiftable or r.random() < 0.5 else r.randint(1, 24)
        self.lfsr = [r.random() < 0.3 for _ in range(self.nsr)]
        self.filters = [self.rand_func(r, r.randint(1, 4), filt_max=k) for k in range(self.nfilt)]
        self.fb = [self.rand_feedback(r, i) for i in range(self.nsr)]
        self.fb_init = [self.rand_feedback(r, i, extra=True) for i in range(self.nsr)] if self.init_clock else None
        self.output = self.rand_func(r, r.randint(1, 6), filt_max=self.nfilt)
        self.fixed = [dict() for _ in range(self.nsr)]  # pos -> None (tweakable) / 0 / 1
        self.ranges = {"tweakable": [], "one_out": [], "zero_out": []}
        if self.init_clock:
            for i in range(self.nsr):
                for kind, val in [("tweakable", None), ("one_out", 1), ("zero_out", 0)]:
                    n = r.randint(1, 4)
                    if r.random() < 0.5 or n >= self.sizes[i]:
                        continue
                    lo = r.randrange(self.sizes[i] - n + 1)
                    if any(p in self.fixed[i] for p in range(lo, lo + n)):
                        continue
                    for p in range(lo, lo + n):
                        self.fixed[i][p] = val
                    self.ranges[kind].append((i, lo, lo + n - 1))

    def rand_elem(self, r, filt_max, no_zero=False):
        if filt_max and r.random() < 0.25:
            return ("f", r.randrange(filt_max), 0)
        j = r.randrange(self.nsr)
        return ("sr", j, r.randrange(1 if no_zero else 0, self.sizes[j]))

    def rand_mono(self, r, filt_max, no_zero=False):
        deg = r.choice([1, 1, 2, 2, 2, 3])
        mono = [self.rand_elem(r, filt_max, no_zero) for _ in range(deg)]
        if r.random() < 0.05:
            mono.append(mono[0])
        return mono

    def rand_func(self, r, n, filt_max, no_zero=False):
        f = [self.rand_mono(r, filt_max, no_zero) for _ in range(n)]
        if r.random() < 0.08:
            f.append(f[0])
        if r.random() < 0.15:
            f.append("x")
        return f

    def rand_feedback(self, r, i, extra=False):
        lin = [("sr", i, 0)]
        if self.lfsr[i] and not extra:
            taps = r.sample(range(1, self.sizes[i]), min(self.sizes[i] - 1, r.randint(1, 4)))
            return [lin] + [[("sr", i, t)] for t in taps]
        rest = self.rand_func(r, r.randint(1, 5), 0 if self.shiftable else self.nfilt, no_zero=self.shiftable)
        rest = [m for m in rest if m == "x" or m != lin]
        return [lin] + rest

    def write(self, d):
        fd = os.path.join(d, "functions")
        for i in range(self.nsr):
            os.makedirs(os.path.join(fd, f"sr{i}"))
        rng = lambda kind: ",".join(f"sr{i}-{lo}...{hi}" for i, lo, hi in self.ranges[kind])
        lin_norm = ",".join(str(i) for i in range(self.nsr) if self.lfsr[i])
        with open(os.path.join(d, "config"), "w") as f:
            f.write(f"sr_size = {','.join(map(str, self.sizes))}\n"
                    f"linearizable_sr_during_init =\n"
                    f"linearizable_sr_during_norm = {lin_norm}\n"
                    f"filters = {self.nfilt}\n"
                    f"init_clock = {self.init_clock}\n"
                    f"tweakable = {rng('tweakable')}\n"
                    f"one_out = {rng('one_out')}\n"
                    f"zero_out = {rng('zero_out')}\n")
        put = lambda path, func: open(os.path.join(fd, path), "w").write(
            "".join("x\n" if m == "x" else " ".join(f"sr{j}-{x}" if t == "sr" else f"f{j}" for t, j, x in m) + "\n"
                    for m in func))
        put("output.txt", self.output)
        for k, func in enumerate(self.filters):
            put(f"f{k}.txt", func)
        for i in range(self.nsr):
            put(f"sr{i}/feedback.txt", self.fb[i])
            if self.fb_init:
                put(f"sr{i}/feedback_init.txt", self.fb_init[i])

    def keystream(self, window, shift, init, nout):
        """window[i] = bits at positions shift..shift+size-1 of SR i; returns the output bits"""
        memo = {}

        def ev(func, t):
            v = 0
            for m in func:
                if m == "x":
                    v ^= 1
                    continue
                p = 1
                for typ, j, x in m:
                    p &= sr(j, x + t) if typ == "sr" else filt(j, t)
                v ^= p
            return v

        def filt(k, t):
            if ("f", k, t) not in memo:
                memo[("f", k, t)] = ev(self.filters[k], t)
            return memo[("f", k, t)]

        def sr(i, p):
            key = ("sr", i, p)
            if key not in memo:
                n = self.sizes[i]
                if shift <= p < shift + n:
                    memo[key] = window[i][p - shift]
                elif p >= shift + n:
                    t = p - n
                    memo[key] = ev(self.fb_init[i] if t < init else self.fb[i], t)
                else:  # fb = sr_i[t] ^ g  =>  sr_i[t] = sr_i[t+n] ^ g
                    memo[key] = sr(i, p + n) ^ ev(self.fb[i][1:], p)
            return memo[key]

        return [ev(self.output, t) for t in range(init, init + nout)]


def load_cnf(path):
    """CNF with CryptoMiniSat 'x' lines (XOR of literals = true) Tseitin-encoded"""
    clauses, xors, nv = [], [], 0
    for line in open(path):
        if not line or line[0] in "cp\n":
            continue
        if line[0] == "x":
            lits = [int(v) for v in line[1:].split()[:-1]]
            xors.append(lits)
        else:
            clauses.append([int(v) for v in line.split()[:-1]])
    for c in clauses + xors:
        for l in c:
            nv = max(nv, abs(l))
    used = {abs(l) for c in clauses + xors for l in c}
    pool = IDPool(start_from=nv + 1)
    for lits in xors:
        rhs = 1
        vs = []
        for l in lits:
            if l < 0:
                rhs ^= 1
            vs.append(abs(l))
        if not vs:
            clauses.append([])
            continue
        acc = vs[0]
        for v in vs[1:]:
            n = pool.id()
            clauses += [[-n, acc, v], [-n, -acc, -v], [n, -acc, v], [n, acc, -v]]
            acc = n
        clauses.append([acc] if rhs else [-acc])
    return clauses, used


class Failure(Exception):
    pass


def run_one(binary, rnd, workdir, ctx):
    c = Cipher(rnd)
    cdir = os.path.join(workdir, "fz")
    shutil.rmtree(cdir, ignore_errors=True)
    c.write(cdir)

    init = c.init_clock
    args = ["--crypto", "fz", "--num", "2", "--seed", str(rnd.randrange(1 << 30)), "--cnfDir", "out"]
    if init and rnd.random() < 0.3:
        args += ["--init", "no"]
        init = 0
    total = sum(c.sizes)
    nout = rnd.randint(max(1, total // 2), 2 * total + 4)
    args += ["--outputs", str(nout)]
    shift = 0
    if c.shiftable and init == 0 and rnd.random() < 0.7 and nout > 1:
        shift = rnd.randint(1, nout - 1)
        args += ["--base-shift", ",".join([str(shift)] * c.nsr)]
    if rnd.random() < 0.5:
        args += ["--karnaugh", str(rnd.randint(2, 8))]
    if rnd.random() < 0.4:
        args += ["--xorcut", str(rnd.randint(3, 10))]
    free_bits = total - (sum(len(f) for f in c.fixed) if init else 0)
    if rnd.random() < 0.2 and free_bits > 0:
        args += ["--probBits", str(rnd.randint(1, min(3, free_bits)))]
    for flag, p in [("--noextmonomials", .3), ("--nopropagate", .3), ("--linearize", .3),
                    ("--permutateVars", .3), ("--permutateClauses", .3), ("--xorclauses", .3)]:
        if rnd.random() < p:
            args.append(flag)

    outdir = os.path.join(workdir, "out")
    shutil.rmtree(outdir, ignore_errors=True)
    cmd = ctx["cmd"] = [binary] + args
    try:
        res = subprocess.run(cmd, cwd=workdir, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        raise Failure("timeout")
    if res.returncode != 0:
        raise Failure(f"exit code {res.returncode}\n{res.stdout[-2000:]}\n{res.stderr[-2000:]}")

    checked = 0
    for fn in sorted(os.listdir(outdir)):
        if not fn.endswith(".cnf"):
            continue
        out = open(os.path.join(outdir, fn[:-4] + ".output")).read().split()
        if out == ["UNSAT"]:
            continue
        pairs = [(int(v), b == "true") for v, b in zip(out[0::2], out[1::2])]
        if len(pairs) != total:
            raise Failure(f"{fn}: .output has {len(pairs)} state bits, expected {total}")
        true_win, varmap, k = [], [], 0
        for i in range(c.nsr):
            true_win.append([int(b) for _, b in pairs[k:k + c.sizes[i]]])
            varmap.append([v for v, _ in pairs[k:k + c.sizes[i]]])
            k += c.sizes[i]
        true_ks = c.keystream(true_win, shift, init, nout)
        clauses, used = load_cnf(os.path.join(outdir, fn))
        with Solver(name="cd19", bootstrap_with=clauses) as s:
            s.conf_budget(200000)
            r = s.solve_limited(assumptions=[v if b else -v for v, b in pairs if v in used])
            if r is False:
                raise Failure(f"{fn}: true state does not satisfy the CNF")
            for n in range(4):
                s.conf_budget(200000)
                r = s.solve_limited()
                if r is None or (r is False and n > 0):
                    break
                if r is False:
                    raise Failure(f"{fn}: CNF is UNSAT")
                model = set(l for l in s.get_model() if l > 0)
                win = [[(1 if v in model else 0) if v in used else
                        (c.fixed[i].get(p) if c.fixed[i].get(p) is not None and init else true_win[i][p])
                        for p, v in enumerate(varmap[i])] for i in range(c.nsr)]
                if init:
                    for i in range(c.nsr):
                        for p in c.fixed[i]:
                            if win[i][p] != true_win[i][p]:
                                raise Failure(f"{fn}: model violates fixed bit sr{i}-{p}")
                ks = c.keystream(win, shift, init, nout)
                if ks != true_ks:
                    who = "simulators disagree (model == true state)" if win == true_win else "CNF admits a wrong state"
                    raise Failure(f"{fn}: {who}\nstate {win}\ntrue  {true_win}")
                block = [-v if v in model else v for vs in varmap for v in vs if v in used]
                if not block:
                    break
                s.add_clause(block)
        checked += 1
    return checked


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--iters", type=int, default=100)
    ap.add_argument("--failures", default="fuzz-failures")
    a = ap.parse_args()
    binary = os.path.abspath(a.binary)
    nfail = ncnf = 0
    with tempfile.TemporaryDirectory() as workdir:
        for it in range(a.iters):
            rnd = random.Random(a.seed * 1000003 + it)
            ctx = {"cmd": []}
            try:
                ncnf += run_one(binary, rnd, workdir, ctx)
            except Exception as e:
                msg = e.args[0] if isinstance(e, Failure) else "fuzzer exception\n" + traceback.format_exc()
                cmd = ctx["cmd"]
                nfail += 1
                dst = os.path.join(a.failures, f"seed{a.seed}-it{it}")
                shutil.rmtree(dst, ignore_errors=True)
                shutil.copytree(workdir, dst)
                open(os.path.join(dst, "README"), "w").write(f"{msg}\n\ncd {dst} && {' '.join(cmd)}\n")
                print(f"FAIL seed={a.seed} it={it}: {msg.splitlines()[0]}", flush=True)
    print(f"seed={a.seed}: {a.iters} ciphers, {ncnf} CNFs checked, {nfail} failures")
    sys.exit(nfail != 0)


if __name__ == "__main__":
    main()
