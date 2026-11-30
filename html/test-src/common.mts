// Shared by the tests: the page's command lines through grainofsalt.js and cryptominisat5.js.
// One test file per case, so that node --test runs them in parallel.

import assert from "node:assert/strict";
import { CIPHERS, CipherDef } from "../ciphers.js";
import { Params, CIPHER_DIR, OUT, generatorArgs, parseConfig, parseState, parseSolver, stateOf } from "../lib.js";
import { runTool } from "./tools.mjs";

const dec = (b: Uint8Array) => new TextDecoder().decode(b);
export const T = { timeout: 30000 };

export const cipher = (name: string) => CIPHERS.find((x) => x.name === name)!;

export function params(c: CipherDef, over: Partial<Params> = {}): Params {
  return { outputs: c.outputs, helpBits: c.helpBits, helpCorrect: true, init: false, karnaugh: c.karnaugh,
    xorcut: 7, xorClauses: false, extMonomials: true, propagate: true, seed: 0, ...over };
}

export async function generate(c: CipherDef, p: Params) {
  const files: Record<string, string> = {};
  for (const [f, t] of Object.entries(c.files)) files[`${CIPHER_DIR}/${f}`] = t;
  const cfg = parseConfig(c.files["config"]);
  const outs = [`${OUT}-1.cnf`, `${OUT}-1.output`, `${OUT}-1.anf`];
  const r = await runTool("grainofsalt", generatorArgs(p, cfg.initClock), files, outs);
  assert.equal(r.status, 0, r.stdout.slice(-500) + r.stderr);
  return { cfg, cnf: dec(r.files[outs[0]]), state: parseState(dec(r.files[outs[1]]), cfg.srSizes), anf: dec(r.files[outs[2]]) };
}

// every solve is capped: --maxtime does not work in wasm (no getrusage), conflicts do
export const cms = (cnf: string, args: string[] = [], extra: Record<string, string> = {}) =>
  runTool("cryptominisat5", ["--verb", "0", "--maxconfl", "200000", ...args, "/in.cnf"], { "/in.cnf": cnf, ...extra });

export async function cipherTest(name: string) {
  const c = cipher(name);
  const g = await generate(c, params(c));
  assert.ok(g.state, "correct help bits must give a state");
  assert.match(g.cnf, /^c p show /m);
  assert.ok(g.anf.length > 0);
  const assume = g.state!.vars.flat().map((v, i) => (g.state!.bits.flat()[i] ? v : -v));
  const t = await cms(g.cnf, ["--assump", "/assump"], { "/assump": assume.join("\n") + "\n" });
  assert.equal(parseSolver(t.stdout).status, "SAT", "the real state must satisfy the CNF");
  const r = parseSolver((await cms(g.cnf)).stdout);
  assert.equal(r.status, "SAT");
  assert.equal(stateOf(r.models[0], g.state!.vars).flat().length, g.cfg.srSizes.reduce((a, b) => a + b, 0));
}
