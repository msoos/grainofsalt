// Grain of Salt in the browser: generate the CNF of a stream cipher with grainofsalt.js
// and solve it with cryptominisat5.js. Every tool run is one fresh worker (worker.ts).

import { CIPHERS, CipherDef } from "./ciphers.js";
import {
  Params, Grid, CIPHER_DIR, OUT, generatorArgs, parseConfig, parseState, parseSolver,
  stateOf, cnfStats, anfStats, hex, median,
} from "./lib.js";

interface RunResult {
  status: number;
  stdout: string;
  stderr: string;
  files: Record<string, Uint8Array>;
  ms: number;
}

interface Problem {
  cnf: string;
  anf: string;
  vars: number[][] | null;  // CNF variable of each state bit
  truth: Grid | null;       // null: a random help bit was guessed wrong, so the CNF is UNSAT
  ms: number;
}

const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;
const dec = (b: Uint8Array) => new TextDecoder().decode(b);
const el = <K extends keyof HTMLElementTagNameMap>(tag: K, cls = "", text = "") => {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text) e.textContent = text;
  return e;
};

// html/version.txt, written by the build; without it nothing is cached
let version = String(Date.now());
const running = new Set<Worker>();

// every run is killed after the time limit (plus slack for loading the wasm)
function runTool(tool: string, args: string[], files: Record<string, string | Uint8Array>,
    outFiles: string[] = []): Promise<RunResult> {
  return new Promise((resolve, reject) => {
    const start = performance.now();
    const w = new Worker("worker.js?v=" + encodeURIComponent(version));
    running.add(w);
    const kill = setTimeout(() => {
      running.delete(w);
      w.terminate();
      reject(new Error(`${tool} did not finish in ${timeLimit() + 5} s`));
    }, (timeLimit() + 5) * 1000);
    w.onmessage = (e) => {
      clearTimeout(kill);
      running.delete(w);
      w.terminate();
      resolve({ ...e.data, ms: performance.now() - start });
    };
    w.onerror = (e) => {
      clearTimeout(kill);
      running.delete(w);
      w.terminate();
      reject(new Error(e.message || "worker failed"));
    };
    w.postMessage({ version, tool, args, files, outFiles });
  });
}

let stopped = false;
function stopAll() {
  stopped = true;
  for (const w of running) w.terminate();
  running.clear();
  status("stopped");
  busy(false);
}

// ---------------------------------------------------------------- cipher editor

let cipher: CipherDef = CIPHERS[0];
let files: Record<string, string> = {};

function loadCipher(name: string) {
  cipher = CIPHERS.find((c) => c.name === name) ?? CIPHERS[0];
  files = { ...cipher.files };
  $<HTMLInputElement>("outputs").value = String(cipher.outputs);
  $<HTMLInputElement>("help").value = String(cipher.helpBits);
  $<HTMLInputElement>("karnaugh").value = String(cipher.karnaugh);
  $<HTMLInputElement>("ex-from").value = String(Math.max(0, cipher.helpBits - 8));
  $<HTMLInputElement>("ex-to").value = String(cipher.helpBits);
  fillFileList();
  configChanged();
}

function fillFileList(select = "config") {
  const sel = $<HTMLSelectElement>("file");
  sel.replaceChildren(...Object.keys(files).map((p) => {
    const o = el("option", "", p);
    o.value = p;
    return o;
  }));
  sel.value = select;
  $<HTMLTextAreaElement>("file-text").value = files[sel.value];
}

function configChanged() {
  try {
    const c = parseConfig(files["config"]);
    $<HTMLInputElement>("init").disabled = c.initClock === 0;
    $("cipher-info").textContent = `${c.srSizes.length} shift register(s) of ${c.srSizes.join(", ")} bits, `
      + `${c.filters} filter(s), ${c.initClock ? `${c.initClock} initialisation clocks` : "no initialisation"}`;
  } catch (e: any) {
    $("cipher-info").textContent = e.message;
  }
}

