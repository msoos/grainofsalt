import { test } from "node:test";
import assert from "node:assert/strict";
import { parseSolver, stateOf } from "../lib.js";
import { T, cipher, cms, generate, params } from "./common.mjs";

test("counting the states that give the keystream", T, async () => {
  const c = cipher("crypto1");
  const g = await generate(c, params(c, { helpBits: 20 }));
  const r = parseSolver((await cms(g.cnf, ["--maxsol", "100"])).stdout);
  assert.ok(r.models.length >= 1);
  const truth = g.state!.bits.flat();
  assert.ok(r.models.some((m) => stateOf(m, g.state!.vars).flat().every((b, i) => b === truth[i])),
    "the real state is among the solutions");
});
