// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 fm1-ensemble contributors
//
// The bridge page: the ensemble named, the room read (rooms.js), the state sent (bridge.js), and what is being
// sent shown. A test puts its own rooms in window.__bridgeTest (docs/bridge/test/browser_test.js).
import * as sn from "./snstate.js";
import { Bridge } from "./bridge.js";

const $ = (id) => document.getElementById(id);
const test = window.__bridgeTest || null;
const store = { get: (k) => { try { return localStorage.getItem("fm1-bridge-" + k); } catch (_) { return null; } },
                set: (k, v) => { try { localStorage.setItem("fm1-bridge-" + k, v); } catch (_) { /* private window */ } } };
let rooms = null, bridge = null, unwatch = null, ticker = null, lock = null, following = null, running = false;

const say = (text) => { $("status").textContent = text; };
const alertMsg = (text) => { $("alert").textContent = text; };
const fact = (id, text, none = false) => { const e = $(id); e.textContent = text; e.classList.toggle("none", none); };

// ---- words for what is sent ------------------------------------------------------------------------------------
const keys = (mask, from = 0) => Array.from({ length: 12 }, (_, i) => (from + i) % 12).filter((k) => (mask >> k) & 1)
  .map((k) => sn.shown(sn.PC_NAMES[k], false)).join(" ");

// A scale by its class: the root is only there to tell one transposition from another, and the three classes of
// limited transposition have a number and no root.
function scaleWords(mask, name = "", bent = false) {
  let w;
  if (name) w = sn.shown(name.split(sn.HALF_FLAT).join(" \u00bd\u266d").split(sn.HALF_SHARP).join(" \u00bd\u266f"), false);   // (the signs, as the host wrote them)
  else {
    const id = sn.knownScale(mask);
    const lim = id && /^(octatonic|hexatonic|whole_tone)_(\d)$/.exec(id);
    if (lim) w = lim[1].replace("_", " ") + " " + lim[2];
    else if (id) w = sn.shown(sn.PC_NAMES[sn.scaleFromId(id)[1]], false) + " " + id.slice(id.indexOf("_") + 1).replace("_", " ");
    else w = keys(mask) || "no keys";
  }
  return w + (bent ? " (keys bent)" : "");
}

function show(info) {
  const st = info.state, nx = info.next;
  fact("f-ens", info.title);
  fact("f-scale", scaleWords(st[0], st[7], !!st[6]));
  fact("f-chord", st[2] ? (st[5] ? sn.shown(st[5]) : keys(st[2], st[3])) : "none", !st[2]);
  if (nx.length) fact("f-next", [nx[0] !== st[0] ? scaleWords(nx[0]) : "", nx[2] ? keys(nx[2], nx[3]) : ""].filter(Boolean).join(", ") || "the same");
  else fact("f-next", "nothing", true);
  fact("f-bpm", st[4] === null ? "not said" : (Math.round(st[4] * 10) / 10) + " bpm", st[4] === null);
  if (info.to) fact("f-when", new Date().toLocaleTimeString() + (info.to.length ? "" : " (to no FM-1)"));
  ports();
}

// The FM-1s that have said they are there, each by its ID with what it is doing.
function who() {
  const seen = bridge ? Array.from(bridge.here.seen).sort((a, b) => (a[0] < b[0] ? -1 : 1)) : [];
  fact("f-here", seen.length ? seen.map(([name, [, flags]]) => name + ": " + (sn.Here.doing(flags) || "playing by hand")).join("; ")
    : "no FM-1 has answered yet", !seen.length);
}

function ports() {
  const names = bridge ? bridge.outs().map((o) => o.name) : [];
  fact("f-fm1", names.length ? names.join(", ") : "none found: plug one in and switch it on", !names.length);
}

// ---- running ---------------------------------------------------------------------------------------------------
// The clock: a worker's timer, which a browser does not slow as it does a hidden page's own.
function startTicker(fn) {
  try {
    const w = new Worker(URL.createObjectURL(new Blob(["setInterval(function(){postMessage(0)},20)"], { type: "text/javascript" })));
    w.onmessage = fn;
    return () => w.terminate();
  } catch (_) {
    const t = setInterval(fn, 20);
    return () => clearInterval(t);
  }
}

async function awake() {
  try { if (running && navigator.wakeLock && document.visibilityState === "visible") lock = await navigator.wakeLock.request("screen"); } catch (_) { /* not allowed: the page still runs */ }
}
document.addEventListener("visibilitychange", awake);

function applyBeat() {
  const bar = sn.barOf($("bar").value);
  $("bar").setAttribute("aria-invalid", bar ? "false" : "true");
  store.set("own", $("own").checked ? "1" : ""); if (bar) store.set("bar", bar.join("/"));
  if (bridge) bridge.ownBeat($("own").checked && bar ? bar : null);
  if ($("own").checked && !bar) say("A time signature is two numbers, like 4/4, 3/4, or 7/8: the lower one 2, 4, 8, or 16.");
}

