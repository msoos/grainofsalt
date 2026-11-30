import { test } from "node:test";
import { T, cipherTest } from "./common.mjs";

test("bivium: generate, the real state satisfies it, solve", T, () => cipherTest("bivium"));
