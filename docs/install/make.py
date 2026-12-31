#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Make the browser installer: docs/install/index.html and the package it installs, docs/install/firmware/.

  python3 docs/install/make.py PACKAGE.fwsc VERSION        (run at each release, then commit docs/install)

The page is fm1-base's own installer (base/web/installer.html with fm1ports.js, fm1pkg.js, and fm1ota.js inlined, as
base/tools/make_site.py makes a firmware's install page), so the update protocol is fm1-base's code, unchanged: the
same one base/tools/fm1_install.py speaks, tested in fm1-base against the real update loader. What is this
project's own, each a file beside this one:

  install.css      the look, in place of the template's styles
  install_app.js   the template's "before" step: the FM-1 and the package named before anything is written
  local_file.js    a package chosen from the computer
  wifi.js          the FM-1 put on a Wi-Fi network, over the cable

and a few words of the page, changed below. Each change names the text it expects in the template and stops if it
is not there once, so a newer fm1-base that moved it is noticed here and not in a browser.

The package is copied beside the page because a page cannot fetch a GitHub release's file: the release's download
answers without the header that lets another site's page read it. m-bootloader is not offered from this page (it
rewrites the boot area, which base/tools/fm1_install.py never does)."""
import json
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BASE = ROOT / "base"
sys.path.insert(0, str(BASE / "tools"))
from build import read_conf  # noqa: E402
from make_site import product_of, strip_module  # noqa: E402

NAME = "Scale Navigator Ensemble"
LOADER_MARK = b"FELUCCA-LOADER-1"

WIFI = """  <h2 id="wifi">Put it on your Wi-Fi</h2>
  <p>On Wi-Fi the FM-1 follows the ensemble with no cable, as long as a computer on the same network runs the
    helper below. With the FM-1 plugged in:</p>
  <p><button type="button" id="wifilook">Look for networks</button></p>
  <form id="wifiform" hidden>
    <p><label for="wifinet">Network</label><select id="wifinet"></select></p>
    <p id="wifiname"><label for="wifitype">Its name</label><input type="text" id="wifitype" maxlength="32" autocomplete="off" autocapitalize="off" spellcheck="false"></p>
    <p><label for="wifipass">Password</label><input type="password" id="wifipass" maxlength="63" autocomplete="off"></p>
    <p class="opt"><input type="checkbox" id="wifishow"><label for="wifishow">Show the password</label></p>
    <p><button type="submit" id="wifijoin">Join</button></p>
  </form>
  <p id="wifistatus" role="status"></p>
  <p class="small">The password goes from this page to the FM-1 over the cable and nowhere else. The FM-1 keeps a key
    made from it. It joins 2.4 GHz networks with a WPA2 password, and cannot use one with a sign-in page.</p>
  <p><button type="button" class="plain" id="wififorget">Forget its networks</button></p>
  <h2 id="helper">Follow an ensemble</h2>
  <p>FM-1 Helper is a small Mac app that sits in the menu bar. It keeps every FM-1 following the ensemble you choose:
    by the cable, by Bluetooth when you unplug it, and by Wi-Fi. The Mac has to stay on.</p>
  <p><a href="{{REPO}}/releases/latest/download/FM-1-Helper.dmg">Download FM-1 Helper for Mac</a></p>
  <p class="small">On Windows, Linux, or a Chromebook, or to try it first, use the <a href="../bridge/">bridge page</a>
    in Chrome or Edge: it works by the cable, with nothing to install, while the page stays open.</p>
"""

LOCAL = """  <h2>A file from your computer</h2>
  <p class="small">To install another build of {{NAME}}, such as one downloaded from the project's releases, choose its
    <code>.fwsc</code> file. It is checked before the button comes on.</p>
  <p><label class="sr" for="localfile">A package of {{NAME}}</label><input type="file" id="localfile" accept=".fwsc"></p>
  <p><button type="button" id="localgo" disabled>Install this file</button></p>
  <p id="localstatus" class="small" role="status"></p>
"""

CLI = """  <h2>Without Chrome or Edge</h2>
  <p class="small">Safari, Firefox, and every browser on an iPhone or iPad cannot reach a MIDI device this way. The
    same install runs from a terminal, on a computer with Python 3 and git:</p>
  <pre class="cmd">git clone --recursive {{REPO}}
cd fm1-ensemble
python3 -m pip install -r requirements.txt
python3 base/tools/fm1_install.py ensemble.fwsc</pre>
  <p class="small"><code>ensemble.fwsc</code> is on the project's
    <a href="{{REPO}}/releases/latest" target="_blank" rel="noopener">releases page<span class="sr"> (opens in a new tab)</span></a>.
    The manual's chapter 3 has the steps.</p>
"""

RECOVER = """  <p class="small">An install that stops part way leaves the FM-1 in update mode: plug it in again and press Install,
    and the write is finished from where it stopped. The other ways back are in this project's
    <a href="{{REPO}}/blob/main/docs/RESEARCH.md" target="_blank" rel="noopener">docs/RESEARCH.md, under Recovery<span class="sr"> (opens in a new tab)</span></a>.</p>
