import { test } from "node:test";
import { T, cipherTest } from "./common.mjs";

test("hitag2: generate, the real state satisfies it, solve", T, () => cipherTest("hitag2"));
