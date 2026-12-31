/* SPDX-License-Identifier: MPL-2.0
   The FM-1 put on a Wi-Fi network over the cable: the commands of base/tools/fm1_remote.py "wifi" (SysEx F0 7D 4C 57 op,
   answered by lines F0 7D 4C 57 10 text F7 and an end, 11), from the page. The password goes to the FM-1 and is kept
   nowhere else: not by this page, not by the browser, and the FM-1 keeps a key made from it. make.py appends this to the
   page's module: it uses that script's names (pairs, writing, $). */
const WIFI = { on: 1, scan: 3, status: 4, saved: 5, forget: 6, join: 7, found: 8 };
const WIFI_TEXT = {
  looking: "Looking for the FM-1...",
  none: "No FM-1 with Wi-Fi answered. Plug it in and switch it on; if it is there already, install this firmware on it first.",
  scanning: "The FM-1 is looking for networks...",
  nonets: "The FM-1 hears no network it can join. It joins 2.4 GHz networks with a WPA2 password.",
  choose: "Choose your network, type its password, and press Join.",
  short: "A Wi-Fi password has 8 to 63 characters.",
  noname: "Type the network's name.",
  joining: "Joining {net}...",
  done: "The FM-1 is on {net}. It joins it again by itself whenever it is switched on nearby.",
  wrong: "The FM-1 could not join {net}: the password may be wrong. Type it again.",
  notfound: "The FM-1 cannot find {net}. It joins 2.4 GHz networks only, and the name must match exactly, capitals too.",
  noaddr: "The FM-1 reached {net}, which gave it no address. A network with a sign-in page will not work.",
  failed: "The FM-1 could not join {net}{why}. Try again nearer the router.",
  lost: "The FM-1 stopped answering. Check the cable and try again.",
  forgot: "The FM-1 has forgotten its networks.",
  denied: "MIDI was not allowed. Allow it in the site settings (address bar) and try again.",
  nomidi: "This browser cannot reach the FM-1. Open the page in Chrome or Edge on a computer.",
};
const wifiSay = (k, v = {}) => { $("wifistatus").textContent = WIFI_TEXT[k].replace(/\{(\w+)\}/g, (_, n) => v[n] ?? ""); };
const wifiWait = (ms) => new Promise((r) => setTimeout(r, ms));
let wifiPort = null, wifiBusy = false;