function params(): Params {
  const num = (id: string) => parseInt($<HTMLInputElement>(id).value, 10) || 0;
  const chk = (id: string) => $<HTMLInputElement>(id).checked;
  return {
    outputs: num("outputs"), helpBits: num("help"), helpCorrect: chk("help-correct"), init: chk("init"),
    karnaugh: num("karnaugh"), xorcut: Math.max(3, num("xorcut")), xorClauses: chk("xor"),
    extMonomials: chk("extmono"), propagate: chk("propagate"), seed: num("seed"),
  };
}

// ---------------------------------------------------------------- generate and solve

function cipherFiles(): Record<string, string> {
  const out: Record<string, string> = {};
  for (const [p, t] of Object.entries(files)) out[`${CIPHER_DIR}/${p}`] = t;
  return out;
}

async function generate(p: Params): Promise<Problem> {
  const cfg = parseConfig(files["config"]);
  const outs = [`${OUT}-1.cnf`, `${OUT}-1.output`, `${OUT}-1.anf`];
  const r = await runTool("grainofsalt", generatorArgs(p, cfg.initClock), cipherFiles(), outs);
  if (r.status !== 0 || !r.files[outs[0]]) {
    const msg = (r.stdout.split("\n").filter((l) => /error|cannot|must|wrong/i.test(l)).pop() ?? "") || r.stderr;
    throw new Error(`generator failed: ${msg.trim() || "exit status " + r.status}`);
  }
  const st = parseState(dec(r.files[outs[1]]), cfg.srSizes);
  return { cnf: dec(r.files[outs[0]]), anf: dec(r.files[outs[2]] ?? new Uint8Array()),
    vars: st?.vars ?? null, truth: st?.bits ?? null, ms: r.ms };
}

const timeLimit = () => Math.max(1, parseInt($<HTMLInputElement>("time-limit").value, 10) || 10);

async function solve(cnf: string, extra: string[] = []) {
  // runTool kills it at the time limit: --maxtime does not work in wasm (no getrusage)
  const r = await runTool("cryptominisat5", ["--verb", "0", ...extra, "/in.cnf"], { "/in.cnf": cnf });
  return { ...parseSolver(r.stdout), ms: r.ms };
}

let problem: Problem | null = null;

async function onGenerate() {
  stopped = false;
  busy(true);
  status("generating...");
  $("solution").replaceChildren();
  try {
    problem = await generate(params());
    showProblem(problem);
    status(`generated in ${fmtMs(problem.ms)}`);
  } catch (e: any) {
    if (!stopped) status(e.message);
  }
  busy(false);
}

async function onSolve() {
  if (!problem) return;
  stopped = false;
  busy(true);
  status("solving...");
  try {
    const r = await solve(problem.cnf);
    const box = $("solution");
    box.replaceChildren(stat("result", r.status === "UNKNOWN" ? "time limit" : r.status), stat("time", fmtMs(r.ms)));
    if (r.status === "SAT" && problem.vars) {
      const found = stateOf(r.models[0], problem.vars);
      box.append(el("h3", "", "Recovered state"), stateTable(found, problem.truth));
      const same = problem.truth && found.every((reg, i) => reg.every((b, j) => b === problem!.truth![i][j]));
      box.append(el("p", "muted", same ? "Equal to the real internal state."
        : "Differs from the real state (highlighted): another state gives the same keystream. Count them below."));
    } else if (r.status === "UNSAT") {
      box.append(el("p", "muted", problem.truth ? "UNSAT although the real state is a solution: this would be a bug."
        : "As expected: some random help bit was guessed wrong."));
    }
    status(`solved in ${fmtMs(r.ms)}`);
  } catch (e: any) {
    if (!stopped) status(e.message);
  }
  busy(false);
}

async function onCount() {
  if (!problem) return;
  stopped = false;
  busy(true);
  const limit = Math.max(1, parseInt($<HTMLInputElement>("count-limit").value, 10) || 1000);
  status("counting...");
  try {
    // the CNF's 'c p show' line (the state) is CryptoMiniSat's sampling set
    const r = await solve(problem.cnf, ["--maxsol", String(limit)]);
    const n = r.models.length;
    $("count-result").textContent = r.status === "UNKNOWN" ? "unknown"
      : n >= limit ? `at least ${n} states` : `${n} state${n === 1 ? "" : "s"} give this keystream`;
    status(`counted in ${fmtMs(r.ms)}`);
  } catch (e: any) {
    if (!stopped) status(e.message);
  }
  busy(false);
}

