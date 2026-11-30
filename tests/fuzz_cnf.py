#!/usr/bin/env python3
# Differential fuzzer: random cipher descriptions + options -> CNF (directly, or ANF via Bosphorus), checked against an independent simulator.
# usage: fuzz_cnf.py BINARY --cms CRYPTOMINISAT5 [--bosphorus BOSPHORUS] [-j N] [--seed N] [--iters N] [--outdir DIR]
import argparse, glob, multiprocessing, os, random, shutil, stat, subprocess, sys, traceback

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


def cnf_vars(path):
    """the variables the CNF's clauses and XORs use"""
    used = set()
    for line in open(path):
        if line.strip() and line[0] not in "cp":
            used.update(abs(int(v)) for v in line.lstrip("x").split()[:-1])
    used.discard(0)
    return used


def cms(ctx, cnf, args=(), assumptions=None):
    """runs CryptoMiniSat: (True/False/None for SAT/UNSAT/unknown, [set of true vars per solution])"""
    cmd = [ctx["cms"], "--verb", "0", "--maxconfl", "200000"] + list(args)
    if assumptions:
        ctx["nquery"] += 1
        af = f"{ctx['stem']}-assump{ctx['nquery']}.txt"
        with open(af, "w") as f:
            f.write("".join(f"{l}\n" for l in assumptions))
        cmd += ["--assump", af]
    cmd.append(cnf)
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, timeout=ctx["timeout"]).stdout
    except subprocess.TimeoutExpired:
        return None, []
    sols, status = [], None
    for line in out.splitlines():
        if line.startswith("s SATISFIABLE"):
            sols.append(set())
            status = True
        elif line.startswith("s UNSATISFIABLE"):
            status = False if not sols else True
        elif line.startswith("v ") and sols:
            sols[-1].update(int(v) for v in line[2:].split() if int(v) > 0)
    return status, sols


class Failure(Exception):
    pass


class Encoding:
    """One CNF of an instance. bits[i][p] is SR i's state bit p in it:
    ("lit", var, inv), ("const", b) or ("free", key, inv)"""

    def __init__(self, name, cnf_path, bits, ctx):
        self.name, self.cnf, self.bits, self.ctx = name, cnf_path, bits, ctx
        self.used = cnf_vars(cnf_path)

    def assumptions(self, win):
        """None if win contradicts a constant or an equivalence between state bits"""
        lits, free = [], {}
        for i, vs in enumerate(self.bits):
            for p, e in enumerate(vs):
                b = win[i][p]
                if e[0] == "const" and e[1] != b:
                    return None
                if e[0] == "free" and free.setdefault(e[1], b ^ e[2]) != b ^ e[2]:
                    return None
                if e[0] == "lit" and e[1] in self.used:
                    lits.append(e[1] if b ^ e[2] else -e[1])
        return lits

    def sat_with(self, win):
        a = self.assumptions(win)
        if a is None:
            return False
        return cms(self.ctx, self.cnf, assumptions=a)[0]

    def enumerate(self, true_win, limit, rnd):
        """up to limit solutions that differ on the state; bits the CNF does not
        contain (eliminated by propagation) keep their true value"""
        sampling = sorted({e[1] for vs in self.bits for e in vs if e[0] == "lit" and e[1] in self.used})
        args = ["--maxsol", str(limit if sampling else 1)]
        if sampling:
            args += ["--sampling", ",".join(map(str, sampling))]
        status, sols = cms(self.ctx, self.cnf, args)
        if status is False:
            raise Failure(f"{self.name}: CNF is UNSAT")
        wins = []
        for model in sols:
            free = {}

            def value(e, b):
                if e[0] == "const":
                    return e[1]
                if e[0] == "free":
                    return free.setdefault(e[1], rnd.randint(0, 1)) ^ e[2]
                return ((e[1] in model) ^ e[2]) if e[1] in self.used else b

            wins.append([[value(e, true_win[i][p]) for p, e in enumerate(vs)] for i, vs in enumerate(self.bits)])
        return wins


def check(encs, c, true_win, shift, init, nout, rnd):
    """every encoding is satisfied by the true state; every solution of every encoding is a
    preimage of the keystream (independent simulator) and a solution of all the other encodings"""
    true_ks = c.keystream(true_win, shift, init, nout)
    found = []
    for e in encs:
        if e.sat_with(true_win) is False:
            raise Failure(f"{e.name}: true state does not satisfy the CNF")
        for win in e.enumerate(true_win, 8, rnd):
            if init:
                for i in range(c.nsr):
                    for p in c.fixed[i]:
                        if win[i][p] != true_win[i][p]:
                            raise Failure(f"{e.name}: model violates fixed bit sr{i}-{p}")
            if c.keystream(win, shift, init, nout) != true_ks:
                who = "simulators disagree (model == true state)" if win == true_win else "CNF admits a wrong state"
                raise Failure(f"{e.name}: {who}\nstate {win}\ntrue  {true_win}")
            found.append((e, win))
    for e in encs:
        for f, win in found:
            if f is not e and e.sat_with(win) is False:
                raise Failure(f"solution of {f.name} is not a solution of {e.name}\nstate {win}")