/* one command -> its lines, or null when nothing answered */
function wifiAsk(p, op, data = [], ms = 1500) {
  return new Promise((resolve) => {
    const lines = [];
    const done = (v) => { clearTimeout(timer); p.input.removeEventListener("midimessage", hear); resolve(v); };
    const hear = (e) => {
      const d = e.data;
      if (!d || d[0] !== 0xF0 || d[1] !== 0x7D || d[2] !== 0x4C || d[3] !== 0x57) return;
      if (d[4] === 0x10) lines.push(String.fromCharCode(...d.slice(5, d.length - 1)));
      if (d[4] === 0x11) done(lines);
    };
    const timer = setTimeout(() => done(null), ms);
    p.input.addEventListener("midimessage", hear);
    try { p.output.send([0xF0, 0x7D, 0x4C, 0x57, op, ...data, 0xF7]); } catch (_) { done(null); }
  });
}
const wifiNibbles = (s) => [...new TextEncoder().encode(s)].flatMap((b) => [b >> 4, b & 15]);
/* "connected NAME 192.168.1.20 -47 rx 55/s 0 why" */
function wifiState(lines) {
  const m = /^(\w+) (.*) \d+\.\d+\.\d+\.\d+ -?\d+ rx \d+\/s -?\d+ ?(.*)$/.exec((lines && lines[0]) || "");
  return m && { state: m[1], net: m[2], why: m[3] };
}
/* "-47 1 ch6 NAME", the strongest first, each name once; open networks and names the cable garbles are left out */
function wifiNets(lines) {
  const by = new Map();
  for (const l of lines || []) {
    const m = /^(-?\d+) ([01]) ch(\d+) ([\s\S]+)$/.exec(l);
    if (m && m[2] === "1" && !/[\x00-\x1f\x7f]/.test(m[4]) && !(by.get(m[4]) >= +m[1])) by.set(m[4], +m[1]);
  }
  return [...by].sort((a, b) => b[1] - a[1]).map(([n]) => n);
}
async function wifiFind() {
  if (!navigator.requestMIDIAccess) { wifiSay("nomidi"); return null; }
  let midi;
  try { midi = await navigator.requestMIDIAccess({ sysex: true }); } catch (_) { wifiSay("denied"); return null; }
  const all = pairs(midi);
  for (const p of [...all.filter((x) => usualName(x.name)), ...all.filter((x) => !usualName(x.name))]) {
    try { await p.input.open(); await p.output.open(); } catch (_) { continue; }
    if (wifiState(await wifiAsk(p, WIFI.status, [], 700))) return p;
  }
  wifiSay("none");
  return null;
}
/* one thing at a time, and never while the firmware is written */
async function wifiDo(f) {
  if (wifiBusy || writing) return;
  wifiBusy = true;
  const buttons = ["wifilook", "wifijoin", "wififorget"].map($);
  buttons.forEach((b) => { b.disabled = true; });
  try { await f(); } finally { wifiBusy = false; buttons.forEach((b) => { b.disabled = false; }); }
}
/* the radio on, and past its start */
async function wifiUp(p) {
  await wifiAsk(p, WIFI.on);
  for (let i = 0; i < 20; i++) {
    const s = wifiState(await wifiAsk(p, WIFI.status));
    if (s && s.state !== "off" && s.state !== "starting") return true;
    await wifiWait(500);
  }
  return false;
}
const wifiLook = () => wifiDo(async () => {
  wifiSay("looking");
  wifiPort = await wifiFind();
  if (!wifiPort) return;
  wifiSay("scanning");
  if (!(await wifiUp(wifiPort))) { wifiSay("lost"); return; }
  await wifiAsk(wifiPort, WIFI.scan);
  let nets = [], same = 0;
  for (let i = 0; i < 16 && same < 5; i++) {        /* a scan takes some seconds, a channel at a time */
    await wifiWait(600);
    const now = wifiNets(await wifiAsk(wifiPort, WIFI.found));
    same = now.length && now.length === nets.length ? same + 1 : 0;
    if (now.length) nets = now;
  }
  const opt = (value, text) => { const o = document.createElement("option"); o.value = value; o.textContent = text; return o; };
  $("wifinet").replaceChildren(...nets.map((n) => opt("n" + n, n)), opt("", "Another network: type its name"));
  $("wifiname").hidden = nets.length > 0;
  $("wifiform").hidden = false;
  wifiSay(nets.length ? "choose" : "nonets");
});
const wifiJoin = () => wifiDo(async () => {
  const net = $("wifinet").value ? $("wifinet").value.slice(1) : $("wifitype").value, pass = $("wifipass").value;
  if (!net) { wifiSay("noname"); return; }
  if (pass.length < 8 || pass.length > 63) { wifiSay("short"); return; }
  const p = wifiPort || await wifiFind();
  if (!p) return;
  wifiSay("joining", { net });
  if (!(await wifiUp(p))) { wifiSay("lost"); return; }
  await wifiAsk(p, WIFI.join, [...wifiNibbles(net), 0, 0, ...wifiNibbles(pass)]);
  $("wifipass").value = "";
  let quiet = 0;
  for (let i = 0; i < 45; i++) {
    await wifiWait(1000);
    const s = wifiState(await wifiAsk(p, WIFI.status));
    if (!s) { if (++quiet > 3) { wifiSay("lost"); return; } continue; }
    quiet = 0;
    if (s.state === "connected") { wifiSay("done", { net }); return; }
    if (s.state === "failed" || /no address/.test(s.why)) {
      wifiSay(/password|handshake/.test(s.why) ? "wrong" : /not found/.test(s.why) ? "notfound" : /no address/.test(s.why) ? "noaddr" : "failed",
        { net, why: s.why ? ` (${s.why})` : "" });
      return;
    }
  }
  wifiSay("failed", { net });
});
const wifiForget = () => wifiDo(async () => {
  wifiSay("looking");
  const p = await wifiFind();
  if (!p) return;
  for (let i = 0; i < 16 && ((await wifiAsk(p, WIFI.saved)) || []).length; i++) await wifiAsk(p, WIFI.forget, [0]);
  wifiSay("forgot");
});
$("wifilook").addEventListener("click", wifiLook);
$("wififorget").addEventListener("click", wifiForget);
$("wifiform").addEventListener("submit", (e) => { e.preventDefault(); wifiJoin(); });
$("wifinet").addEventListener("change", () => { $("wifiname").hidden = $("wifinet").value !== ""; });
$("wifishow").addEventListener("change", () => { $("wifipass").type = $("wifishow").checked ? "text" : "password"; });
if (!navigator.requestMIDIAccess) $("wifilook").disabled = $("wififorget").disabled = true;
