#!/usr/bin/env python3
# Differential fuzzer: random cipher descriptions + options -> CNF (directly, or ANF via Bosphorus), checked against an independent simulator.
# usage: fuzz_cnf.py BINARY --cms CRYPTOMINISAT5 [--bosphorus BOSPHORUS] [-j N] [--seed N] [--iters N] [--outdir DIR]
import argparse, glob, multiprocessing, os, random, re, shutil, stat, subprocess, sys, traceback

sys.setrecursionlimit(100000)
BAD_INPUT_RATE = 0.15  # runs with one deliberate mistake, that must end in an error


class Cipher:
    def __init__(self, rnd):
        r = rnd
        self.nsr = r.choice([1, 1, 2, 2, 3])
        self.sizes = [r.randint(3, 14) for _ in range(self.nsr)]
        self.nfilt = r.choice([0, 0, 1, 2])
        # base-shift reverses feedback backwards in time: forbid index-0 refs (other than the
        # mandatory linear srI-0) and filters in feedback, so the reversal is well-founded
        self.shiftable = r.random() < 0.35
        self.init_clock = 0 if r.random() < 0.5 else r.randint(1, 24)
        self.lfsr = [r.random() < 0.3 for _ in range(self.nsr)]
        self.lfsr_init = [r.random() < 0.3 for _ in range(self.nsr)]
        self.filters = [self.rand_func(r, r.randint(1, 4), filt_max=k) for k in range(self.nfilt)]
        self.fb = [self.rand_feedback(r, i) for i in range(self.nsr)]
        self.fb_init = [self.rand_feedback(r, i, init=True) for i in range(self.nsr)] if self.init_clock else None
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

    def rand_feedback(self, r, i, init=False):
        """lfsr (lfsr_init during initialisation): linear in the SR's own bits, so it can be linearized"""
        lin = [("sr", i, 0)]
        if (self.lfsr_init if init else self.lfsr)[i]:
            taps = r.sample(range(1, self.sizes[i]), min(self.sizes[i] - 1, r.randint(1, 4)))
            return [lin] + [[("sr", i, t)] for t in taps]
        rest = self.rand_func(r, r.randint(1, 5), 0 if self.shiftable else self.nfilt, no_zero=self.shiftable)
        rest = [m for m in rest if m == "x" or m != lin]
        return [lin] + rest

    def text(self, r, defaults=None, override=None):
        """the cipher file, formatted at random. override: header settings to write instead"""
        defaults, override = defaults or {}, override or {}

        def positions(kind):
            return r.choice([", ", ","]).join(f"sr{i}-{lo}" if lo == hi and r.random() < 0.5 else f"sr{i}-{lo}...{hi}"
                                              for i, lo, hi in self.ranges[kind])
        lin = lambda flags: ", ".join(str(i) for i in range(self.nsr) if flags[i])
        header = {"sr_size": r.choice([", ", ","]).join(map(str, self.sizes)), "filters": str(self.nfilt),
                  "init_clock": str(self.init_clock), "linearizable_sr_during_norm": lin(self.lfsr),
                  "linearizable_sr_during_init": lin(self.lfsr_init) if self.init_clock else "",
                  "tweakable": positions("tweakable"), "one_out": positions("one_out"), "zero_out": positions("zero_out")}
        if r.random() < 0.3:
            header["label"] = "Fuzzed cipher"
        header.update(override)
        lines = []

        def noise():
            if r.random() < 0.1:
                lines.append(r.choice(["", "# comment", "  ", "#"]))
        keys = list(header)
        r.shuffle(keys)
        for k in keys:
            if k not in override and header[k] in ("", "0") and r.random() < 0.5:
                continue  # the default
            noise()
            lines.append(f"{k}{r.choice(['=', ' = ', ' =  '])}{header[k]}{r.choice(['', '', '  # comment'])}")
        sections = [("output", self.output)] + [(f"f{k}", f) for k, f in enumerate(self.filters)]
        for i in range(self.nsr):
            sections.append((f"sr{i}.feedback", self.fb[i]))
            if self.fb_init:
                sections.append((f"sr{i}.feedback_init", self.fb_init[i]))
        if defaults:
            sections.append(("defaults", None))
        r.shuffle(sections)
        for name, func in sections:
            noise()
            if name == "defaults":
                lines.append(r.choice(["[defaults]", "[ defaults ]"]))
                lines.extend(f"{k} = {v}" for k, v in defaults.items())
                continue
            lines.append(f"[{name}]")
            for m in func:
                noise()
                elems = [f"sr{j}-{x}" if t == "sr" else f"f{j}" for t, j, x in m] if m != "x" else ["x"]
                r.shuffle(elems)
                lines.append(r.choice([" ", "  ", "\t"]).join(elems) + r.choice(["", "", " # comment"]))
        return "\n".join(lines) + "\n"

    def simulate(self, window, shift, init):
        """window[i] = bits shift..shift+size-1 of SR i. Returns sr(i, p), bit p of SR i (bits 0..size-1
        are the state at time 0), and keystream(nout)"""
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

        def fb(i, t):
            return self.fb_init[i] if t < init else self.fb[i]

        def sr(i, p):
            key = ("sr", i, p)
            if key not in memo:
                n = self.sizes[i]
                if shift <= p < shift + n:
                    memo[key] = window[i][p - shift]
                elif p >= shift + n:
                    memo[key] = ev(fb(i, p - n), p - n)
                else:  # fb = sr_i[t] ^ g  =>  sr_i[t] = sr_i[t+n] ^ g
                    memo[key] = sr(i, p + n) ^ ev(fb(i, p)[1:], p)
            return memo[key]

        return sr, lambda nout: [ev(self.output, t) for t in range(init, init + nout)]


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
    preimage of the keystream (independent simulator), keeps the fixed bits of the state at
    time 0, and is a solution of all the other encodings"""
    true_sr, true_keystream = c.simulate(true_win, shift, init)
    true_ks = true_keystream(nout)
    found = []
    for e in encs:
        if e.sat_with(true_win) is False:
            raise Failure(f"{e.name}: true state does not satisfy the CNF")
        for win in e.enumerate(true_win, 8, rnd):
            sr, keystream = c.simulate(win, shift, init)
            if init:
                for i in range(c.nsr):
                    for p, val in c.fixed[i].items():
                        if sr(i, p) != (true_sr(i, p) if val is None else val):
                            raise Failure(f"{e.name}: model violates fixed bit sr{i}-{p}")
            if keystream(nout) != true_ks:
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


def set_opt(args, opt, value):
    """args with opt set to value (any earlier occurrence removed)"""
    out, skip = [], False
    for a in args:
        if skip:
            skip = False
        elif a == opt:
            skip = True
        else:
            out.append(a)
    return out + [opt, value]


def bad_input(rnd, c, args, nout, init, free_bits):
    """one deliberate mistake in the cipher file or the options: (file text, args, what)"""
    i = rnd.randrange(c.nsr)
    size = c.sizes[i]
    text = lambda **kw: c.text(rnd, **kw)
    func_headers = lambda t: [k for k, l in enumerate(t.split("\n")) if re.fullmatch(r"\[(output|f\d+|sr\d+\.feedback(_init)?)\]", l)]

    def drop_header(t):
        lines = t.split("\n")
        del lines[rnd.choice(func_headers(t))]
        return "\n".join(lines)

    def empty_section(t):
        lines = t.split("\n")
        k = rnd.choice(func_headers(t)) + 1
        while k < len(lines) and not lines[k].startswith("["):
            del lines[k]
        return "\n".join(lines) + "\n"

    def add_to_output(t, line):
        lines = t.split("\n")
        lines.insert(lines.index("[output]") + 1, line)
        return "\n".join(lines)

    mistakes = [
        ("unknown setting", lambda: (text(override={rnd.choice(["filtres", "sr_sizes", "init"]): "1"}), args)),
        ("bad sr_size", lambda: (text(override={"sr_size": rnd.choice(["3x", "0", "", "-1", "3,,4", "4 4"])}), args)),
        ("bad number", lambda: (text(override={rnd.choice(["filters", "init_clock"]): rnd.choice(["x", "1.5", "-1", "1 2"])}), args)),
        ("duplicate setting", lambda: ("sr_size = 4\n" + text(), args)),
        ("bad positions", lambda: (text(override={rnd.choice(["tweakable", "one_out", "zero_out"]): rnd.choice(
            [f"sr{i}-{size}", f"sr{c.nsr}-0", f"sr{i}-2...1", f"sr{i}-0...{size}", f"r{i}-0", f"sr{i}-0..1", f"sr{i}"])}), args)),
        ("positions clash", lambda: (text(override={"one_out": f"sr{i}-0", "zero_out": f"sr{i}-0...{size - 1}"}), args)),
        ("bad linearizable SR", lambda: (text(override={rnd.choice(["linearizable_sr_during_norm", "linearizable_sr_during_init"]):
                                                        rnd.choice([str(c.nsr), "x", "0,"])}), args)),
        ("missing section", lambda: (drop_header(text()), args)),
        ("duplicate section", lambda: (text() + "[output]\nsr0-0\n", args)),
        ("unknown section", lambda: (text() + rnd.choice([f"[sr{c.nsr}.feedback]", f"[f{c.nfilt}]", "[sr0.feedbak]", "[outputs]", "[]"]) + "\nsr0-0\n", args)),
        ("variable out of range", lambda: (add_to_output(text(), rnd.choice([f"sr{i}-{size}", f"sr{c.nsr}-0", f"f{c.nfilt}", f"sr{i}-0 f{c.nfilt}"])), args)),
        ("bad variable", lambda: (add_to_output(text(), rnd.choice(["sr0_1", "s0-1", "sr0-", "sr-1", "sr0-1x", "x sr0-1", "sr0-0 x", "f", "fx", "+"])), args)),
        ("empty section", lambda: (empty_section(text()), args)),
        ("bad default", lambda: (text(defaults=dict([rnd.choice([("init", "maybe"), ("init", "1"), ("outputs", "0"), ("outputs", "x"),
                                                                 ("help_bits", "-2"), ("karnaugh", ""), ("colour", "1")])])), args)),
        ("bad option", lambda: (text(), set_opt(args, *rnd.choice([
            ("--outputs", "0"), ("--outputs", "1x"), ("--outputs", "-3"), ("--init", "maybe"), ("--format", "xyz"),
            ("--xorcut", rnd.choice(["0", "1", "2"])), ("--karnaugh", rnd.choice(["32", "40", "64"])),
            ("--seed", "x"), ("--num", "-1")])))),
        ("too many help bits", lambda: (text(), set_opt(args, "--probBits", str(free_bits + rnd.randint(1, 5))))),
        ("bad base shift", lambda: (text(), set_opt(args, "--base-shift", ",".join(rnd.choice([
            [str(init + nout + rnd.randint(0, 3))] * c.nsr, ["0"] * (c.nsr + 1), ["1x"] * c.nsr]))))),
    ]
    if c.init_clock == 0:
        mistakes.append(("feedback_init without init", lambda: (text() + f"[sr{i}.feedback_init]\nsr{i}-0\n", args)))
    what, make = rnd.choice(mistakes)
    t, a = make()
    return t, a, what


def run_one(binary, rnd, stem, ctx, bosphorus):
    """stem: unique path prefix; every file of this run starts with it"""
    c = Cipher(rnd)
    init = c.init_clock
    use_init = not (init and rnd.random() < 0.3)
    if not use_init:
        init = 0
    total = sum(c.sizes)
    nout = rnd.randint(max(1, total // 2), 2 * total + 4)
    free_bits = total - (sum(len(f) for f in c.fixed) if init else 0)
    args = ["--crypto", stem + ".cipher", "--num", "2", "--seed", str(rnd.randrange(1 << 30)), "--outname", stem]
    defaults = {}

    def setting(opt, key, value, decoy):
        """on the command line, in [defaults], or both: then the file has a decoy and the command line must win"""
        how = rnd.choice(["cli", "cli", "file", "both"])
        if how != "file":
            args.extend([opt, value])
        if how != "cli":
            defaults[key] = value if how == "file" else decoy
    # a smaller decoy: if it were used, the CNF would admit states that give a different keystream
    setting("--outputs", "outputs", str(nout), str(max(1, nout // 2)))
    if c.init_clock and (not use_init or rnd.random() < 0.3):
        setting("--init", "init", "yes" if use_init else "no", "no" if use_init else "yes")
    shift = 0
    # the generator refuses to shift an SR with tweakable bits during initialisation
    if c.shiftable and rnd.random() < 0.7 and init + nout > 1 and not (init and c.ranges["tweakable"]):
        shift = rnd.randint(1, init + nout - 1)
        args += ["--base-shift", ",".join([str(shift)] * c.nsr)]
    if rnd.random() < 0.5:
        setting("--karnaugh", "karnaugh", str(rnd.randint(2, 8)), str(rnd.randint(0, 8)))
    if rnd.random() < 0.4:
        args += ["--xorcut", str(rnd.randint(3, 10))]
    if rnd.random() < 0.2 and free_bits > 0:
        setting("--probBits", "help_bits", str(rnd.randint(1, min(3, free_bits))), "0")
    for flag, p in [("--noextmonomials", .3), ("--nopropagate", .3), ("--linearize", .3),
                    ("--permutateVars", .3), ("--permutateClauses", .3), ("--xorclauses", .3)]:
        if rnd.random() < p:
            args.append(flag)
    fmt = rnd.choice(["both", "both", "anf"]) if bosphorus else rnd.choice(["cnf", "cnf", "both"])
    args += ["--format", fmt]

    if rnd.random() < BAD_INPUT_RATE:
        text, args, what = bad_input(rnd, c, args, nout, init, free_bits)
        open(stem + ".cipher", "w").write(text)
        cmd = [binary] + args
        ctx["cmds"].append(cmd)
        try:
            res = subprocess.run(cmd, capture_output=True, text=True, timeout=ctx["timeout"])
        except subprocess.TimeoutExpired:
            raise Failure(f"bad input ({what}): timeout instead of an error")
        if res.returncode <= 0:
            how = "accepted" if res.returncode == 0 else f"killed by signal {-res.returncode}"
            raise Failure(f"bad input ({what}): {how} instead of an error\n{res.stdout[-2000:]}\n{res.stderr[-2000:]}")
        ctx["bad"] += 1
        return 0

    open(stem + ".cipher", "w").write(c.text(rnd, defaults))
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
    nfail = ncnf = nbad = 0
    for it in range(w, a.iters, a.j):
        rnd = random.Random(a.seed * 1000003 + it)
        stem = unique_file(a.outdir, "fuzz", ".txt")[:-4]
        ctx = {"cmds": [], "timeout": a.timeout, "cms": a.cms, "stem": stem, "nquery": 0, "wasm": a.wasm, "bad": 0}
        try:
            ncnf += run_one(a.binary, rnd, stem, ctx, a.bosphorus)
            nbad += ctx["bad"]
            shutil.rmtree(stem + ".wasm", ignore_errors=True)
            for f in glob.glob(glob.escape(stem) + "-*") + [stem + ".txt", stem + ".cipher"]:
                os.unlink(f)
        except Exception as e:
            nfail += 1
            msg = e.args[0] if isinstance(e, Failure) else "fuzzer exception\n" + traceback.format_exc()
            repro = "".join(" ".join(c) + "\n" for c in ctx["cmds"])
            open(stem + ".txt", "w").write(f"seed {a.seed} iteration {it}\n{msg}\n\n{repro}")
            print(f"FAIL {stem}.txt: {msg.splitlines()[0]}", flush=True)
    results.put((ncnf, nbad, nfail))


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
    ncnf, nbad, nfail = (sum(t[k] for t in totals) for k in range(3))
    print(f"seed={a.seed}: {a.iters} ciphers on {a.j} workers, {ncnf} CNFs checked, {nbad} bad inputs rejected, {nfail} failures")
    sys.exit(nfail != 0)


if __name__ == "__main__":
    main()
