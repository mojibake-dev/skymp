// Every service the client defines is constructed at the bundle's start (src/index.ts), which no test runs: a service
// whose handlers pass their tests and is never constructed does nothing in the game.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import * as fs from "fs";
import * as path from "path";

// the client's sources, from the compiled test's place (build/test/test)
const SRC = path.join(__dirname, "..", "..", "..", "src");

test("every ClientListener service under src/services/services is constructed in src/index.ts", () => {
  const index = fs.readFileSync(path.join(SRC, "index.ts"), "utf8");
  const dir = path.join(SRC, "services", "services");
  const missing: string[] = [];
  let services = 0;
  fs.readdirSync(dir).forEach((file) => {
    const text = fs.readFileSync(path.join(dir, file), "utf8");
    const found = /export class (\w+) extends ClientListener/g;
    let m: RegExpExecArray | null;
    while ((m = found.exec(text)) !== null) {
      services++;
      if (!index.includes(`new ${m[1]}(`)) {
        missing.push(m[1]);
      }
    }
  });
  assert.ok(services > 0);
  assert.deepEqual(missing, []);
});