async function follow(text) {
  if (!running) return false;
  say("Looking for " + text + " ...");
  let found;
  try { found = await rooms.find(text); } catch (e) { if (running) say("No connection to the ensembles (" + (e.message || e) + ")."); return false; }
  if (!running) return false;                              // (stopped while it was looked for)
  if (!found) { say(`No ensemble called "${text}". Use the name it has in the Dashboard, or the last part of its link.`); return false; }
  if (unwatch) unwatch();
  following = found;
  store.set("room", found.id); store.set("name", found.name);
  $("room").value = found.name;
  bridge.follow(found.id, found.name);
  fact("f-ens", found.name);
  mark();
  unwatch = rooms.watch(found.id, (data) => {
    if (!following || following.id !== found.id) return;
    if (data === null) {                                   // deleted: nothing more is sent, and it is said
      bridge.gone();
      say(`"${found.name}" is no longer there. Nothing is being sent; the FM-1s keep the last harmony and say LOST after 15 seconds. If it comes back this page goes on; or follow another ensemble.`);
      fact("f-when", "stopped: the ensemble is gone", true);
      return;
    }
    bridge.room(data);
    if (!bridge.cur) say(`"${found.name}" has no scale yet: waiting for its host.`);
    else say("Following " + (bridge.title || found.name) + ".");
  }, (how) => fact("f-how", how === "listening" ? "listened to: changes arrive as they happen" : "asked once a second"));
  return true;
}

async function start() {
  alertMsg("");
  $("go").disabled = true;
  try {
    if (!bridge) {
      say("Asking the browser for MIDI ...");
      const midi = await navigator.requestMIDIAccess({ sysex: false });
      say("Joining as a guest ...");
      rooms = test ? test.rooms : await (await import("./rooms.js")).openRooms();
      bridge = new Bridge({ midi, list: () => rooms.list(), onSent: show, onHere: who, repeat: (test && test.repeat) || 5,
                            onChoose: (id) => { follow(id); } });
      if (test && test.quiet) bridge.here.quiet = test.quiet;
      midi.onstatechange = () => { bridge.listen(); ports(); };
      window.__bridge = bridge;
    }
    const was = running;
    running = true;
    bridge.run(true);
    applyBeat();
    if (!(await follow($("room").value.trim() || "LA Laptop Orchestra"))) {
      if (!was) { running = false; bridge.run(false); }      // (nothing was being followed: still stopped)
      return;
    }
    if (!ticker) ticker = startTicker(() => bridge.tick(performance.now() / 1000));
    store.set("on", "1");
    $("running").hidden = false; $("stop").hidden = false;
    ports();
    awake();
  } catch (e) {
    alertMsg(e && e.name === "SecurityError" || e && e.name === "NotAllowedError"
      ? "The browser was not allowed to use MIDI. Allow it for this page (the icon beside the address), then press Follow."
      : "Could not start: " + (e && e.message || e));
    say("");
  } finally { $("go").disabled = false; }
}

function stop() {
  if (unwatch) unwatch();
  if (ticker) ticker();
  unwatch = ticker = null; running = false; following = null;
  if (bridge) { bridge.run(false); bridge.gone(); bridge.here.seen.clear(); who(); }
  if (lock) { lock.release().catch(() => {}); lock = null; }
  store.set("on", "");
  $("running").hidden = true; $("stop").hidden = true;
  mark();
  say("Stopped. The FM-1s keep the last harmony and say LOST after 15 seconds.");
}

// ---- the list of ensembles -------------------------------------------------------------------------------------
function mark() {
  for (const b of $("ensembles").querySelectorAll("button")) b.setAttribute("aria-pressed", following && b.dataset.id === following.id ? "true" : "false");
}

async function showList() {
  $("showlist").disabled = true;
  try {
    if (!rooms) rooms = test ? test.rooms : await (await import("./rooms.js")).openRooms();
    const list = await rooms.list();
    $("ensembles").replaceChildren(...list.map(([id, name]) => {
      const li = document.createElement("li"), b = document.createElement("button");
      b.type = "button"; b.className = "plain"; b.dataset.id = id; b.textContent = name;
      b.onclick = () => { $("room").value = id; start(); };
      li.append(b);
      return li;
    }));
    mark();
    if (!list.length) say("No ensembles are open right now.");
  } catch (e) { say("No connection to the ensembles (" + (e.message || e) + ")."); }
  finally { $("showlist").disabled = false; }
}

// ---- the page ----------------------------------------------------------------------------------------------------
$("room").value = store.get("name") || store.get("room") || "LA Laptop Orchestra";
$("own").checked = store.get("own") === "1";
$("bar").value = store.get("bar") || "4/4";
$("go").onclick = start;
$("stop").onclick = stop;
$("showlist").onclick = showList;
$("room").onkeydown = (e) => { if (e.key === "Enter") start(); };
$("own").onchange = applyBeat;
$("bar").onchange = applyBeat;

if (!navigator.requestMIDIAccess) {
  alertMsg("This browser cannot reach a MIDI device. Open this page in Chrome or Edge on a computer, or use the command line below.");
  $("go").disabled = true;
} else if (store.get("on") === "1" && navigator.permissions) {
  // running when the page was last open, and MIDI already allowed: go on without a press
  navigator.permissions.query({ name: "midi" }).then((p) => { if (p.state === "granted") start(); }).catch(() => {});
}
