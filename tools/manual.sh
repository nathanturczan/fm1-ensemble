#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# The manual as a PDF: docs/manual/manual.html and manual.css through headless Chrome, into
# docs/Scale-Navigator-Ensemble-Manual.pdf. Two passes: the second writes each chapter's page into the contents.
#
#   tools/screens.py           the screens' pictures (after ./build.sh --host), when the firmware's pages change
#   python3 docs/manual/panel.py   the panel's diagram and the mark
#   tools/manual.sh            the PDF
#
# Needs Google Chrome (CHROME=path to another Chromium works) and pdftotext (poppler) for the contents' pages.
set -e
cd "$(dirname "$0")/.."
CHROME="${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}"
OUT=docs/Scale-Navigator-Ensemble-Manual.pdf
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
print() {
    "$CHROME" --headless --disable-gpu --no-pdf-header-footer --print-to-pdf="$2" "file://$PWD/$1" >/dev/null 2>&1
}
print docs/manual/manual.html "$TMP/pass1.pdf"
python3 - "$TMP/pass1.pdf" docs/manual/manual.html docs/manual/.paged.html <<'PY'
import re, subprocess, sys
pdf, src, dst = sys.argv[1:4]
html = open(src, encoding="utf-8").read()
pages = subprocess.run(["pdftotext", "-layout", pdf, "-"], capture_output=True, text=True, check=True).stdout.split("\f")
where = {}
for m in re.finditer(r'<h2><span class="n">(\d+)</span>([^<]+)</h2>', html):
    num, title = m.group(1), m.group(2).strip()
    sid = re.search(r'id="([^"]+)">\s*' + re.escape(m.group(0)), html).group(1)
    pat = re.compile(r"^\s*" + num + r"\s+" + re.escape(title.upper()) + r"\s*$", re.M)
    for i, text in enumerate(pages):
        if i >= 2 and pat.search(text):
            where[sid] = i + 1
            break
missing = [s for s in re.findall(r'data-for="([^"]+)"', html) if s not in where]
if missing:
    sys.exit("no page found for: " + ", ".join(missing))
html = re.sub(r'(<span class="pg" data-for="([^"]+)">)(</span>)', lambda m: m.group(1) + str(where[m.group(2)]) + m.group(3), html)
open(dst, "w", encoding="utf-8").write(html)
PY
print docs/manual/.paged.html "$OUT"
rm -f docs/manual/.paged.html
echo "$OUT: $(pdfinfo "$OUT" 2>/dev/null | awk '/^Pages/ {print $2}') pages"
