// usage: node run_wasm.mjs GRAINOFSALT.js CIPHER_DIR OUT_DIR -- [grainofsalt options]
// Runs the WebAssembly build like the browser does: cipher files into its in-memory
// FS as /cipher, --crypto /cipher --outname /out/x, then the output files back out.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { createRequire } from "node:module";

const [js, cipherDir, outDir, sep, ...args] = process.argv.slice(2);
if (sep !== "--") throw new Error("usage: node run_wasm.mjs GRAINOFSALT.js CIPHER_DIR OUT_DIR -- [options]");

globalThis.Module = {
  noInitialRun: true,
  print: (t) => { if (process.env.WASM_STDOUT) process.stdout.write(t + "\n"); },
  printErr: (t) => process.stderr.write(t + "\n"),
  onRuntimeInitialized() {
    const FS = globalThis.Module.FS;
    const copyIn = (src, dst) => {
      FS.mkdir(dst);
      for (const e of fs.readdirSync(src, { withFileTypes: true })) {
        if (e.isDirectory()) copyIn(path.join(src, e.name), dst + "/" + e.name);
        else FS.writeFile(dst + "/" + e.name, fs.readFileSync(path.join(src, e.name)));
      }
    };
    copyIn(cipherDir, "/cipher");
    FS.mkdir("/out");
    let status = 0;
    try {
      globalThis.Module.callMain(["--crypto", "/cipher", "--outname", "/out/x", ...args]);
    } catch (x) {
      // exit() inside the tool throws ExitStatus; anything else is a crash
      if (typeof x?.status === "number") status = x.status;
      else {
        process.stderr.write(`${x?.stack ?? x}\n`);
        status = 1;
      }
    }
    fs.mkdirSync(outDir, { recursive: true });
    for (const f of FS.readdir("/out")) {
      if (f !== "." && f !== "..") fs.writeFileSync(path.join(outDir, f), FS.readFile("/out/" + f));
    }
    process.exitCode = status;
  },
};
// evaluated in the global scope, as importScripts() does in the browser worker,
// so that the script's top-level 'var Module' is the object above
const file = path.resolve(js);
globalThis.require = createRequire(file);
globalThis.__dirname = path.dirname(file);
globalThis.__filename = file;
vm.runInThisContext(fs.readFileSync(file, "utf8"), { filename: file });
