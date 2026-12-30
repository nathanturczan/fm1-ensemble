#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Write docs/LICENCES.txt: the notices and the full licence texts that go with every copy of the firmware.

  tools/licences.py           write it
  tools/licences.py --check   exit 1 if it is not what this would write (test.sh)

The file is attached to every release beside ensemble.fwsc, and docs/install/make.py puts it beside the package there.
"""
import pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FM6 = ROOT / "app/third_party/saadet-fm6/LICENSES"
OUT = ROOT / "docs/LICENCES.txt"
RULE = "=" * 100

HEAD = """Scale Navigator Ensemble, firmware for the M-VAVE FM-1: notices and licences

The source code of the firmware: https://github.com/nathanturczan/fm1-ensemble
It is published under the Mozilla Public License 2.0 (1 below). Parts of it are other people's work, under the
licences named here. Not made or endorsed by M-VAVE.

The FM synth engine (FM6) and all sixteen built-in sounds
    Copyright (C) 2026 Kerem Kilic (Ellic Studio). Portions Copyright (C) 2026 Leo Kuroshita (@kurogedelic),
    Hügelton Instruments. MPL-2.0. From https://github.com/keremimo/saadet
The DX7 synthesis inside it (MSFA)
    Copyright 2012-2013 Google Inc. Copyright 2016-2025 Pascal Gauthier. Copyright 2019 Jean Pierre Cimalando
    (portamento). Apache-2.0 (2 below). Changed from the original: ported to C, and fitted to the FM-1's processor.
    From https://github.com/asb2m10/dexed (Source/msfa)
    What was changed: app/third_party/saadet-fm6/PROVENANCE.md in the source.
The instrument around the engine
    RemoteFM1, Quixotic7 and contributors, with changes. MPL-2.0. https://github.com/Quixotic7/RemoteFM1
The platform
    fm1-base, Copyright (C) 2026 Charles Vestal. MPL-2.0. https://github.com/charlesvestal/fm1-base
    felucca-bsp, Copyright (C) 2026 Leo Kuroshita, Hügelton Instruments. MPL-2.0.
    https://github.com/hugelton/felucca-bsp
    Both have parts by others: their notices are 3 and 4 below. Parts from JieLi's AC79 SDK are Apache-2.0 (2 below).
micro-ecc, in the Bluetooth part
    Copyright 2014 Kenneth MacKay. BSD-2-Clause (5 below). https://github.com/kmackay/micro-ecc
The letters on the screen
    Barlow, Copyright 2017 The Barlow Project Authors. SIL Open Font License 1.1 (6 below).
    Terminus, Copyright (C) 2020 Dimitar Toshkov Zhekov. SIL Open Font License 1.1 (7 below).
The drums of the 58 beats after RESULTANT, and 634 fills
    Adapted from the Groove MIDI Dataset, Google LLC, https://magenta.withgoogle.com/datasets/groove
    Licensed under Creative Commons Attribution 4.0: https://creativecommons.org/licenses/by/4.0/
    Changed: two bars taken from each beat, each fill whole, fewer drums; with QUANTIZE ON, on the grid at three loudness levels.
The transcriptions of the chants (releases after v0.6.0)
    GregoBase, https://gregobase.selapa.net, by way of GregoBaseCorpus by Bas Cornelissen. CC0-1.0.
The reverb's arrangement
    Freeverb, by Jezar at Dreampoint. Public domain.
"""


def apache():
    """MSFA's copy of the Apache licence, without the note saadet's file has above it (PROVENANCE.md says why)"""
    t = (FM6 / "Apache-2.0-msfa.txt").read_text(encoding="utf-8")
    return t[t.index("                                 Apache License"):]


def text():
    read = lambda p: (ROOT / p).read_text(encoding="utf-8")
    parts = [("Mozilla Public License 2.0", read("LICENSE")), ("Apache License 2.0", apache()),
             ("fm1-base: its notice", read("base/NOTICE")), ("felucca-bsp: its notice", read("base/bsp/NOTICE")),
             ("micro-ecc: BSD-2-Clause", read("base/LICENSES/BSD-2-Clause-micro-ecc.txt")),
             ("Barlow: SIL Open Font License 1.1", read("base/assets/fonts/Barlow-OFL.txt")),
             ("Terminus: SIL Open Font License 1.1", read("base/assets/fonts/Terminus-LICENSE.txt"))]
    return HEAD + "".join(f"\n{RULE}\n{i}. {name}\n{RULE}\n\n{t.strip(chr(10))}\n" for i, (name, t) in enumerate(parts, 1))


if __name__ == "__main__":
    if sys.argv[1:] == ["--check"]:
        if not OUT.exists() or OUT.read_text(encoding="utf-8") != text():
            sys.exit("docs/LICENCES.txt is out of date: python3 tools/licences.py")
        print("docs/LICENCES.txt: up to date")
    else:
        OUT.write_text(text(), encoding="utf-8")
        print(OUT, len(text().splitlines()), "lines")
