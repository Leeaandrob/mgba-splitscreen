// Browser proof runner: serves nothing itself; expects proof.html reachable
// at PROOF_URL (default http://127.0.0.1:8931/mgba-splitscreen/web/proof/proof.html)
// and playwright-core installed (npm i playwright-core &&
// npx playwright-core install --only-shell chromium).
import { chromium } from "playwright-core";

const url = process.env.PROOF_URL ||
  "http://127.0.0.1:8931/mgba-splitscreen/web/proof/proof.html";
const browser = await chromium.launch();
try {
  const page = await browser.newPage();
  const consoleLines = [];
  page.on("console", (msg) => consoleLines.push(msg.type() + ": " + msg.text()));
  page.on("pageerror", (err) => consoleLines.push("pageerror: " + err.message));
  await page.goto(url);
  await page.waitForFunction(
    () => window.__proofResult || window.__proofError, null, { timeout: 60000 });
  const result = await page.evaluate(() => window.__proofResult || null);
  const error = await page.evaluate(() => window.__proofError || null);
  console.log(JSON.stringify({ url, result, error, console: consoleLines }, null, 2));
  if (!result) process.exitCode = 1;
} finally {
  await browser.close();
}
