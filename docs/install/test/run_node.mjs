// SPDX-License-Identifier: MPL-2.0
// The installer page against a pretend FM-1 (fake_fm1.js), under node: no instrument, no browser.
//   node docs/install/test/run_node.mjs
// 1. The page as made: its script parses, holds fm1-base's three libraries as make_site inlines them, and names the
//    package beside it, whose identity is this firmware's.
// 2. fm1-base's Updater (the code the page inlines) with this project's package through every case of the pretend
//    FM-1: the whole install, another instrument, a port that says nothing, a check that stalls, the cable out during
//    the write, a part asked twice, an install found cut off, a wrong name after the write.
import fs from "fs";
import path from "path";
import vm from "vm";
import os from "os";
import { execFileSync } from "child_process";
import { fileURLToPath } from "url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const INSTALL = path.resolve(HERE, ".."), ROOT = path.resolve(INSTALL, "../.."), WEB = path.join(ROOT, "base", "web");
const { Updater, hasLoader } = await import(path.join(WEB, "fm1ota.js"));
const { productOf, logicalImage, checkUfw } = await import(path.join(WEB, "fm1pkg.js"));
vm.runInThisContext(fs.readFileSync(path.join(HERE, "fake_fm1.js"), "utf8"));

let fails = 0;
const check = (ok, msg) => { console.log(`${msg.padEnd(86)} ${ok ? "ok" : "FAIL"}`); if (!ok) fails++; };

// ---- 1. the page as made
const html = fs.readFileSync(path.join(INSTALL, "index.html"), "utf8");
const script = /<script type="module">([\s\S]*)<\/script>/.exec(html)[1];
let parses = true;
const tmp = path.join(fs.mkdtempSync(path.join(os.tmpdir(), "fm1-page-")), "page.mjs");
fs.writeFileSync(tmp, script);
try { execFileSync(process.execPath, ["--check", tmp], { stdio: "pipe" }); } catch (_) { parses = false; }
fs.rmSync(path.dirname(tmp), { recursive: true });
check(parses, "the page's script parses");
const strip = (s) => s.replace(/^export\s+/gm, "").replace(/^import .*?;\n/gm, "");
for (const f of ["fm1ports.js", "fm1pkg.js", "fm1ota.js"])
  check(script.includes(strip(fs.readFileSync(path.join(WEB, f), "utf8"))), `the page holds base/web/${f} unchanged`);
const meta = JSON.parse(/const meta = (\{.*?\});/.exec(script)[1]);
const raw = new Uint8Array(fs.readFileSync(path.join(INSTALL, meta.pkg)));
const image = logicalImage(raw);
check(productOf(raw) === meta.product && /^FM-1_57\d+$/.test(meta.product), `the package beside the page is ${meta.product}, as the page says`);
let ufw = null;
try { checkUfw(image); } catch (e) { ufw = e.message; }
check(ufw === null && hasLoader(image), "the package's checksums hold and it brings the update loader");
check(meta.boot === null && meta.res === null, "no m-bootloader and no resource region are offered");
check(!/https?:\/\/[^"' )]+\.(js|css|woff2?)\b/.test(html) && !/<link\b/.test(html) && !/<script[^>]+src=/.test(html),
  "the page loads no script, style, or font from anywhere");
for (const id of ["go", "localfile", "localgo", "stockfile", "stockgo", "confirm", "bakok", "appask"])
  check(html.includes(`id="${id}"`), `the page has #${id}`);

// ---- 2. the update against the pretend FM-1
async function run(mode, how = "install") {
  const dev = new FakeFM1({ raw, mode, gap: 300 });
  const up = new Updater(dev.access);
  up.pause = 0;
  const steps = [];
  let got = null, err = null;
  try {
    got = how === "resume" ? await up.resume(image, (k) => { if (steps.at(-1) !== k) steps.push(k); }, meta.product)
                           : await up.install(image, meta.product, (k) => { if (steps.at(-1) !== k) steps.push(k); });
  } catch (e) { err = e; }
  return { dev, got, err, steps: steps.join(" ") };
}
const cases = await Promise.all([run("ok"), run("other"), run("silent"), run("stall"), run("unplug"), run("again"),
  run("loader", "resume"), run("wrongback")]);
const [ok, other, silent, stall, unplug, again, loader, wrongback] = cases;

check(!ok.err && ok.got === meta.product, `the whole install: back as ${ok.got} (${ok.err ? ok.err.code + ": " + ok.err.message : "no error"})`);
check(ok.steps === "start verify loader mode write reboot done", `its steps: ${ok.steps}`);
check(ok.dev.stat.bad === 0 && ok.dev.stat.checked && ok.dev.stat.written && ok.dev.stat.upgrades === 2,
  `every part asked was answered with the package's bytes (${ok.dev.stat.served} reads, ${ok.dev.stat.bad} wrong)`);
check(other.err && other.err.code === "model" && other.dev.stat.upgrades === 0, `another instrument: refused (${other.err && other.err.code}), no upgrade command sent`);
check(silent.err && silent.err.code === "notfound" && silent.dev.stat.upgrades === 0, `a port that says nothing: ${silent.err && silent.err.code}, no upgrade command sent`);
check(stall.err && stall.err.code === "stopped" && !stall.dev.stat.checked && !stall.dev.stat.written,
  `the check stalls: ${stall.err && stall.err.code}, the loader never started`);
check(unplug.err && unplug.err.code === "lost" && !unplug.dev.stat.written, `the cable out during the write: ${unplug.err && unplug.err.code}`);
check(!again.err && again.got === meta.product && again.dev.stat.bad === 0, `a part asked twice is answered twice, the same (${again.dev.stat.served} reads)`);
check(!loader.err && loader.got === true && loader.dev.stat.written && loader.dev.stat.upgrades === 1 && loader.dev.stat.bad === 0,
  `found in update mode: the write is finished (${loader.err ? loader.err.code : "done"})`);
check(wrongback.err && wrongback.err.code === "mismatch" && wrongback.err.detail === "FM-1_6010", `another name after the write: ${wrongback.err && wrongback.err.code} ${wrongback.err && wrongback.err.detail}`);

console.log(fails ? "INSTALLER PAGE TEST FAILED" : "installer page test passed");
process.exit(fails ? 1 : 0);
