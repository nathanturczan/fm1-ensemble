// SPDX-License-Identifier: MPL-2.0
// The installer page in a real Chromium, with the pretend FM-1 (fake_fm1.js) in place of Web MIDI. A Playwright
// function: give it a page. Serve docs/install first (python3 -m http.server 8765 --bind 127.0.0.1, from
// docs/install). The page under test never reaches the computer's real MIDI: before its script runs, Web MIDI is
// either the pretend FM-1 (#fake=MODE) or taken away altogether, as in Safari.
async (page) => {
  const URL0 = "http://127.0.0.1:8765/index.html", SITE = "http://127.0.0.1:8765/";
  const SHOTS = "/private/tmp/claude-502/s/407097331557/scratchpad/install_shots";
  const get = async (rel) => (await page.context().request.get(SITE + rel)).body();
  const PKG = /"pkg": "([^"]+)"/.exec((await get("index.html")).toString("utf8"))[1];
  const pkg = await get(PKG), Buf = pkg.constructor, shot = (f) => SHOTS + "/" + f;
  const out = [], check = (ok, msg) => out.push(`${ok ? "ok  " : "FAIL"} ${msg}`);
  await page.addInitScript({ content: (await get("test/fake_fm1.js")).toString("utf8") +
    `\nif (!window.__fake) Object.defineProperty(navigator, "requestMIDIAccess", { configurable: true, value: undefined });` });
  await page.setViewportSize({ width: 900, height: 1100 });
  let n = 0;
  const open = async (mode) => {
    await page.goto(`${URL0}?t=${++n}${mode ? `#fake=${mode}&pkg=${PKG}` : ""}`);
    if (mode) await page.waitForFunction(() => !document.getElementById("go").disabled, null, { timeout: 10000 });
  };
  const text = (id) => page.evaluate((i) => document.getElementById(i).textContent.trim(), id);
  const stat = () => page.evaluate(() => window.__fake.stat);
  // press Install, pass the first question (the backup box ticked); -> the second question's text, or null if none came
  const start = async (button = "#go") => {
    await page.click(button);
    await page.waitForSelector("dialog#confirm[open]");
    const blocked = await page.evaluate(() => document.getElementById("confirmgo").disabled);
    await page.check("#bakok");
    await page.click("#confirmgo");
    try { await page.waitForSelector("dialog#appask[open]", { timeout: 6000 }); } catch (_) { return { blocked, ask: null }; }
    return { blocked, ask: (await text("appaskt")).replace(/\s+/g, " ") };
  };
  const settled = async (ms = 60000) => {
    await page.waitForFunction(() => /^Done/.test(document.getElementById("status").textContent) || document.getElementById("alert").textContent !== "", null, { timeout: ms });
    return { status: await text("status"), alert: await text("alert") };
  };

  // no Web MIDI (Safari, Firefox, an iPhone)
  await open(null);
  await page.waitForFunction(() => document.getElementById("alert").textContent !== "");
  check(/cannot reach a MIDI device/.test(await text("alert")) && /command line/.test(await text("alert")) &&
    await page.evaluate(() => document.getElementById("go").disabled), "no Web MIDI: said plainly, Install stays off, the command line pointed to");
  await page.screenshot({ path: shot("no_webmidi.png"), fullPage: true });

  // the whole install
  await open("ok");
  check(/Scale Navigator Ensemble \d/.test(await text("status")), `ready: "${await text("status")}"`);
  await page.screenshot({ path: shot("ready.png"), fullPage: true });
  let q = await start();
  check(q.blocked, "the first question's Install is off until the box is ticked");
  check(q.ask && /FM-1_5700/.test(q.ask) && /ENSEMBLE FM-1/.test(q.ask) && /Running/.test(q.ask), `the FM-1 and the package are named before writing: "${q.ask}"`);
  check((await stat()).upgrades === 0, "nothing was sent to start an update before the second Install");
  await page.screenshot({ path: shot("asking.png") });
  await page.click('#appaskrow button[value="go"]');
  let r = await settled();
  let s = await stat();
  check(r.status === "Done" && !r.alert, `the whole install ends "Done" (${r.status || r.alert})`);
  check(s.checked && s.written && s.bad === 0 && s.upgrades === 2, `the pretend FM-1 got the package's bytes for every part (${s.served} reads, ${s.bad} wrong)`);
  check(await page.evaluate(() => document.getElementById("bar").value === 100), "the bar is full");
  check(/Look for networks/.test(await text("wifistatus")), "after it, the Wi-Fi step is pointed to");
  await page.screenshot({ path: shot("done.png"), fullPage: true });

  // Cancel at the second question
  await open("ok");
  q = await start();
  await page.click('#appaskrow button[value="cancel"]');
  await page.waitForTimeout(1500);
  check((await stat()).upgrades === 0 && !(await page.evaluate(() => document.getElementById("go").disabled)), "Cancel at the second question: nothing sent, Install on again");

  // another instrument, a silent port
  await open("other");
  q = await start();
  r = await settled();
  check(q.ask === null && /not an FM-1/.test(r.alert) && (await stat()).upgrades === 0, `another instrument: "${r.alert}"`);
  await open("silent");
  q = await start();
  r = await settled();
  check(q.ask === null && /FM-1 not found/.test(r.alert) && !(await page.evaluate(() => document.getElementById("portpick").hidden)), `a silent port: "${r.alert.slice(0, 40)}...", the other ports listed`);

  // found in update mode; the cable out; a wrong name after
  await open("loader");
  q = await start();
  check(q.ask && /In update mode/.test(q.ask), "found in update mode: said so before writing");
  await page.click('#appaskrow button[value="go"]');
  r = await settled();
  check(r.status === "Done" && (await stat()).written, `the cut-off install is finished (${r.status || r.alert})`);
  await open("unplug");
  await start();
  await page.click('#appaskrow button[value="go"]');
  r = await settled();
  check(/connection was lost/.test(r.alert) && /Replug/.test(r.alert), `the cable out during the write: "${r.alert}"`);
  await page.screenshot({ path: shot("lost.png"), fullPage: true });
  await open("wrongback");
  await start();
  await page.click('#appaskrow button[value="go"]');
  r = await settled();
  check(/reports another version: FM-1_6010/.test(r.alert), `another name after the write: "${r.alert}"`);

  // a file from the computer
  await open("ok");
  await page.setInputFiles("#localfile", { name: "junk.fwsc", mimeType: "application/octet-stream", buffer: Buf.alloc(5000, 0x41) });
  await page.waitForFunction(() => document.getElementById("localstatus").textContent !== "");
  check(/not an FM-1 package/.test(await text("localstatus")) && await page.evaluate(() => document.getElementById("localgo").disabled), `a file that is no package: "${await text("localstatus")}"`);
  const bad = Buf.from(pkg);
  bad[bad.length >> 1] ^= 0xFF;
  await page.setInputFiles("#localfile", { name: "damaged.fwsc", mimeType: "application/octet-stream", buffer: bad });
  await page.waitForFunction(() => /damaged/.test(document.getElementById("localstatus").textContent));
  check(await page.evaluate(() => document.getElementById("localgo").disabled), `a package with one byte changed: "${await text("localstatus")}"`);
  await page.setInputFiles("#localfile", { name: PKG.split("/").pop(), mimeType: "application/octet-stream", buffer: pkg });
  await page.waitForFunction(() => !document.getElementById("localgo").disabled);
  q = await start("#localgo");
  check(q.ask && q.ask.includes(PKG.split("/").pop()), "this firmware's own package from the computer: accepted, and named in the second question");
  await page.click('#appaskrow button[value="go"]');
  r = await settled();
  s = await stat();
  check(r.status === "Done" && s.written && s.bad === 0, `it installs (${r.status || r.alert})`);

  // its Wi-Fi: the networks it hears, a short password, a wrong one, the right one, one that is not there, forgotten
  const wifi = async (re) => { await page.waitForFunction((x) => new RegExp(x).test(document.getElementById("wifistatus").textContent), re, { timeout: 30000 }); return text("wifistatus"); };
  await open("ok");
  await page.click("#wifilook");
  await wifi("^Choose");
  const nets = await page.evaluate(() => [...document.getElementById("wifinet").options].map((o) => o.textContent));
  check(nets.join("|") === "HALL 5|Cafe Upstairs|Another network: type its name", `the networks, the strongest first: ${nets.join(", ")}`);
  await page.fill("#wifipass", "short");
  await page.click("#wifijoin");
  check(/8 to 63/.test(await wifi("characters")) && !(await stat()).joined, "a short password is not sent");
  await page.screenshot({ path: shot("wifi.png"), fullPage: true });
  await page.fill("#wifipass", "wrong password");
  await page.click("#wifijoin");
  check(/may be wrong/.test(await wifi("wrong")), `a wrong password: "${await text("wifistatus")}"`);
  await page.fill("#wifipass", "practice-only");
  await page.press("#wifipass", "Enter");
  await wifi("is on HALL 5");
  check((await stat()).joined.join("|") === "HALL 5|practice-only", `joined: "${await text("wifistatus")}"`);
  check(await page.evaluate(() => document.getElementById("wifipass").value === "" && !JSON.stringify([localStorage, sessionStorage, location.href]).includes("practice-only")), "the password is kept nowhere in the page");
  await page.selectOption("#wifinet", "");
  await page.fill("#wifitype", "Elsewhere");
  await page.fill("#wifipass", "practice-only");
  await page.click("#wifijoin");
  check(/cannot find Elsewhere/.test(await wifi("cannot find")), "a typed name that is not there: said");
  await page.click("#wififorget");
  await wifi("forgotten");
  check(await page.evaluate(() => window.__fake.w.saved.length === 0), "its networks forgotten");
  await open("nowifi");
  await page.click("#wifilook");
  check(/install this firmware/.test(await wifi("^No FM-1")), "an older firmware: told to install first");
  return out.join("\n");
}
