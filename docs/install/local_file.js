/* SPDX-License-Identifier: MPL-2.0
   A package from the computer in place of the page's own: checked as base/tools/fm1_install.py load_package checks
   one (an FM-1 package's identity, the update loader's marker) and as the page checks its own (checkUfw: the header,
   the list of parts, each part's checksum), and only this firmware's identity. make.py appends this to the page's
   module, after fm1-base's script: it uses that script's names (productOf, logicalImage, checkUfw, hasLoader,
   IS_STOCK, run, writing, APP, $). */
const LOCAL_TEXT = {
  notpkg: "That is not an FM-1 package.",
  stock: "That is M-VAVE's own firmware. Use \"Back to the stock firmware\" below for it.",
  other: "That package is another firmware's (it names itself {id}). This page installs only {name}; the command line installs any package.",
  damaged: "That file is damaged: {why}. Download it again.",
  noloader: "That package brings no update loader, so it is not installed from this page.",
  ok: "{file}: {name}, {id}. Press the button to install it.",
};
let local = null;
const localSay = (k, v = {}) => {
  $("localstatus").textContent = LOCAL_TEXT[k].replace(/\{(\w+)\}/g, (_, n) => v[n] ?? "");
};
$("localfile").addEventListener("change", async (e) => {
  local = null;
  $("localgo").disabled = true;
  const f = e.target.files && e.target.files[0];
  if (!f) { $("localstatus").textContent = ""; return; }
  let raw, product;
  try { raw = new Uint8Array(await f.arrayBuffer()); product = productOf(raw); } catch (_) { localSay("notpkg"); return; }
  if (!/^[^_]+_\d+$/.test(product)) { localSay("notpkg"); return; }
  if (IS_STOCK(product)) { localSay("stock"); return; }
  if (!product.startsWith(ID_PREFIX)) { localSay("other", { id: product, name: NAME_OF_FIRMWARE }); return; }
  const img = logicalImage(raw);
  try { checkUfw(img); } catch (err) { localSay("damaged", { why: err.message }); return; }
  if (!hasLoader(img)) { localSay("noloader"); return; }
  local = { image: img, product, label: `${NAME_OF_FIRMWARE}, ${f.name}` };
  $("localgo").disabled = writing;
  localSay("ok", { file: f.name, name: NAME_OF_FIRMWARE, id: product });
});
$("localgo").addEventListener("click", async () => {
  if (!local || writing) return;
  $("localgo").disabled = true;
  APP.pkg = { label: local.label, product: local.product };
  try { await run(local.image, local.product, false); } finally { APP.pkg = null; $("localgo").disabled = !local; }
});
