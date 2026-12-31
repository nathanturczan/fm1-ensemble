/* SPDX-License-Identifier: MPL-2.0
   The firmware's own step before an install (fm1-base's web/installer.html APP: before(midi, ui) runs once MIDI is
   allowed and before anything is sent that writes). It asks the FM-1 who it is, as base/tools/fm1_install.py prints
   "package:" and "device:" before its question, and asks once more with both named. Nothing is written here.
   An expression: make.py puts it where the page says APP. */
(() => {
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const app = {
    pkg: null,                                     /* {label, product} of a file from the computer; null: the page's own */
    before: async (midi, ui) => {
      const pkg = app.pkg || { label: `${NAME_OF_FIRMWARE} ${meta.version}`, product: meta.product };
      const up = updater(midi);
      let dev = null;
      try { dev = await up.findAny(() => true); } catch (_) { /* as not found */ }
      remember(up.answered);
      if (!dev) return {};                         /* the install itself says "not found" and lists the ports */
      dev.link.close();
      const [model] = pkg.product.split("_");
      const loader = IS_OTA(dev.id);
      if (!loader && dev.id.model !== model) return {};   /* the install itself refuses it: not an FM-1 */
      const now = loader ? "In update mode: an install was not finished. This one finishes it."
                         : "Running. It restarts into update mode, is written, and restarts again.";
      const body = `<dl class="facts">
        <dt>Package</dt><dd>${esc(pkg.label)} (${esc(pkg.product)})</dd>
        <dt>FM-1</dt><dd>${esc(dev.id.text)}, on the port ${esc(dev.name)}</dd>
        <dt>Now</dt><dd>${now}</dd></dl>
        <p>This replaces the firmware on that FM-1. Only the parts that differ are written when the FM-1's update
        loader can do so. Keep the cable in and the FM-1 on until the page says Done.</p>`;
      const go = await ui.ask("Install on this FM-1?", body, [["go", "Install"], ["cancel", "Cancel"]]);
      return go === "go" ? {} : false;
    },
    after: async () => {                           /* what comes next, said where the eye is */
      $("wifistatus").textContent = "Installed. Next, press Look for networks.";
      $("wifi").scrollIntoView({ block: "center" });
    },
  };
  return app;
})()
