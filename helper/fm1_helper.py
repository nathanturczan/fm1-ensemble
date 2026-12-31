#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""FM-1 Helper: the bridge (tools/room_bridge.py --auto --udp) as a Mac app in the menu bar.

The menu says whether an FM-1 is following, and by what; it chooses the ensemble and whether the app starts at login. The
bridge itself runs as this app's child, so that it can be stopped and started again, and is started again should it end.
helper/make.sh builds the app. The same program is both: with --bridge first, it is the bridge."""
import os, pathlib, signal, subprocess, sys, threading, time

HERE = pathlib.Path(getattr(sys, "_MEIPASS", pathlib.Path(__file__).resolve().parent))
if not hasattr(sys, "_MEIPASS"):
    sys.path.insert(0, str(HERE.parent / "tools"))
DATA = HERE / "data"
WIFI_PAGE = "https://www.nathanturczan.com/fm1-ensemble/install/#wifi"
if hasattr(sys, "_MEIPASS"):          # the certificates web addresses are checked with: the app's own (a Mac has none for Python)
    import certifi
    os.environ["SSL_CERT_FILE"] = certifi.where()
LOG = pathlib.Path.home() / "Library" / "Logs" / "FM-1 Helper.log"


def bridge(argv):
    import room_bridge
    sys.argv = ["room_bridge.py", *argv]
    room_bridge.main()


class State:
    """What the menu says, from the lines the bridge prints with --report (room_bridge.py report())"""

    def __init__(self):
        self.room = self.harmony = ""
        self.ways, self.up, self.said = [], True, False

    def read(self, line):
        """a line of the bridge's; -> whether it changed what is said"""
        if not line.startswith("REPORT\t"):
            return False
        kind, _, rest = line[7:].rstrip("\n").partition("\t")
        was = self.lines()
        if kind == "room":
            self.room, _, self.harmony = rest.partition("\t")
            self.said = True
        elif kind == "there":
            self.ways = [w for w in rest.split("\t") if w]
        elif kind == "online":
            self.up = rest == "1"
        return self.lines() != was

    def lines(self):
        """(the first line of the menu, the second)"""
        if not self.said:
            return ("Connecting to the ensemble...", "") if self.up else ("No internet connection", "")
        n = len(self.ways)
        if not n:
            first = "No FM-1 found"
        else:
            by = [w for w in ("cable", "Bluetooth", "Wi-Fi") if w in self.ways]
            first = ("FM-1 following by " if n == 1 else "%d FM-1s following by " % n) + ", ".join(by)
        return first, (self.harmony if self.up else "No internet: holding " + self.harmony)