// ---------------------------------------------------------------- experiment: help bits vs solving time

interface Point { help: number; times: number[]; unsat: number }

async function onExperiment() {
  stopped = false;
  busy(true);
  const num = (id: string) => parseInt($<HTMLInputElement>(id).value, 10) || 0;
  const from = num("ex-from"), to = num("ex-to"), step = Math.max(1, num("ex-step")), per = Math.max(1, num("ex-per"));
  const base = params();
  const jobs: { help: number; seed: number }[] = [];
  for (let h = from; h <= to; h += step) for (let i = 0; i < per; i++) jobs.push({ help: h, seed: base.seed + i });
  const points = new Map<number, Point>();
  for (const j of jobs) if (!points.has(j.help)) points.set(j.help, { help: j.help, times: [], unsat: 0 });

  let done = 0;
  const par = Math.max(1, Math.min(8, (navigator.hardwareConcurrency || 2) - 1));
  status(`experiment: 0/${jobs.length} on ${par} workers`);
  const queue = [...jobs];
  const workerLoop = async () => {
    while (queue.length && !stopped) {
      const j = queue.shift()!;
      try {
        const pr = await generate({ ...base, helpBits: j.help, helpCorrect: true, seed: j.seed });
        const r = await solve(pr.cnf);
        const pt = points.get(j.help)!;
        if (r.status === "SAT") pt.times.push(r.ms);
        else pt.unsat++;
      } catch (e: any) {
        if (!stopped) status(e.message);
        stopped = true;
      }
      done++;
      if (!stopped) status(`experiment: ${done}/${jobs.length} on ${par} workers`);
      drawChart([...points.values()]);
    }
  };
  await Promise.all(Array.from({ length: par }, workerLoop));
  if (!stopped) status(`experiment done: ${jobs.length} instances`);
  busy(false);
}

function drawChart(points: Point[]) {
  const pts = points.filter((p) => p.times.length).map((p) => ({ x: p.help, y: median(p.times), n: p.times.length }));
  const svg = $("chart");
  if (!pts.length) { svg.innerHTML = ""; return; }
  const W = 560, H = 260, L = 56, B = 34, T = 12, R = 12;
  const xs = points.map((p) => p.help);
  const x0 = Math.min(...xs), x1 = Math.max(...xs) || 1;
  const yMax = Math.max(...pts.map((p) => p.y), 1);
  const X = (x: number) => L + (x1 === x0 ? 0.5 : (x - x0) / (x1 - x0)) * (W - L - R);
  const Y = (y: number) => H - B - (y / yMax) * (H - B - T);
  const path = pts.sort((a, b) => a.x - b.x).map((p, i) => `${i ? "L" : "M"}${X(p.x).toFixed(1)},${Y(p.y).toFixed(1)}`).join(" ");
  let g = `<line class="axis" x1="${L}" y1="${H - B}" x2="${W - R}" y2="${H - B}"/>`
    + `<line class="axis" x1="${L}" y1="${T}" x2="${L}" y2="${H - B}"/>`;
  for (let k = 0; k <= 4; k++) {
    const y = (yMax * k) / 4;
    g += `<text class="tick" x="${L - 6}" y="${Y(y) + 4}" text-anchor="end">${fmtMs(y)}</text>`;
  }
  for (const x of [...new Set(xs)]) {
    g += `<text class="tick" x="${X(x)}" y="${H - B + 16}" text-anchor="middle">${x}</text>`;
  }
  g += `<text class="tick" x="${(L + W - R) / 2}" y="${H - 2}" text-anchor="middle">help bits</text>`;
  g += `<path class="line" d="${path}"/>`;
  for (const p of pts) {
    g += `<circle class="dot" cx="${X(p.x)}" cy="${Y(p.y)}" r="4"><title>${p.x} help bits: median ${fmtMs(p.y)} over ${p.n}</title></circle>`;
  }
  svg.innerHTML = g;
}

// ---------------------------------------------------------------- display

