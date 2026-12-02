// The page's logic without the DOM: command lines, and parsing what the tools write.

export interface Params {
  outputs: number;
  helpBits: number;
  helpCorrect: boolean;  // --debug: the help bits are the real state bits
  init: boolean;
  karnaugh: number;
  xorcut: number;
  xorClauses: boolean;
  extMonomials: boolean;
  propagate: boolean;
  seed: number;
}

export interface Config {
  label: string;
  srSizes: number[];
  filters: number;
  initClock: number;
  outputs?: number;  // from [defaults]
  karnaugh?: number;
  helpBits?: number;
  init?: boolean;
}

export type Grid = boolean[][];  // [register][bit]

export interface SolverResult {
  status: "SAT" | "UNSAT" | "UNKNOWN";
  models: Set<number>[];  // the variables set to true, one set per solution
}

export const CIPHER_FILE = "/cipher.cipher";
export const OUT = "/out/x";

export function generatorArgs(p: Params, initClock: number): string[] {
  const a = ["--crypto", CIPHER_FILE, "--outname", OUT, "--num", "1", "--format", "both",
    "--outputs", String(p.outputs), "--probBits", String(p.helpBits), "--seed", String(p.seed),
    "--karnaugh", String(p.karnaugh), "--xorcut", String(p.xorcut)];
  if (p.helpCorrect) a.push("--debug");
  if (initClock > 0) a.push("--init", p.init ? "yes" : "no");
  if (p.xorClauses) a.push("--xorclauses");
  if (!p.extMonomials) a.push("--noextmonomials");
  if (!p.propagate) a.push("--nopropagate");
  return a;
}

// only the settings the page needs; the generator checks the whole file
export function parseConfig(text: string): Config {
  const top: Record<string, string> = {}, defaults: Record<string, string> = {};
  let section = "";
  for (const raw of text.split("\n")) {
    const line = raw.replace(/#.*/, "").trim();
    if (!line) continue;
    if (line.startsWith("[")) { section = line.slice(1, -1).trim(); continue; }
    const m = line.match(/^([\w.]+)\s*=\s*(.*)$/);
    if (m && section === "") top[m[1]] = m[2].trim();
    if (m && section === "defaults") defaults[m[1]] = m[2].trim();
  }
  if (!("sr_size" in top)) throw new Error("'sr_size' is missing");
  const srSizes = top.sr_size.split(",").map((s) => parseInt(s, 10));
  if (!srSizes.length || srSizes.some((n) => !(n > 0))) throw new Error("bad sr_size");
  const num = (v: string | undefined) => (v === undefined || v === "" ? undefined : parseInt(v, 10));
  return {
    label: top.label ?? "", srSizes, filters: num(top.filters) ?? 0, initClock: num(top.init_clock) ?? 0,
    outputs: num(defaults.outputs), karnaugh: num(defaults.karnaugh), helpBits: num(defaults.help_bits),
    init: defaults.init === undefined ? undefined : defaults.init === "yes",
  };
}

// X.output / X.anf.output: "variable true|false" per state bit, register by register, or "UNSAT"
export function parseState(text: string, srSizes: number[]): { vars: number[][]; bits: Grid } | null {
  const w = text.trim().split(/\s+/);
  if (w.length === 1 && w[0] === "UNSAT") return null;
  const total = srSizes.reduce((a, b) => a + b, 0);
  if (w.length !== 2 * total) throw new Error(`state file has ${w.length / 2} bits, expected ${total}`);
  const vars: number[][] = [], bits: Grid = [];
  let k = 0;
  for (const n of srSizes) {
    vars.push([]); bits.push([]);
    for (let i = 0; i < n; i++, k += 2) {
      vars[vars.length - 1].push(parseInt(w[k], 10));
      bits[bits.length - 1].push(w[k + 1] === "true");
    }
  }
  return { vars, bits };
}

export function parseSolver(stdout: string): SolverResult {
  const models: Set<number>[] = [];
  let unsat = false;
  for (const line of stdout.split("\n")) {
    if (line.startsWith("s SATISFIABLE")) models.push(new Set());
    else if (line.startsWith("s UNSATISFIABLE")) unsat = true;
    else if (line.startsWith("v ") && models.length) {
      for (const t of line.slice(2).trim().split(/\s+/)) {
        const v = parseInt(t, 10);
        if (v > 0) models[models.length - 1].add(v);
      }
    }
  }
  return { status: models.length ? "SAT" : unsat ? "UNSAT" : "UNKNOWN", models };
}

export function stateOf(model: Set<number>, vars: number[][]): Grid {
  return vars.map((vs) => vs.map((v) => model.has(v)));
}

export function cnfStats(cnf: string): { vars: number; clauses: number; xors: number } {
  let vars = 0, clauses = 0, xors = 0;
  for (const line of cnf.split("\n")) {
    if (line.startsWith("p cnf")) vars = parseInt(line.split(/\s+/)[2], 10);
    else if (line.startsWith("x")) xors++;
    else if (line && line[0] !== "c" && line[0] !== "p") clauses++;
  }
  return { vars, clauses, xors };
}

export function anfStats(anf: string): { eqs: number; vars: number; maxDeg: number } {
  let eqs = 0, maxDeg = 0;
  const vs = new Set<string>();
  for (const line of anf.split("\n")) {
    if (!line.trim() || line[0] === "c") continue;
    eqs++;
    for (const t of line.split("+")) {
      const m = t.match(/x\(\d+\)/g) ?? [];
      maxDeg = Math.max(maxDeg, m.length);
      for (const x of m) vs.add(x);
    }
  }
  return { eqs, vars: vs.size, maxDeg };
}

// bit 0 first, four bits per hex digit, as the generator prints states
export function hex(bits: boolean[]): string {
  let s = "";
  for (let i = 0; i < bits.length; i += 4) {
    let d = 0;
    for (let j = 0; j < 4; j++) d = (d << 1) | (bits[i + j] ? 1 : 0);
    s += d.toString(16);
  }
  return s;
}
