import { test } from "node:test";
import { T, cipherTest } from "./common.mjs";

test("crypto1: generate, the real state satisfies it, solve", T, () => cipherTest("crypto1"));