"""


def once(html, old, new, what):
    """old, there exactly once, replaced by new"""
    if html.count(old) != 1:
        raise SystemExit(f"base/web/installer.html: expected once, found {html.count(old)} times: {what}")
    return html.replace(old, new)


def main(pkg, version):
    pkg = Path(pkg)
    conf = read_conf(ROOT / "app" / "fm1.toml")
    prefix, repo = conf["id_prefix"], conf["repo"]
    raw = pkg.read_bytes()
    product = product_of(raw)
    if not re.fullmatch(re.escape(prefix) + r"\d+", product):
        raise SystemExit(f"{pkg}: identity {product!r} is not this firmware's ({prefix} and digits)")
    if LOADER_MARK not in raw:
        raise SystemExit(f"{pkg}: no update loader in it")
    name = f"ensemble-{re.sub(r'[^A-Za-z0-9.-]', '-', version)}.fwsc"
    fw = HERE / "firmware"
    if fw.exists():
        shutil.rmtree(fw)
    fw.mkdir()
    shutil.copy(pkg, fw / name)
    for lic in sorted((BASE / "LICENSES").glob("*.txt")):   # the package's parts under other licences, beside it
        if lic.name != "GPL-3.0.txt":                        # (Link is not built into this firmware)
            shutil.copy(lic, fw / lic.name)

    shutil.copy(HERE.parent / "LICENCES.txt", fw / "LICENCES.txt")   # every notice and licence text (tools/licences.py)

    html = (BASE / "web" / "installer.html").read_text(encoding="utf-8")
    lib = "\n".join(strip_module((BASE / "web" / f).read_text(encoding="utf-8"))
                    for f in ("fm1ports.js", "fm1pkg.js", "fm1ota.js"))
    meta = json.dumps({"version": version, "product": product, "pkg": "firmware/" + name, "backup": False,
                       "res": None, "boot": None})
    # the look
    style = re.search(r"<style>.*?</style>", html, flags=re.S)
    if not style or len(re.findall(r"<style>", html)) != 1:
        raise SystemExit("base/web/installer.html: one <style> expected")
    css = (HERE / "install.css").read_text(encoding="utf-8")
    html = html.replace(style.group(0), "<style>\n" + css + "</style>")
    # what the page says and offers
    html = once(html, "     the firmware's name, source and credits ({{...}}) and inlines fm1pkg.js, fm1ota.js and the package's metadata. -->",
                "     the firmware's name, source and credits ({{...}}) and inlines fm1pkg.js, fm1ota.js and the package's metadata.\n"
                "     Changed for Scale Navigator Ensemble by docs/install/make.py (nathanturczan/fm1-ensemble): the styles\n"
                "     (install.css), the FM-1 and the package named before writing (install_app.js), a package from the\n"
                "     computer (local_file.js), its Wi-Fi network (wifi.js), the command-line way, English only, no m-bootloader. -->",
                "the header comment")
    html = once(html, '<button type="button" class="lang" id="lang" lang="ja">',
                '<button type="button" class="lang" id="lang" lang="ja" hidden>', "the language button")
    html = once(html, '  <h2 data-t="stockh">Back to the stock firmware</h2>',
                WIFI + LOCAL + '  <h2 data-t="stockh">Back to the stock firmware</h2>', "the stock firmware's heading")
    html = once(html, '  <p class="small" data-t="back"></p>', RECOVER + '  <p class="small" data-t="back"></p>',
                "the paragraph on going back")
    html = once(html, '  <p><a href="../" data-t="manual">Back to {{NAME}}</a></p>',
                CLI + '  <p><a href="{{REPO}}" data-t="manual">Back to {{NAME}}</a></p>', "the link back")
    html = once(html, 'nomidi: "This browser cannot do it. Open the page in Chrome or Edge."',
                'nomidi: "This browser cannot reach a MIDI device, so it cannot install. Open the page in Chrome or '
                'Edge on a computer, or use the command line, at the foot of this page."', "the words for no Web MIDI")
    html = once(html, "    Fonts: Barlow Semi Condensed (SIL OFL 1.1). M-VAVE and FM-1 are trademarks",
                "    M-VAVE and FM-1 are trademarks", "the footer's fonts")
    html = once(html, '  <p class="small">{{NAME}} is built on', '  <p class="small"><a href="firmware/LICENCES.txt">Notices '
                'and licences</a> of everything in the firmware. {{NAME}} is built on', "the footer's licences")
    html = once(html, "const APP = /*APP*/;",
                f"const NAME_OF_FIRMWARE = {json.dumps(NAME)}, ID_PREFIX = {json.dumps(prefix)};\nconst APP = /*APP*/;",
                "the app's steps")
    html = once(html, "</script>\n</body>", (HERE / "local_file.js").read_text(encoding="utf-8")
                + (HERE / "wifi.js").read_text(encoding="utf-8") + "</script>\n</body>",
                "the end of the script")
    credits = conf.get("credits", "")
    for key, val in (("RES", "its data"), ("RES_JA", "データ"), ("NAME", NAME), ("REPO", repo),
                     ("REPO_SHORT", re.sub(r"^https?://", "", repo)), ("LICENSE", conf.get("licence", "MPL-2.0")),
                     ("CREDITS", " " + credits if credits else "")):
        html = html.replace("{{" + key + "}}", val)
    for mark in ("/*LIB*/", "/*META*/", "/*APP*/"):
        if html.count(mark) != 1:
            raise SystemExit(f"base/web/installer.html must contain {mark} once")
    html = (html.replace("/*LIB*/", lib).replace("/*META*/", meta)
            .replace("/*APP*/", (HERE / "install_app.js").read_text(encoding="utf-8").strip()))
    left = sorted(set(re.findall(r"\{\{[A-Z_]+\}\}", html)))
    if left:
        raise SystemExit(f"not filled in: {' '.join(left)}")
    (HERE / "index.html").write_text(html, encoding="utf-8")
    print(f"docs/install/index.html: {NAME} {version} ({product}), firmware/{name} ({len(raw)} B)")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:3])
