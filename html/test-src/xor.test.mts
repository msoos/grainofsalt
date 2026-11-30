import { test } from "node:test";
import assert from "node:assert/strict";
import { cnfStats, parseSolver } from "../lib.js";
import { T, cipher, cms, generate, params } from "./common.mjs";

test("native XOR clauses are solved too", T, async () => {
  const c = cipher("bivium");
  const g = await generate(c, params(c, { xorClauses: true }));
  assert.ok(cnfStats(g.cnf).xors > 0);
  assert.equal(parseSolver((await cms(g.cnf)).stdout).status, "SAT");
});
