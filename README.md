# Grain of Salt

[![build](https://github.com/msoos/grainofsalt/actions/workflows/build.yml/badge.svg)](https://github.com/msoos/grainofsalt/actions/workflows/build.yml)

Grain of Salt generates SAT problems (CNF) from stream ciphers, for testing
SAT solvers and for SAT-based cryptanalysis. Ciphers are described by their
shift registers and the algebraic normal form (ANF) of their feedback, filter
and output functions, so new or modified ciphers need no code changes.
Descriptions of Grain, Trivium, Bivium, Crypto-1 and HiTag2 are included.

The tool is described in the paper *Grain of Salt — An Automated Way to Test
Stream Ciphers through SAT Solvers* (Mate Soos, Tools'10), available in
[`Decription-Tools-2010/`](Decription-Tools-2010/GrainofSalt-desc-1.0.pdf).

## Getting it

The easiest way to try Grain of Salt is the **online interface** at
[www.msoos.org/grainofsalt](https://www.msoos.org/grainofsalt/). It generates
the CNF of a cipher in your browser and solves it with CryptoMiniSat to
recover the internal state, with no installation needed.

For command-line use, download the **statically linked binary** for Linux
(x86_64, arm64) or macOS (arm64, x86_64) from the
[releases page](https://github.com/msoos/grainofsalt/releases/latest). It
needs no libraries, and the archive includes the cipher descriptions in
`ciphers/`:

```sh
tar xzf grainofsalt-*-linux-x86_64.tar.gz
cd grainofsalt-*-linux-x86_64
./grainofsalt --version
```

On macOS, a binary downloaded with a browser is quarantined. Run
`xattr -d com.apple.quarantine grainofsalt` once to allow it to run.

You only need to build from source if you want to change the code
(see [Building from source](#building-from-source)).

## Usage

```sh
./grainofsalt --crypto ciphers/grain.cipher --probBits 70 --num 100
```

This writes 100 CNFs to `satfiles/`, each encoding Grain with a random
internal state, 160 bits of observed keystream (the default in
`grain.cipher`) and 70 randomly guessed state bits ("help bits"; the
default in `grain.cipher` is 130, which gives quickly solved instances). Without help bits most instances are far too hard to solve.

Each `X.cnf` comes with `X.output`: the true state as `variable  true|false`
lines, or `UNSAT` if some help bit was guessed wrong.
Output is deterministic for a given `--seed`.

Most important options (see `./grainofsalt --help` for all):

| Option | Meaning |
| --- | --- |
| `--crypto FILE` | cipher to use: a `.cipher` file, e.g. `ciphers/grain.cipher` |
| `--outputs N` | number of keystream bits observed (default: the cipher file's) |
| `--probBits N` | number of state bits given, each guessed at random (default: the cipher file's, or 0) |
| `--debug` | make every help bit correct, so every CNF is satisfiable |
| `--num N` | number of instances to generate (default 1) |
| `--seed N` | random seed (default 0) |
| `--cnfDir DIR` | output directory (default `satfiles`) |
| `--init yes\|no` | include the cipher's initialisation phase (default: the cipher file's, or yes) |
| `--xorclauses` | emit native XOR clauses (`x ...` lines) for CryptoMiniSat |
| `--karnaugh N` | use Karnaugh-map minimisation for functions with up to N monomials (default: the cipher file's, or 0) |
| `--format F` | `cnf` (default), `anf` or `both` |
| `--outname STEM` | write instance n to `STEM-n.cnf`, `STEM-n.output`, ... |

The first lines of each bundled cipher file give settings for reasonably
hard but solvable instances.

## Bosphorus and counting solutions

`--format anf` (or `both`) writes each instance's equations as `X.anf` for
[Bosphorus](https://github.com/meelgroup/bosphorus), with the true state in
`X.anf.output` (`ANF-variable  true|false`). Bosphorus can simplify the ANF
with algebraic methods (Gröbner bases, ElimLin, Gaussian elimination, ...) and
write CNF or CNF-XOR:

```sh
bosphorus X.anf X.cnf --solmap X.map               # simplify, then write CNF
bosphorus X.anf X.cnf --simplify 0                 # plain conversion
bosphorus X.anf X.cnf --xorcls 1                   # CNF-XOR, for CryptoMiniSat
```

The ANF is written after Grain of Salt's own fact propagation; add
`--nopropagate` to leave all simplification to Bosphorus. `X.map` maps a
solution of the CNF back to the ANF's variables.

Both the CNF and the ANF carry the state variables as their projection set
(`c p show`, which Bosphorus keeps in its CNF), so the number of solutions
counted over it is the number of internal states that produce the observed
keystream (and agree with the help bits). Count it exactly with
[Ganak](https://github.com/meelgroup/ganak), or approximately, and much
faster, with [ApproxMC](https://github.com/meelgroup/approxmc):

```sh
ganak X.cnf          # exact
approxmc X.cnf       # within a factor 1+epsilon (default 0.8) with probability 1-delta (default 0.2)
```

## The web page

The [online interface](https://www.msoos.org/grainofsalt/) is in `html/`: a web page that generates the CNF of a cipher with the WebAssembly
build of Grain of Salt and solves it with CryptoMiniSat's, recovering the
internal state. `./build_emscripten.sh` builds it all into `html/` (it needs
emsdk in `$EMSDK`, default `../emsdk`, and `cryptominisat5.js/.wasm` in
`$CMS_HTML`, default `../sat_solvers/cryptominisat/html`); then serve it, or
upload it with `html/rsync.sh`. Every push to `master` also deploys it to
[GitHub Pages](https://msoos.github.io/grainofsalt/):

```sh
./build_emscripten.sh
cd html && npm test             # tests the page's logic and both wasm tools
python3 -m http.server          # http://localhost:8000
```

## Describing a cipher

A cipher is one file, e.g. [`ciphers/grain.cipher`](ciphers/grain.cipher)
(shortened here):

```
label = Grain v1
sr_size = 80, 80                # shift register sizes
filters = 1                     # filter functions f0, f1, ...
init_clock = 160                # clocks of the initialisation phase
linearizable_sr_during_norm = 1
tweakable = sr1-0...63          # IV: set at random (only with initialisation)
one_out = sr1-64...79           # set to 1 (only with initialisation)
zero_out =                      # set to 0 (only with initialisation)

[defaults]                      # when --outputs, --karnaugh, --probBits or --init is not given
outputs = 160
karnaugh = 0
help_bits = 130
init = no

[output]
sr0-1
sr1-3 sr1-64
...

[f0]
...

[sr0.feedback]
...

[sr0.feedback_init]             # only when init_clock > 0
...
```

Functions are in ANF: each line is a monomial (variables separated by
spaces, ANDed together) and the lines are XORed together. `srX-N` is bit `N`
of shift register `X`, `fX` is the output of filter function `X`, and `x`
alone on a line is the constant 1. For example, the line `sr1-3 sr1-64`
contributes `sr1[3] * sr1[64]`. `#` starts a comment.

## Testing

The tests use [CryptoMiniSat](https://github.com/msoos/cryptominisat)
(`cryptominisat5`, at least 5.11.20) for all solving:

```sh
CMS=path/to/cryptominisat5 tests/run_tests.sh
```

This generates instances for every bundled cipher and checks that each is
satisfied by its true state, and becomes unsatisfiable when one state bit is
flipped.

`tests/fuzz_cnf.py` fuzzes the whole pipeline with random small ciphers and
random option combinations. Each CNF must be satisfied by the true state, and
every solution it admits must produce the same keystream in an independent
Python simulator of the cipher. With `--bosphorus PATH` it also converts the
ANF with Bosphorus under random options, and checks that every solution of
either CNF is a solution of the other; with `--wasm build-wasm/grainofsalt.js`
it also requires the WebAssembly build to write identical files. It runs one worker per physical core
(at most 16, `-j` to change) sharing `fuzz-out/`; every file of a run starts
with a name reserved atomically, so workers never overwrite each other. A
passing run deletes its files, a failing one keeps them together with a
`.txt` holding the error and the command lines to reproduce it:

```sh
tests/fuzz_cnf.py build/grainofsalt --cms path/to/cryptominisat5 --iters 2000 [--bosphorus PATH]
```

## Building from source

Dependencies: a C++20 compiler, CMake ≥ 3.10, the Boost headers and GMP.

```sh
# Debian/Ubuntu
sudo apt-get install build-essential cmake libboost-dev libgmp-dev
# Arch
sudo pacman -S base-devel cmake boost gmp
# Fedora
sudo dnf install gcc-c++ cmake boost-devel gmp-devel
```

```sh
cmake -S . -B build
cmake --build build -j$(nproc)
```

`-DSTATIC=ON` links a self-contained binary, as in the releases (on macOS
only GMP is linked statically, since macOS has no static C library).

For the browser, build with [Emscripten](https://emscripten.org) (GMP must be
built for it too); this gives `grainofsalt.js` and `grainofsalt.wasm`:

```sh
mkdir build-wasm && cd build-wasm
emcmake cmake ..
make -j$(nproc)
```

`tests/wasm_vs_native.sh build/grainofsalt build-wasm/grainofsalt.js` checks
that both builds write identical files (it needs `node`).

## License

The generator (`generator/`) is GPL ([LICENSE-GPL](LICENSE-GPL)); espresso
(`espresso/`) is MIT ([LICENSE-MIT](LICENSE-MIT)). See [COPYING](COPYING).
