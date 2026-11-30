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

## Building

Dependencies: a C++20 compiler, CMake ≥ 3.10, the Boost headers and GMP.

```sh
# Debian/Ubuntu
sudo apt-get install build-essential cmake libboost-dev libgmp-dev
# Arch
sudo pacman -S base-devel cmake boost gmp
# Fedora
sudo dnf install gcc-c++ cmake boost-devel gmp-devel
```

Build inside the `build` directory, since the cipher descriptions live there
and `grainofsalt` reads them from the current directory:

```sh
cd build
cmake ..
make -j$(nproc)
```

For the browser, build with [Emscripten](https://emscripten.org) (GMP must be
built for it too); this gives `grainofsalt.js` and `grainofsalt.wasm`:

```sh
mkdir build-wasm && cd build-wasm
emcmake cmake ..
make -j$(nproc)
```

`tests/wasm_vs_native.sh build/grainofsalt build-wasm/grainofsalt.js` checks
that both builds write identical files (it needs `node`).

## Usage

Run from the `build` directory:

```sh
./grainofsalt --crypto grain --outputs 160 --probBits 70 --num 100
```

This writes 100 CNFs to `satfiles/`, each encoding Grain with a random
internal state, 160 bits of observed keystream and 70 randomly guessed state
bits ("help bits"). Without help bits most instances are far too hard to solve.

Each `X.cnf` comes with `X.output`: the true state as `variable  true|false`
lines, or `UNSAT` if some help bit was guessed wrong.
Output is deterministic for a given `--seed`.

Most important options (see `./grainofsalt --help` for all):

| Option | Meaning |
| --- | --- |
| `--crypto NAME` | cipher to use: a directory under the current one, or a path to it |
| `--outputs N` | number of keystream bits observed |
| `--probBits N` | number of state bits given, each guessed at random |
| `--debug` | make every help bit correct, so every CNF is satisfiable |
| `--num N` | number of instances to generate (default 1) |
| `--seed N` | random seed (default 0) |
| `--cnfDir DIR` | output directory (default `satfiles`) |
| `--init yes` | include the cipher's initialisation phase |
| `--xorclauses` | emit native XOR clauses (`x ...` lines) for CryptoMiniSat |
| `--karnaugh N` | use Karnaugh-map minimisation for functions with up to N monomials |
| `--format F` | `cnf` (default), `anf` or `both` |
| `--outname STEM` | write instance n to `STEM-n.cnf`, `STEM-n.output`, ... |

Settings that give reasonably hard but solvable instances are listed in
[`build/good_default_options.txt`](build/good_default_options.txt).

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

## In the browser

`html/` is a web page that generates the CNF of a cipher with the WebAssembly
build of Grain of Salt and solves it with CryptoMiniSat's, recovering the
internal state; it can also count the states that give the same keystream and
plot solving time against the number of help bits. Build it after the
WebAssembly build (`CMS_HTML` is where `cryptominisat5.js/.wasm` are, by
default `../../sat_solvers/cryptominisat/html`), then serve the directory:

```sh
cd html
npm install
npm test                       # builds, then runs the tests
python3 -m http.server         # http://localhost:8000
```

## Describing a cipher

Each cipher is a directory under `build/`, e.g. `build/grain/`:

```
grain/config                       register sizes, number of filters, init clocks, ...
grain/functions/output.txt         output function
grain/functions/f0.txt             filter function 0
grain/functions/sr0/feedback.txt   feedback of shift register 0
grain/functions/sr0/feedback_init.txt   feedback during initialisation (optional)
```

Function files are in ANF: each line is a monomial (variables separated by
spaces, ANDed together) and the lines are XORed together. `srX-N` is bit `N`
of shift register `X`, `fX` is the output of filter function `X`. For example,
the line `sr1-3 sr1-64` contributes `sr1[3] * sr1[64]`.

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

## License

The generator (`generator/`) is GPL ([LICENSE-GPL](LICENSE-GPL)); espresso
(`espresso/`) is MIT ([LICENSE-MIT](LICENSE-MIT)). See [COPYING](COPYING).
