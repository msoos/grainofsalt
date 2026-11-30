import { test } from "node:test";
import { T, cipherTest } from "./common.mjs";

test("trivium: generate, the real state satisfies it, solve", T, () => cipherTest("trivium"));
