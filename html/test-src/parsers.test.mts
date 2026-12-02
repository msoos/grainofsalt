import { test } from "node:test";
import assert from "node:assert/strict";
import { CIPHERS } from "../ciphers.js";
import { parseConfig, parseState, parseSolver, stateOf, cnfStats, hex } from "../lib.js";

test("parsers", () => {
  assert.equal(hex([true, false, false, false, true, true, true, true]), "8f");
  assert.equal(parseState("UNSAT\n", [3]), null);
  assert.deepEqual(parseState("1 true\n2 false\n7 true\n", [2, 1]), { vars: [[1, 2], [7]], bits: [[true, false], [true]] });
  const s = parseSolver("s SATISFIABLE\nv 1 -2 3 0\ns SATISFIABLE\nv -1 -2 -3 0\ns UNSATISFIABLE\n");
  assert.equal(s.status, "SAT");
  assert.equal(s.models.length, 2);
  assert.deepEqual(stateOf(s.models[0], [[1, 2], [3]]), [[true, false], [true]]);
  assert.equal(parseSolver("s UNSATISFIABLE\n").status, "UNSAT");
  assert.deepEqual(cnfStats("c t pmc\np cnf 3 3\n1 2 0\nx1 3 0\n-2 0\n"), { vars: 3, clauses: 2, xors: 1 });
  for (const c of CIPHERS) {
    const cfg = parseConfig(c.text);
    assert.ok(cfg.srSizes.length > 0 && cfg.label && cfg.outputs! > 0 && cfg.karnaugh !== undefined && cfg.helpBits! > 0, c.name);
  }
  assert.deepEqual(parseConfig("# c\ninit_clock = 4\nsr_size = 3, 5  # x\n[defaults]\noutputs = 9\n[output]\nsr0-1\n"),
    { label: "", srSizes: [3, 5], filters: 0, initClock: 4, outputs: 9, karnaugh: undefined, helpBits: undefined, init: undefined });
});
