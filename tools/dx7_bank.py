#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Send a DX7 SysEx file to FM-1s running the ensemble firmware.

  tools/dx7_bank.py BANK.syx            a bank of 32 voices: the FM-1's screen asks which of its four banks of
                                        places takes it (A 1-32, B 33-64, C 65-96, D 97-128); SEL there keeps it
  tools/dx7_bank.py BANK.syx --bank C   .. into that bank, unasked
  tools/dx7_bank.py VOICE.syx           one voice: loaded to play now; SAVE held on the FM-1 keeps it
  tools/dx7_bank.py --clear --bank C    empty that bank's 32 places (the first sixteen are the built-in voices again)
  tools/dx7_bank.py BANK.syx --port NAME

The file is yours to supply: any DX7 bank or voice dump (4104 or 163 bytes). A bank replaces what its 32 places
held. Over the USB cable, or to a Bluetooth MIDI port with --port. Needs mido with python-rtmidi.
"""
import argparse, pathlib, sys, time


def frames(data):
    """The DX7 frames in a file: (kind, bytes between F0 and F7), kind "bank" or "voice"."""
    out, i = [], 0
    while (i := data.find(b"\xf0", i)) >= 0:
        j = data.find(b"\xf7", i)
        if j < 0:
            break
        f = data[i + 1:j]
        ok = len(f) > 6 and f[0] == 0x43 and sum(f[5:]) & 0x7F == 0
        if ok and len(f) == 4102 and f[2:5] == b"\x09\x20\x00":
            out.append(("bank", f))
        elif ok and len(f) == 161 and f[2:5] == b"\x00\x01\x1b":
            out.append(("voice", f))
        i = j + 1
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file", type=pathlib.Path, nargs="?")
    ap.add_argument("--clear", action="store_true", help="empty a bank's 32 places (with --bank)")
    ap.add_argument("--bank", choices=list("ABCD"), type=str.upper, help="the bank of places it goes to, unasked")
    ap.add_argument("--port", default="FM-1")
    a = ap.parse_args()
    if not a.clear and not a.file:
        ap.error("a .syx file, or --clear")
    if a.clear and not a.bank:
        ap.error("--clear needs --bank A, B, C, or D")
    found = [("clear", bytes([0x43, 0, 9, 0x20, 0]) + bytes(4097))] if a.clear else frames(a.file.read_bytes())
    if not found:
        sys.exit("%s: no DX7 bank (4104 bytes) or voice (163 bytes) with a good checksum in it" % a.file)
    kind, f = found[0]
    import mido
    names = sorted({n for n in mido.get_output_names() if a.port.lower() in n.lower()})
    if not names:
        sys.exit("no MIDI output whose name contains %r" % a.port)
    for n in names:
        with mido.open_output(n) as out:
            if a.bank and kind != "voice":   # the place first: the bank that follows within ten seconds goes there
                out.send(mido.Message("sysex", data=[0x7D, 0x53, 0x4E, 0x42, "ABCD".index(a.bank)]))
                time.sleep(0.05)
            out.send(mido.Message("sysex", data=list(f)))
    if kind == "clear":
        print("asked %s to empty bank %s" % (", ".join(names), a.bank))
    elif kind == "bank":
        voices = [f[5 + 128 * k + 118:5 + 128 * k + 128].decode("ascii", "replace").strip() for k in range(32)]
        print("bank sent to %s%s: %s" % (", ".join(names), " for bank " + a.bank if a.bank else
                                         " (its screen asks which bank: SEL keeps)", ", ".join(voices)))
    else:
        print("voice %r sent to %s" % (f[150:160].decode("ascii", "replace").strip(), ", ".join(names)))


if __name__ == "__main__":
    main()
