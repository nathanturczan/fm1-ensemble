// SPDX-License-Identifier: MPL-2.0
// The bridge page in a real Chromium, with pretend FM-1s (fake_midi.js) in place of Web MIDI. A Playwright function:
// give it a page. Serve docs first (python3 -m http.server 8766 --bind 127.0.0.1, from docs). The page under test
// never reaches the computer's real MIDI. Two parts: the page with pretend rooms (every step in its own hands), then
// the page as it is, reading the real LA Laptop Orchestra as a guest (it only reads), to show that the copy of
// Firebase in vendor/ signs in, listens, and lists.
async (given) => {
  const own = await given.context().browser().newContext();   // a browser of its own each run: nothing kept from the last
  const page = await own.newPage();
  const SITE = "http://127.0.0.1:8766/", URL0 = SITE + "bridge/index.html";
  const SHOTS = "/private/tmp/claude-502/s/407097331557/scratchpad/bridge_shots";
  const get = async (rel) => (await page.context().request.get(SITE + rel)).body();
  const out = [], check = (ok, msg) => out.push(`${ok ? "ok  " : "FAIL"} ${msg}`);
  const fakeMidi = (await get("bridge/test/fake_midi.js")).toString("utf8");
  const ROOMS = `window.__bridgeTest = { repeat: 1, quiet: 3, rooms: (() => {
    const C = { scaleData: "c_diatonic", roomName: "LA Laptop Orchestra", bpm: 96, scaleInfo: { pitchClasses: [0,2,4,5,7,9,11], root: 0, name: "c_diatonic" },
                chordInfo: { pitchClasses: [7,10,2,5], root: 7, name: "_m7-1" } };
    const docs = { "la-laptop-orchestra": C, "other": { scaleData: "octatonic_2", roomName: "Other \\u266d" }, "empty": { roomName: "Empty" } }, subs = {};
    const slug = (s) => s.toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-+|-+$/g, "");
    return { docs, C, lists: 0,
      async find(t) { for (const id of [t, slug(t)]) if (docs[id]) return { id, name: docs[id].roomName }; return null; },
      watch(id, onData, onHow) { onHow("listening"); subs[id] = onData; setTimeout(() => subs[id] && onData(docs[id] || null), 0); return () => { delete subs[id]; }; },
      async list() { this.lists++; return [["la-laptop-orchestra", "LA Laptop Orchestra"], ["other", "Other \\u266d"]]; },
      push(id, data) { docs[id] = data; if (subs[id]) subs[id](data); } };
  })() };`;
  await page.setViewportSize({ width: 900, height: 1300 });
  await page.context().grantPermissions(["midi"], { origin: "http://127.0.0.1:8766" });
  const text = (id) => page.evaluate((i) => document.getElementById(i).textContent.trim().replace(/\s+/g, " "), id);
  const fm = (i) => page.evaluate((k) => { const f = window.__fake.fm1s[k]; return { states: f.states, nexts: f.nexts, beats: f.beats, lists: f.lists, dropped: f.dropped, raw: f.raw.length }; }, i);
  const until = (fn, arg, ms = 8000) => page.waitForFunction(fn, arg, { timeout: ms });

  // ---- no Web MIDI (Safari, Firefox, an iPhone)
  let ctx = await page.context().browser().newContext(), p2 = await ctx.newPage();
  await p2.addInitScript({ content: `Object.defineProperty(navigator, "requestMIDIAccess", { configurable: true, value: undefined });` });
  await p2.goto(URL0 + "?t=0");
  await p2.waitForFunction(() => document.getElementById("alert").textContent !== "");
  check(/cannot reach a MIDI device/.test(await p2.evaluate(() => document.getElementById("alert").textContent)) &&
    await p2.evaluate(() => document.getElementById("go").disabled), "no Web MIDI: said plainly, Follow stays off, the command line pointed to");
  await ctx.close();

  // ---- pretend rooms, two pretend FM-1s
  await page.addInitScript({ content: fakeMidi + "\n" + ROOMS + "\ntry { if (!/keep/.test(location.search)) localStorage.clear(); } catch (_) {}" });
  await (await page.context().newCDPSession(page)).send("Network.setCacheDisabled", { cacheDisabled: true });   // (the files as they are now)
  await page.goto(URL0 + "?t=1#fake=2");
  check(await page.evaluate(() => document.getElementById("room").value) === "LA Laptop Orchestra", "the page opens on LA Laptop Orchestra");
  check((await fm(0)).raw === 0, "nothing is sent before Follow");
  await page.click("#go");
  await until(() => window.__fake.fm1s[0].states.length >= 1 && window.__fake.fm1s[1].states.length >= 1);
  let a = await fm(0);
  check(a.states[0].scaleMask === 0xab5 && a.states[0].chord === "G m7" && a.states[0].bpm10 === 960 && a.states[0].room === "LA Laptop Orchestra" && a.dropped === 0,
    "Follow: both FM-1s take the state whole: " + JSON.stringify(a.states[0]));
  check(await text("f-scale") === "C diatonic" && await text("f-chord") === "G m7" && await text("f-bpm") === "96 bpm" &&
    await text("f-ens") === "LA Laptop Orchestra" && await text("f-fm1") === "ENSEMBLE FM-1, ENSEMBLE FM-1" && await text("f-next") === "nothing",
    `the page shows what is sent: ${await text("f-scale")} | ${await text("f-chord")} | ${await text("f-bpm")} | ${await text("f-fm1")}`);
  check(/^Following LA Laptop Orchestra/.test(await text("status")) && !(await page.evaluate(() => document.getElementById("running").hidden)),
    "it says it is following, and to keep the page open");
  // who is there: each pretend FM-1 answers a state with its ID and what it is doing
  await until(() => /FM1-3B9C/.test(document.getElementById("f-here").textContent));
  check(await text("f-here") === "FM1-0A01: PLAY running, arp on; FM1-3B9C: playing by hand", "each FM-1 is listed by its ID with what it is doing: " + await text("f-here"));
  await page.evaluate(() => { window.__fake.fm1s[1].flags = 1; });
  await until(() => /FM1-0A01: PLAY running;/.test(document.getElementById("f-here").textContent), null, 4000);
  check(true, "a change in what it does shows at its next answer");
  await page.evaluate(() => { const f = window.__fake.fm1s[1]; f.say([0xbf, 61, 1]); f.say([0xbf, 62, 2]); f.say([0xbf, 63, 3]); f.say([0xbf, 64, 0]); f.say([0xbf, 65, 0]); });
  await page.waitForTimeout(300);
  check(!/FM1-4103/.test(await text("f-here")), "a message whose check is wrong lists no one");
  await page.evaluate(() => { window.__fake.fm1s[1].devId = undefined; });      // it stops answering
  await until(() => document.getElementById("f-here").textContent === "FM1-3B9C: playing by hand", null, 8000);
  check(true, "an FM-1 that stops answering is dropped after the silence (3 s in this test; 20 in use)");
  await page.evaluate(() => { window.__fake.fm1s[1].devId = 0x0a01; window.__fake.fm1s[1].flags = 0; });
  await page.screenshot({ path: SHOTS + "/following.png", fullPage: true });
  await until(() => window.__fake.fm1s[0].states.length >= 3, null, 6000);
  check(true, "the state is repeated while nothing changes (every second in this test; five in use)");

  // the ensemble renamed: on the FM-1s and the page at once, not at the next repeat
  await page.evaluate(() => { window.__bridge.repeat = 60; const r = window.__bridgeTest.rooms; r.push("la-laptop-orchestra", { ...r.C, roomName: "LALORK Tuesday" }); });
  await until(() => window.__fake.fm1s[0].states.slice(-1)[0].room === "LALORK Tuesday", null, 2000);
  check(await text("f-ens") === "LALORK Tuesday" && /^Following LALORK Tuesday/.test(await text("status")), "the ensemble renamed is sent and shown at once");
  await page.evaluate(() => { window.__bridge.repeat = 1; const r = window.__bridgeTest.rooms; r.push("la-laptop-orchestra", r.C); });

  // a hover, then a change
  await page.evaluate(() => { const r = window.__bridgeTest.rooms; r.push("la-laptop-orchestra", { ...r.C, hoverScale: "g_diatonic", hoverScaleInfo: { pitchClasses: [0,2,4,6,7,9,11], root: 7 }, hoverChord: "d_7-0", hoverChordInfo: { pitchClasses: [2,6,9,0], root: 2, name: "_7-0" } }); });
  await until(() => document.getElementById("f-next").textContent !== "nothing");
  a = await fm(0);
  check(a.nexts[a.nexts.length - 1].scaleRoot === 7 && a.nexts[a.nexts.length - 1].chordRoot === 2 && await text("f-next") === "G diatonic, D F\u266f A C",
    "a hover reaches the FM-1s as what comes next: " + await text("f-next"));
  await page.evaluate(() => { const r = window.__bridgeTest.rooms; r.push("la-laptop-orchestra", { scaleData: "custom_q1", roomName: "LA Laptop Orchestra", bpm: 162, scaleInfo: { pitchClasses: [0,1,3,5,6,7.5,10], root: 1, name: "D\u266d dia (A\u266d \u00bd\u266d)" } }); });
  await until(() => /bent/.test(document.getElementById("f-scale").textContent));
  a = await fm(0);
  const last = a.states[a.states.length - 1];
  check(last.tuning && last.tuning[8] === -500 && last.scaleName === "Db dia (Ab<)" && last.bpm10 === 1620 && await text("f-chord") === "none" && a.dropped === 0 &&
    await text("f-scale") === "D\u266d dia (A\u266d \u00bd\u266d) (keys bent)",
    "a quarter-tone scale goes as a bent key, and the page says so: " + await text("f-scale"));

  // SEL on an FM-1: the list, then a choice
  await page.evaluate(() => window.__fake.fm1s[1].say([0xbf, 113, 0]));
  await until(() => window.__fake.fm1s[1].lists.length === 1);
  check(JSON.stringify((await fm(1)).lists[0]) === JSON.stringify({ names: ["LA Laptop Orchestra", "Other b"], current: 0 }), "SEL on an FM-1 is answered with the ensembles");
  await page.evaluate(() => window.__fake.fm1s[1].say([0xbf, 113, 2]));
  await until(() => document.getElementById("f-scale").textContent === "octatonic 2");
  a = await fm(0);
  check(a.states[a.states.length - 1].room === "Other b" && await page.evaluate(() => document.getElementById("room").value) === "Other \u266d" && await text("f-bpm") === "not said",
    "the FM-1's choice is followed by the page and by every FM-1; a scale of limited transposition is named without a root: " + await text("f-scale"));

  // the list on the page
  await page.click("#showlist");
  await until(() => document.querySelectorAll("#ensembles button").length === 2);
  check(await page.evaluate(() => document.querySelector('#ensembles button[aria-pressed="true"]').textContent) === "Other \u266d", "the page's own list marks the ensemble followed");
  await page.click('#ensembles button[data-id="la-laptop-orchestra"]');
  await until(() => /bent/.test(document.getElementById("f-scale").textContent));
  check(true, "choosing from the page's list follows it");

  // a name that is no ensemble; an ensemble with no scale yet
  await page.fill("#room", "No Such Band");
  await page.click("#go");
  await until(() => /No ensemble called/.test(document.getElementById("status").textContent));
  let n = (await fm(0)).states.length;
  await page.waitForTimeout(1300);
  check((await fm(0)).states.length > n, "a name that is no ensemble: said, and the one followed goes on");
  await page.fill("#room", "empty");
  await page.press("#room", "Enter");
  await until(() => /no scale yet/.test(document.getElementById("status").textContent));
  n = (await fm(0)).states.length;
  await page.waitForTimeout(1300);
  check((await fm(0)).states.length === n, "an ensemble with no scale yet: said, and nothing is sent");

  // an ensemble deleted while it is followed
  await page.fill("#room", "LA Laptop Orchestra");
  await page.click("#go");
  await until(() => /^Following/.test(document.getElementById("status").textContent));
  await page.evaluate(() => { const r = window.__bridgeTest.rooms; r.kept = r.docs["la-laptop-orchestra"]; r.push("la-laptop-orchestra", null); });
  await until(() => /no longer there/.test(document.getElementById("status").textContent));
  n = (await fm(0)).raw;
  await page.waitForTimeout(2300);
  check((await fm(0)).raw === n && /Nothing is being sent/.test(await text("status")) && /gone/.test(await text("f-when")),
    "an ensemble deleted: said, and its last harmony is not repeated: " + await text("status"));
  await page.evaluate(() => { const r = window.__bridgeTest.rooms; r.push("la-laptop-orchestra", r.kept); });
  await until(() => /^Following/.test(document.getElementById("status").textContent));
  await page.waitForTimeout(300);
  check((await fm(0)).raw > n, "the ensemble back: followed again without a press");

  // the bar counted here
  await page.fill("#room", "LA Laptop Orchestra");
  await page.click("#go");
  await until(() => /^Following/.test(document.getElementById("status").textContent));
  await page.fill("#bar", "7/8");
  await page.check("#own");
  await until(() => window.__fake.fm1s[0].beats.length >= 4, null, 6000);
  a = await fm(0);
  check(a.beats.every((b) => b.num === 7 && b.den === 8 && b.play === 2) && a.dropped === 0, "the bar counted here: beats in 7/8 reach the FM-1s");
  await page.fill("#bar", "4/3");
  await page.press("#bar", "Tab");
  check(/time signature/.test(await text("status")), "a time signature that is not one is said, not sent");
  await page.uncheck("#own");

  // a reload goes on by itself; Stop stops
  await page.goto(URL0 + "?keep=1#fake=2");
  await until(() => window.__fake.fm1s[0].states.length >= 1);
  check(true, "opened again with MIDI allowed, the page goes on following without a press");
  await page.click("#stop");
  n = (await fm(0)).raw;
  await page.waitForTimeout(1500);
  check((await fm(0)).raw === n && /^Stopped/.test(await text("status")), "Stop: nothing more is sent");
  check(await text("f-here") === "no FM-1 has answered yet", "Stop: the list of who is there is cleared");
  const before = await page.evaluate(() => window.__bridgeTest.rooms.lists);
  await page.evaluate(() => { window.__fake.fm1s[0].say([0xbf, 113, 0]); window.__fake.fm1s[0].say([0xbf, 113, 2]); });
  await page.waitForTimeout(600);
  check((await fm(0)).raw === n && await page.evaluate(() => window.__bridgeTest.rooms.lists) === before && /^Stopped/.test(await text("status")),
    "stopped: SEL on an FM-1 is not answered, a choice is not followed, and the page does not say Following");
  await page.click("#go");
  await until((was) => window.__fake.fm1s[0].raw.length > was && /^Following/.test(document.getElementById("status").textContent), n);
  check(true, "Follow after Stop: it goes on");
  await page.click("#stop");
  check((await fm(0)).dropped === 0 && (await fm(1)).dropped === 0, "no pretend FM-1 dropped a message");

  // ---- the page as it is: the real rooms, read as a guest
  ctx = await page.context().browser().newContext(); p2 = await ctx.newPage();
  const errors = [];
  p2.on("pageerror", (e) => errors.push(String(e)));
  await p2.addInitScript({ content: fakeMidi });
  await p2.setViewportSize({ width: 900, height: 1300 });
  await p2.goto(URL0 + "?t=2#fake=1");
  await p2.click("#go");
  await p2.waitForFunction(() => window.__fake.fm1s[0].states.length >= 1 || /no scale yet|No connection|Could not/.test(document.getElementById("status").textContent + document.getElementById("alert").textContent), null, { timeout: 30000 });
  const live = await p2.evaluate(() => ({ st: window.__fake.fm1s[0].states[0] || null, dropped: window.__fake.fm1s[0].dropped, status: document.getElementById("status").textContent,
    how: document.getElementById("f-how").textContent, scale: document.getElementById("f-scale").textContent, chord: document.getElementById("f-chord").textContent, bpm: document.getElementById("f-bpm").textContent }));
  check(live.st && live.st.room === "LA Laptop Orchestra" && live.dropped === 0 && /^listened/.test(live.how),
    `the real LA Laptop Orchestra, read as a guest and listened to: ${live.scale} | ${live.chord} | ${live.bpm} (${live.status})`);
  await p2.click("#showlist");
  await p2.waitForFunction(() => document.querySelectorAll("#ensembles button").length > 0 || /No connection|No ensembles/.test(document.getElementById("status").textContent), null, { timeout: 30000 });
  const names = await p2.evaluate(() => Array.from(document.querySelectorAll("#ensembles button")).map((b) => b.textContent));
  check(names.length >= 1 && names.length <= 12 && names[0] === "LA Laptop Orchestra", `the real list of ensembles: ${names.length}, the house ensemble first`);
  check(errors.length === 0, "no error in the page: " + errors.join("; "));
  await p2.screenshot({ path: SHOTS + "/live.png", fullPage: true });
  await ctx.close();
  await own.close();
  return out.join("\n");
}