class Bridge:
    """The child, kept running; heard(line) is called on a thread of its own"""

    def __init__(self, heard):
        self.heard, self.child, self.wanted = heard, None, True
        threading.Thread(target=self.run, daemon=True).start()

    def command(self):
        me = [sys.executable] if hasattr(sys, "_MEIPASS") else [sys.executable, str(pathlib.Path(__file__).resolve())]
        return me + ["--bridge", "--auto", "--udp", "--report", "--data", str(DATA)]

    def run(self):
        while self.wanted:
            began = time.time()
            try:
                with open(LOG, "w", encoding="utf-8") as log:
                    self.child = subprocess.Popen(self.command(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                                  encoding="utf-8", errors="replace", env={**os.environ, "PYTHONUNBUFFERED": "1",
                                                                                           "PYTHONUTF8": "1"})
                    for line in self.child.stdout:
                        if not line.startswith("REPORT\t"):
                            log.write(line)
                            log.flush()
                        self.heard(line)
                    self.child.wait()
            except OSError as e:
                print("the bridge did not start: %s" % e, file=sys.stderr, flush=True)
            if self.wanted and time.time() - began < 5:
                time.sleep(5)

    def again(self):
        if self.child and self.child.poll() is None:
            self.child.terminate()

    def stop(self):
        self.wanted = False
        self.again()


def app():
    import objc
    import AppKit
    from Foundation import NSBundle, NSObject, NSURL
    from PyObjCTools import AppHelper
    import room_bridge

    NSBundle.bundleWithPath_("/System/Library/Frameworks/ServiceManagement.framework").load()
    try:
        login = objc.lookUpClass("SMAppService").mainAppService()       # (macOS 13 and later)
    except objc.nosuchclass_error:
        login = None

    class Delegate(NSObject):
        def applicationDidFinishLaunching_(self, _):
            self.state, self.rooms = State(), []
            self.item = AppKit.NSStatusBar.systemStatusBar().statusItemWithLength_(AppKit.NSVariableStatusItemLength)
            self.item.button().setTitle_("FM-1")
            self.item.button().setAccessibilityLabel_("FM-1 Helper")
            menu = AppKit.NSMenu.alloc().init()
            menu.setAutoenablesItems_(False)
            menu.setDelegate_(self)
            self.first = self.add(menu, "", None)
            self.second = self.add(menu, "", None)
            menu.addItem_(AppKit.NSMenuItem.separatorItem())
            self.pick = self.add(menu, "Ensemble", None, True)
            self.sub = AppKit.NSMenu.alloc().init()
            self.sub.setAutoenablesItems_(False)
            self.pick.setSubmenu_(self.sub)
            self.add(menu, "Put an FM-1 on Wi-Fi...", "wifi:", True)
            menu.addItem_(AppKit.NSMenuItem.separatorItem())
            self.start = self.add(menu, "Start at Login", "login:", login is not None)
            self.add(menu, "Quit FM-1 Helper", "quit:", True)
            self.item.setMenu_(menu)
            self.bridge = Bridge(lambda line: AppHelper.callAfter(self.heard, line))
            self.show()
            self.ask()

        @objc.python_method
        def add(self, menu, title, action, on=False):
            it = menu.addItemWithTitle_action_keyEquivalent_(title, action, "")
            it.setTarget_(self)
            it.setEnabled_(on)
            return it

        @objc.python_method
        def heard(self, line):
            if self.state.read(line):
                self.show()

        @objc.python_method
        def show(self):
            first, second = self.state.lines()
            self.first.setTitle_(first)
            self.second.setTitle_(second)
            self.second.setHidden_(not second)
            self.pick.setTitle_("Ensemble: " + self.state.room if self.state.room else "Ensemble")
            self.item.button().setAppearsDisabled_(not self.state.ways)

        @objc.python_method
        def ask(self):                          # the ensembles there are, read off the main thread
            def go():
                try:
                    got = room_bridge.listed()
                except Exception:
                    return
                AppHelper.callAfter(self.listed, got)
            threading.Thread(target=go, daemon=True).start()

        @objc.python_method
        def listed(self, got):
            self.rooms = got
            self.sub.removeAllItems()
            now = room_bridge.CHOICE.read_text().strip() if room_bridge.CHOICE.exists() else room_bridge.FEATURED
            for i, (rid, name) in enumerate(got):
                it = self.add(self.sub, name, "choose:", True)
                it.setTag_(i)
                it.setState_(rid == now)

        def menuWillOpen_(self, menu):
            self.start.setState_(login is not None and login.status() == 1)
            self.ask()

        def choose_(self, sender):
            rid, name = self.rooms[sender.tag()]
            room_bridge.CHOICE.parent.mkdir(parents=True, exist_ok=True)
            room_bridge.CHOICE.write_text(rid + "\n")
            self.state = State()
            self.state.room = name
            self.show()
            self.bridge.again()

        def wifi_(self, _):
            AppKit.NSWorkspace.sharedWorkspace().openURL_(NSURL.URLWithString_(WIFI_PAGE))

        def login_(self, _):
            if login.status() == 1:
                login.unregisterAndReturnError_(None)
            else:
                login.registerAndReturnError_(None)
                if login.status() == 2:         # (macOS wants it allowed by hand)
                    objc.lookUpClass("SMAppService").openSystemSettingsLoginItems()

        def quit_(self, _):
            AppKit.NSApp.terminate_(None)

        def applicationWillTerminate_(self, _):
            self.bridge.stop()

    a = AppKit.NSApplication.sharedApplication()
    a.setActivationPolicy_(AppKit.NSApplicationActivationPolicyAccessory)
    d = Delegate.alloc().init()
    a.setDelegate_(d)
    signal.signal(signal.SIGTERM, lambda *_: AppHelper.callAfter(a.terminate_, None))
    AppHelper.runEventLoop(installInterrupt=False)


if __name__ == "__main__":
    import multiprocessing
    multiprocessing.freeze_support()         # (Python's own helper processes are this program too, in the app: without
                                             # this each would open the app again, without end)
    if sys.argv[1:2] == ["--bridge"]:
        bridge(sys.argv[2:])
    elif not hasattr(sys, "_MEIPASS") or len(sys.argv) == 1:
        app()
    else:                                    # (nothing else opens the app)
        sys.exit("FM-1 Helper: not a way to start it: %r" % sys.argv[1:])
