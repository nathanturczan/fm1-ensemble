#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""What FM-1 Helper's menu says, line by line from the bridge, and the harmony in words. python3 helper/test_helper.py"""
import pathlib, sys

sys.path[:0] = [str(pathlib.Path(__file__).resolve().parent), str(pathlib.Path(__file__).resolve().parents[1] / "tools")]
import fm1_helper, room_bridge

fails = 0


def check(got, want):
    global fails
    if got != want:
        fails += 1
        print("FAIL", repr(got), "is not", repr(want))


s = fm1_helper.State()
check(s.lines(), ("Connecting to the ensemble...", ""))
check(s.read("17:58:37 LA Laptop Orchestra | d_diatonic\n"), False)
s.read("REPORT\tonline\t0\n")
check(s.lines(), ("No internet connection", ""))
s.read("REPORT\tonline\t1\n")
s.read("REPORT\troom\tLA Laptop Orchestra\tD diatonic, G M7, 88 bpm\n")
check((s.room, s.lines()), ("LA Laptop Orchestra", ("No FM-1 found", "D diatonic, G M7, 88 bpm")))
check(s.read("REPORT\tthere\tcable\n"), True)
check(s.lines()[0], "FM-1 following by cable")
s.read("REPORT\tthere\tBluetooth\n")
check(s.lines()[0], "FM-1 following by Bluetooth")
s.read("REPORT\tthere\tWi-Fi\tWi-Fi\tcable\n")
check(s.lines()[0], "3 FM-1s following by cable, Wi-Fi")
s.read("REPORT\tonline\t0\n")
check(s.lines()[1], "No internet: holding D diatonic, G M7, 88 bpm")
s.read("REPORT\tthere\n")
check(s.lines()[0], "No FM-1 found")
st = lambda chord, name, words: (1, 0, 1, 0, 120, chord, None, name, words, None)
check(room_bridge.plainly(st("F M7", "", "f_diatonic | F M7 | 120 bpm")), "F diatonic, F M7, 120 bpm")
check(room_bridge.plainly(st("Bb7", "", "as_harmonic_minor | Bb7 | 120 bpm")), "B\u266d harmonic minor, B\u266d7, 120 bpm")
check(room_bridge.plainly(st("", "Marwa", "custom_1 | x | 120 bpm")), "Marwa, 120 bpm")
print("helper: what its menu says, %d failures" % fails)
sys.exit(fails != 0)
