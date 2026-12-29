import { readFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { dirname } from "node:path";
import { fileURLToPath } from "node:url";
import { runProof } from "./proof.mjs";

// The Emscripten glue is a classic script / CommonJS factory, but the
// surrounding package.json is "type": "module", so require()/import of the
// .js file yields an empty namespace. Evaluate it with a CommonJS shim,
// exactly as a browser classic <script> tag would expose the factory.
const gluePath = fileURLToPath(new URL("../mgba-splitscreen-web.js", import.meta.url));
const glueCode = await readFile(gluePath, "utf8");
const fakeModule = { exports: {} };
const factory = new Function("module", "exports", "require", "__dirname", "__filename",
  glueCode + "\nreturn module.exports;")(
  fakeModule, fakeModule.exports, createRequire(import.meta.url),
  dirname(gluePath), gluePath);
if (typeof factory !== "function") {
  throw new Error("MgbaSplitScreenWasm factory not found in glue");
}
const source = await readFile(new URL("./synthetic.lua", import.meta.url), "utf8");

try {
  const Module = await factory({
    locateFile: (name) => fileURLToPath(new URL("../" + name, import.meta.url))
  });
  console.log(JSON.stringify(await runProof(Module, source), null, 2));
} catch (error) {
  console.error(error);
  process.exitCode = 1;
}