def read_state(path, c):
    out = open(path).read().split()
    if out == ["UNSAT"]:
        return None, None
    pairs = [(int(v), int(b == "true")) for v, b in zip(out[0::2], out[1::2])]
    if len(pairs) != sum(c.sizes):
        raise Failure(f"{path}: has {len(pairs)} state bits, expected {sum(c.sizes)}")
    win, vars_, k = [], [], 0
    for n in c.sizes:
        win.append([b for _, b in pairs[k:k + n]])
        vars_.append([v for v, _ in pairs[k:k + n]])
        k += n
    return win, vars_


def read_solmap(path):
    """Bosphorus --solmap: the last line about a variable wins, as in its scripts/map_solution.py"""
    m = {}
    for line in open(path):
        t = line.split()
        if not t:
            continue
        if t[0] == "Internal-ANF-var":
            m[int(t[1])] = ("cnf", int(t[4]))
        elif t[0] == "ANF-var-val":
            m[int(t[1])] = ("set", int(t[3] == "l_True"))
        elif t[0] == "must-set-ANF-var-to-any":
            m.setdefault(int(t[1]), ("any",))
        elif t[0] == "ANF-var":
            m[int(t[1])] = ("prop", int(t[4]), int(t[6]))
    return m


def resolve(m, v, inv=0, depth=0):
    if depth > len(m) + 1:
        raise Failure(f"solmap has a replacement cycle through ANF var {v}")
    e = m.get(v, ("any",))
    if e[0] == "cnf":
        return ("lit", e[1] + 1, inv)
    if e[0] == "set":
        return ("const", e[1] ^ inv)
    if e[0] == "prop":
        return resolve(m, e[1], inv ^ e[2], depth + 1)
    return ("free", v, inv)


def bosphorus_args(rnd):
    a = ["--simplify", str(rnd.choice([0, 1])), "--xorcls", str(rnd.choice([0, 0, 1]))]
    for opt, vals, p in [("--xormaxlen", [0, 3, 4, 6], .3), ("--cutnum", [3, 4, 5, 6, 8], .3),
                         ("--karn", [0, 4, 8, 12], .3), ("--partner", [0, 1], .3),
                         ("--factor", [0, 1], .3), ("--quadsplit", [0, 2, 4], .2),
                         ("--karncluster", [0, 6, 10], .2)]:
        if rnd.random() < p:
            a += [opt, str(rnd.choice(vals))]
    return a


def unique_file(outdir, prefix, suffix):
    """create outdir/prefix_N+suffix atomically (O_EXCL), so parallel fuzzers never share a file"""
    n = 1
    while True:
        path = os.path.join(outdir, f"{prefix}_{n}{suffix}")
        try:
            os.close(os.open(path, os.O_CREAT | os.O_EXCL, stat.S_IREAD | stat.S_IWRITE))
            return path
        except FileExistsError:
            n += 1


def run_one(binary, rnd, stem, ctx, bosphorus):
    """stem: unique path prefix; every file of this run starts with it"""
    c = Cipher(rnd)
    c.write(stem + ".cipher")

    init = c.init_clock
    args = ["--crypto", stem + ".cipher", "--num", "2", "--seed", str(rnd.randrange(1 << 30)), "--outname", stem]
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
    fmt = rnd.choice(["both", "both", "anf"]) if bosphorus else rnd.choice(["cnf", "cnf", "both"])
    args += ["--format", fmt]

    cmd = [binary] + args
    ctx["cmds"].append(cmd)
    try:
        res = subprocess.run(cmd, capture_output=True, text=True, timeout=ctx["timeout"])
    except subprocess.TimeoutExpired:
        raise Failure("timeout")
    if res.returncode != 0:
        raise Failure(f"exit code {res.returncode}\n{res.stdout[-2000:]}\n{res.stderr[-2000:]}")
    if ctx["wasm"]:
        compare_wasm(ctx, stem, args)

    checked = 0
    for k in (1, 2):
        base = f"{stem}-{k}"
        state_file = base + (".output" if os.path.exists(base + ".cnf") else ".anf.output")
        true_win, vars_ = read_state(state_file, c)
        if true_win is None:
            continue
        name = os.path.basename(base)
        encs = []
        if os.path.exists(base + ".cnf"):
            encs.append(Encoding(name + ".cnf", base + ".cnf", [[("lit", v, 0) for v in vs] for vs in vars_], ctx))
        if bosphorus and os.path.exists(base + ".anf"):
            _, anf_vars = read_state(base + ".anf.output", c)
            bcmd = [bosphorus, base + ".anf", base + ".bos.cnf", "--solmap", base + ".map",
                    "--verb", "0"] + bosphorus_args(rnd)
            ctx["cmds"].append(bcmd)
            try:
                res = subprocess.run(bcmd, capture_output=True, text=True, timeout=ctx["timeout"])
            except subprocess.TimeoutExpired:
                raise Failure(f"{name}.anf: bosphorus timeout")
            if res.returncode != 0:
                raise Failure(f"{name}.anf: bosphorus exit code {res.returncode}\n{res.stdout[-2000:]}\n{res.stderr[-2000:]}")
            m = read_solmap(base + ".map")
            encs.append(Encoding(name + ".anf via bosphorus", base + ".bos.cnf",
                                 [[resolve(m, v) for v in vs] for vs in anf_vars], ctx))
        check(encs, c, true_win, shift, init, nout, rnd)
        checked += len(encs)
    return checked


