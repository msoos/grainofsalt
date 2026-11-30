import { test } from "node:test";
import assert from "node:assert/strict";
import { parseSolver } from "../lib.js";
import { T, cipher, cms, generate, params } from "./common.mjs";

test("a wrongly guessed help bit makes it UNSAT", T, async () => {
  const c = cipher("crypto1");
  // 40 random help bits: the guess is right with probability 2^-40, and wrong ones contradict at once
  const g = await generate(c, params(c, { helpBits: 40, helpCorrect: false }));
  assert.equal(g.state, null);
  assert.equal(parseSolver((await cms(g.cnf)).stdout).status, "UNSAT");
});