function showProblem(p: Problem) {
  const c = cnfStats(p.cnf), a = anfStats(p.anf);
  $("problem-stats").replaceChildren(
    stat("CNF variables", String(c.vars)), stat("clauses", String(c.clauses)),
    stat("XOR clauses", String(c.xors)), stat("ANF equations", String(a.eqs)),
    stat("max degree", String(a.maxDeg)), stat("generated in", fmtMs(p.ms)));
  $("truth").replaceChildren(p.truth ? stateTable(p.truth, null)
    : el("p", "muted", "A random help bit was guessed wrong: no state produces this keystream with these help bits, so the CNF is UNSAT."));
  const lines = p.cnf.split("\n");
  $<HTMLTextAreaElement>("cnf-view").value = lines.slice(0, 400).join("\n")
    + (lines.length > 400 ? `\nc ... ${lines.length - 400} more lines: download the file` : "");
  download("dl-cnf", p.cnf, `${cipher.name}.cnf`);
  download("dl-anf", p.anf, `${cipher.name}.anf`);
  $<HTMLButtonElement>("solve").disabled = false;
  $<HTMLButtonElement>("solve").classList.add("go");
  $<HTMLButtonElement>("count").disabled = false;
}

function stateTable(g: Grid, ref: Grid | null): HTMLElement {
  const t = el("div", "state");
  g.forEach((reg, i) => {
    const row = el("div", "state-row");
    row.append(el("span", "muted", `SR${i}`), el("code", "hex", "0x" + hex(reg)));
    const bits = el("code", "bits");
    reg.forEach((b, j) => {
      const s = el("span", ref && ref[i][j] !== b ? "diff" : "", b ? "1" : "0");
      bits.append(s);
    });
    row.append(bits);
    t.append(row);
  });
  return t;
}

function stat(k: string, v: string): HTMLElement {
  const d = el("div", "stat");
  d.append(el("div", "muted", k), el("div", "stat-v", v));
  return d;
}

function download(id: string, text: string, name: string) {
  const a = $<HTMLAnchorElement>(id);
  if (a.href.startsWith("blob:")) URL.revokeObjectURL(a.href);
  a.href = URL.createObjectURL(new Blob([text], { type: "text/plain" }));
  a.download = name;
}

const fmtMs = (ms: number) => ms < 1000 ? `${Math.round(ms)} ms` : `${(ms / 1000).toFixed(ms < 10000 ? 2 : 1)} s`;
const status = (m: string) => { $("status").textContent = m; };

function busy(b: boolean) {
  for (const id of ["generate", "experiment"]) $<HTMLButtonElement>(id).disabled = b;
  for (const id of ["solve", "count"]) $<HTMLButtonElement>(id).disabled = b || !problem;
  $<HTMLButtonElement>("stop").disabled = !b;
}

// ---------------------------------------------------------------- init

async function init() {
  try {
    const r = await fetch("version.txt", { cache: "no-store" });
    if (r.ok) version = (await r.text()).trim();
  } catch { /* no version.txt: nothing is cached */ }
  $("version").textContent = version;

  const sel = $<HTMLSelectElement>("cipher");
  sel.replaceChildren(...CIPHERS.map((c) => {
    const o = el("option", "", c.label);
    o.value = c.name;
    return o;
  }));
  sel.onchange = () => {
    problem = null;
    $<HTMLButtonElement>("solve").classList.remove("go");
    busy(false);
    loadCipher(sel.value);
  };
  $<HTMLSelectElement>("file").onchange = () => {
    $<HTMLTextAreaElement>("file-text").value = files[$<HTMLSelectElement>("file").value];
  };
  $<HTMLTextAreaElement>("file-text").oninput = () => {
    files[$<HTMLSelectElement>("file").value] = $<HTMLTextAreaElement>("file-text").value;
    if ($<HTMLSelectElement>("file").value === "config") configChanged();
  };
  $("reset").onclick = () => loadCipher(cipher.name);
  $("generate").onclick = onGenerate;
  $("solve").onclick = onSolve;
  $("count").onclick = onCount;
  $("experiment").onclick = onExperiment;
  $("stop").onclick = stopAll;
  loadCipher(CIPHERS[0].name);
  busy(false);
}

if (typeof document !== "undefined") init();