def compare_wasm(ctx, stem, args):
    """the WebAssembly build must write the same files as the native one"""
    rest = [x for i, x in enumerate(args) if args[i] not in ("--crypto", "--outname")
            and (i == 0 or args[i - 1] not in ("--crypto", "--outname"))]
    wcmd = ["node", os.path.join(os.path.dirname(os.path.abspath(__file__)), "run_wasm.mjs"),
            ctx["wasm"], stem + ".cipher", stem + ".wasm", "--"] + rest
    ctx["cmds"].append(wcmd)
    try:
        res = subprocess.run(wcmd, capture_output=True, text=True, timeout=ctx["timeout"])
    except subprocess.TimeoutExpired:
        raise Failure("wasm timeout")
    if res.returncode != 0:
        raise Failure(f"wasm exit code {res.returncode}\n{res.stderr[-2000:]}")
    strip = lambda f: [l for l in open(f) if not l.startswith("c original command line")]
    native = sorted(os.path.basename(f)[len(os.path.basename(stem)) + 1:] for f in glob.glob(glob.escape(stem) + "-*"))
    wasm = sorted(f[2:] for f in os.listdir(stem + ".wasm"))
    if native != wasm:
        raise Failure(f"wasm wrote {wasm}, native {native}")
    for f in native:
        if strip(f"{stem}-{f}") != strip(f"{stem}.wasm/x-{f}"):
            raise Failure(f"wasm and native differ in {os.path.basename(stem)}-{f}")


def worker(a, w, results):
    nfail = ncnf = 0
    for it in range(w, a.iters, a.j):
        rnd = random.Random(a.seed * 1000003 + it)
        stem = unique_file(a.outdir, "fuzz", ".txt")[:-4]
        ctx = {"cmds": [], "timeout": a.timeout, "cms": a.cms, "stem": stem, "nquery": 0, "wasm": a.wasm}
        try:
            ncnf += run_one(a.binary, rnd, stem, ctx, a.bosphorus)
            shutil.rmtree(stem + ".cipher", ignore_errors=True)
            shutil.rmtree(stem + ".wasm", ignore_errors=True)
            for f in glob.glob(glob.escape(stem) + "-*") + [stem + ".txt"]:
                os.unlink(f)
        except Exception as e:
            nfail += 1
            msg = e.args[0] if isinstance(e, Failure) else "fuzzer exception\n" + traceback.format_exc()
            repro = "".join(" ".join(c) + "\n" for c in ctx["cmds"])
            open(stem + ".txt", "w").write(f"seed {a.seed} iteration {it}\n{msg}\n\n{repro}")
            print(f"FAIL {stem}.txt: {msg.splitlines()[0]}", flush=True)
    results.put((ncnf, nfail))


def physical_cores():
    try:
        cores = set()
        phys = None
        for line in open("/proc/cpuinfo"):
            if line.startswith("physical id"):
                phys = line.split(":")[1].strip()
            elif line.startswith("core id"):
                cores.add((phys, line.split(":")[1].strip()))
        return len(cores) or os.cpu_count()
    except OSError:
        return os.cpu_count()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--cms", required=True, help="cryptominisat5 binary, used for all solving")
    ap.add_argument("--bosphorus", help="also convert the ANF with this Bosphorus binary and check its CNF")
    ap.add_argument("--wasm", help="also run this grainofsalt.js (WebAssembly build, via node) and require identical output")
    ap.add_argument("-j", type=int, default=min(16, physical_cores()), help="parallel workers (default: physical cores, at most 16)")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--iters", type=int, default=100, help="iterations over all workers")
    ap.add_argument("--outdir", default="fuzz-out", help="shared by all workers; failing runs keep their files here")
    ap.add_argument("--timeout", type=float, default=10, help="seconds before a grainofsalt or Bosphorus run counts as hung")
    a = ap.parse_args()
    a.binary = os.path.abspath(a.binary)
    a.cms = shutil.which(a.cms) or os.path.abspath(a.cms)
    a.bosphorus = os.path.abspath(a.bosphorus) if a.bosphorus else None
    a.wasm = os.path.abspath(a.wasm) if a.wasm else None
    a.outdir = os.path.abspath(a.outdir)
    os.makedirs(a.outdir, exist_ok=True)

    results = multiprocessing.Queue()
    procs = [multiprocessing.Process(target=worker, args=(a, w, results)) for w in range(a.j)]
    for p in procs:
        p.start()
    totals = [results.get() for _ in procs]
    for p in procs:
        p.join()
    ncnf, nfail = sum(t[0] for t in totals), sum(t[1] for t in totals)
    print(f"seed={a.seed}: {a.iters} ciphers on {a.j} workers, {ncnf} CNFs checked, {nfail} failures")
    sys.exit(nfail != 0)


if __name__ == "__main__":
    main()
