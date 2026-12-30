#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Following over Wi-Fi (issue #53): the bridge's own datagrams, read by the firmware in the Wi-Fi build's simulator.

  tools/test_wifi.py HOST DIR      HOST: the simulator (./build.sh --wifi --host); DIR: an empty directory for it
"""
import pathlib, socket, subprocess, sys, time

import room_bridge
import snstate

U = room_bridge.Udp
F_DIATONIC, G_MAJOR = snstate.mask_of([5, 7, 9, 10, 0, 2, 4]), snstate.mask_of([7, 11, 2])


def state(mask, root, name="", bpm=120):
    return [(c, v) for _, c, v in snstate.encode(mask, root, bpm=bpm, name=name, room="Test", tuning=None)]


def beat(b, play=snstate.PLAY_PLAYING):
    return [(c, v) for _, c, v in snstate.encode_beat(4, 4, play, b)]


class Script:
    def __init__(self, d):
        self.d, self.n, self.lines = d, 0, ["wait 700"]

    def feed(self, want, *packets):
        """packets: (arrival ms, (sender, number, the sender's clock in units of 1024 us, pairs))"""
        self.n += 1
        f = self.d / ("p%d.txt" % self.n)
        f.write_text("".join("%d %s\n" % (at, (p if isinstance(p, bytes) else U.packet(*p)).hex()) for at, p in packets))
        self.lines += ["expect wufile:%s %d" % (f, want), "wait 60"]

    def add(self, *lines):
        self.lines += lines


def main():
    host, d = sys.argv[1], pathlib.Path(sys.argv[2])
    k = lambda ms: int(ms * 1000) >> 10
    s = Script(d)
    st = state(F_DIATONIC, 5)
    s.feed(1, (1000, (7, 100, k(1000), st)), (1020, (7, 100, k(1000), st)), (1060, (7, 100, k(1000), st)))
    s.add("expect scale %d" % F_DIATONIC, "expect from 64", "expect wuagain 2", "expect lost 0")
    # the first of the next state lost, its repeat comes after a beat that was sent later: both are taken
    s.feed(2, (2010, (7, 102, k(2010), beat(0))), (2020, (7, 101, k(2000), state(0xAB5, 0))))
    s.add("expect scale %d" % 0xAB5)
    # not ours, cut short, a data byte over 127, and another host while this one is there: none is taken
    good = U.packet(7, 103, k(3000), st)
    s.feed(0, (3000, b"hello"), (3000, good[:-1]), (3000, good[:-1] + b"\xff"), (3000, (8, 1, k(3000), st)))
    s.add("expect wubad 4", "expect scale %d" % 0xAB5)
    # held back 200 ms by the access point: known by the sender's clock
    s.feed(1, (4200, (7, 104, k(4000), st)))
    s.add("expect scale %d" % F_DIATONIC, "expect wulate %d" % (k(4200) - k(4000)))
    # a beat held back 250 ms at 120 a minute is half a beat further on: the host's place is where a prompt one puts it
    s.feed(1, (4500, (7, 105, k(4500), beat(0, snstate.PLAY_STOPPED))))
    s.feed(1, (4750, (7, 106, k(4500), beat(1))))
    s.add("expect hbsaid 1499")
    # numbers past 65535, and a host that starts again
    s.feed(3, (5000, (7, 40000, k(5000), st)), (5001, (7, 65535, k(5001), st)), (5002, (7, 0, k(5002), st)))
    s.feed(1, (6000, (7, 30000, k(6000), state(0xAB5, 0))))
    # a list of ensembles, the longest there is
    s.feed(1, (6100, (7, 30001, k(6100), [(c, v) for _, c, v in snstate.encode_list(["ABCDEFGHIJKLMNOPQRST"] * 12, 0)])))
    s.add("expect ensembles 12")
    # LISTEN TO: USB alone leaves it out, WI-FI takes it (and not USB's)
    s.add("expect wulisten1 1")
    s.feed(1, (6200, (7, 30002, k(6200), st)))
    s.add("expect scale %d" % 0xAB5, "expect wulisten5 5")
    s.feed(1, (6300, (7, 30003, k(6300), st)))
    s.add("expect scale %d" % F_DIATONIC, *["midi BF %02X %02X" % (c, v) for c, v in state(0xAB5, 0)], "wait 60",
          "expect scale %d" % F_DIATONIC, "expect wulisten0 0")
    # the host quiet for fifteen seconds: LOST, and another one is then followed
    s.add("wait 15200", "expect lost 1")
    s.feed(1, (30000, (8, 1, k(90), st)))
    s.add("wait 60", "expect lost 0")
    (d / "wifi.txt").write_text("\n".join(s.lines) + "\n")
    r = subprocess.run([host, str(d / "wifi.txt"), str(d)], capture_output=True, text=True)
    print("\n".join((r.stdout + r.stderr).splitlines()[-25:]) if r.returncode else "Wi-Fi in the simulator: ok")
    bad = r.returncode

    # the bridge's sender, to this computer itself: three of each, one number each, and an FM-1's answer read
    def check(ok, what):
        nonlocal bad
        if not ok:
            bad = 1
            print("FAIL", what)
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.bind(("127.0.0.1", 0))
    rx.settimeout(1)
    U.PORT, U.SENDER = rx.getsockname()[1], d / "sender.txt"
    u = U("127.0.0.1")
    u.send(snstate.encode(0xAB5, 0, name="C") + snstate.encode_next() + snstate.encode_list(["A"], 0))
    got = []
    for _ in range(6):
        p, back = rx.recvfrom(600)
        got.append(p)
    check(len(set(got)) == 2 and all(got.count(p) == 3 for p in got), "a state and what comes next, three times each")
    check(not any(c >= snstate.CC_PICK for p in got for c, _ in U.read(p)), "no list of ensembles to everyone")
    rx.sendto(U.packet(0xA42D, 0, 0, [(snstate.CC_PICK, 0)]), back)
    time.sleep(0.1)
    check(u.pending() == [("Wi-Fi", snstate.CC_PICK, 0)], "an FM-1 asks for the list")
    u.answer(snstate.encode_list(["A"], 0))
    got = [rx.recvfrom(600)[0] for _ in range(3)]
    check(len(set(got)) == 1 and U.read(got[0]) == [(c, v) for _, c, v in snstate.encode_list(["A"], 0)], "it is answered")
    u.send(snstate.encode(0xAB5, 0, name="OLD"))
    u.send(snstate.encode(0xAB5, 0, name="NEW"))
    got = [rx.recvfrom(600)[0] for _ in range(3)]
    old = [p for p in got if (snstate.CC_NAME, ord("O")) in U.read(p)]
    check(len(old) <= 1 and (snstate.CC_NAME, ord("N")) in U.read(got[-1]), "a newer state ends the older one's repeats")
    rx.sendto(U.packet(0xA42D, 0, 0, [(c, v) for _, c, v in snstate.encode_here(0xA42D, 1)]), back)
    time.sleep(0.1)
    here, lines = snstate.Here(), []
    for src, c, v in u.pending():
        lines += here.feed(src, c, v, 0.0)
    check(lines and lines[0].startswith("FM1-A42D is there (Wi-Fi)"), "an FM-1's answer: %s" % lines)
    time.sleep(0.1)
    rx.setblocking(False)
    try:                                     # (what is left of the messages before)
        while True:
            rx.recvfrom(600)
    except OSError:
        rx.settimeout(1)
    u.there = {("127.0.0.1", 1): time.monotonic(), ("127.0.0.2", 1): time.monotonic() - 60}
    u.send(snstate.encode_beat(4, 4, 1, 0))
    got = [rx.recvfrom(600)[0] for _ in range(6)]
    check(len(set(got)) == 1 and len(u.there) == 1, "to an FM-1's own address and to everyone, one number")
    check(U("127.0.0.1").sender == u.sender, "the same sender from run to run")
    print("the bridge's Wi-Fi side:", "ok" if not bad else "FAILED")
    sys.exit(1 if bad else 0)


main()
