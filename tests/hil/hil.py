#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""PocketFox hardware-in-the-loop runner (radio on the CH340 console + HackRF through the attenuators).

    tests/hil/tools.sh                                   # once: the signal generators' helpers
    python3 tests/hil/hil.py --dry --hackrf --tx --atten-db 60 --suite quick   # the runner against a fake radio
    python3 tests/hil/hil.py --port /dev/ttyUSB0                  # the tests that need only the radio
    python3 tests/hil/hil.py --port /dev/ttyUSB0 --hackrf         # + receive tests (the HackRF transmits)
    python3 tests/hil/hil.py ... --tx --atten-db 60               # + tests where the radio transmits INTO the HackRF
    python3 tests/hil/hil.py ... --only home_nav,region           # some tests
    python3 tests/hil/hil.py --port /dev/ttyUSB0 --hackrf --tx --atten-db 60 --suite quick   # after every change
    python3 tests/hil/hil.py ... --suite full                     # every cell of MATRIX.md (before a merge to dev)
    python3 tests/hil/hil.py ... --update-baseline                # store this run's numbers in baseline.json
    python3 tests/hil/hil.py ... --research                       # also the Si4732 measurements (si_smooth, si_grid)

Work files (--work or $HIL_WORK, default build-hil/): .cache (generated slots, up to 1 GB), results/<date>/<time>/
console.log, report.md, results.json; tools/ from tools.sh. baseline.json stays here, in git.

Every test starts from the same state (TX off, FT8 running, Home) and every setting it changes is set back: the
runner compares `get` before and after each test and fails the test if anything is left changed (and sets it back).
MCU temperature is logged before and after every test (console `temp`). `halt` after every test and at the end, also
on errors and Ctrl-C.

Safety: radio TX only with --tx and --atten-db >= 60 (30 dB rated 10 W first); VHF/UHF High keys short; no
experimental hardware command outside --research; timeouts on everything.
"""
import argparse
import contextlib
import datetime
import json
import os
import pathlib
import re
import subprocess
import sys
import time
import traceback

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parent.parent
FW = REPO / "build" / "pocketfox-rt950pro.btf"
MEMTOOL = REPO / "build" / "pocketfox-memtool.bin"
FLASH = REPO / "tools" / "flash.py"
BASELINE = HERE / "baseline.json"
WORK = CACHE = None  # set by main(): --work
DIAL = 28_074_000
RF = None  # hackrf.py, or FakeRF with --dry
UPDATE_BASELINE = False
SUITE = "full"  # --suite: quick runs fewer FT8 / FT4 slots
TEST_CALL = ("SP9ABC", "JO90")  # set for the run when the radio has no callsign (into the attenuators only)


class ConsoleError(Exception):
    pass


class Console:
    """The radio's console: one command, the lines up to OK / ERR."""

    def __init__(self, port, log):
        import serial  # only with hardware

        self.p = serial.Serial(port, 115200, timeout=0.1)
        self.port = port
        self.log = log

    def _lines(self, seconds):
        buf, end = b"", time.time() + seconds
        while time.time() < end:
            buf += self.p.read(4096)
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                s = line.decode(errors="replace").rstrip("\r")
                self.log.write(f"< {s}\n")
                yield s

    def cmd(self, line, timeout=3.0, raw=False):
        """The command's lines. raw: keep every line (the log's "Q" lines look like events otherwise); without it
        the decodes and events that interleave (D, K, Q, T, W lines) are left out. A command that only sets or
        reads (set, get, info, temp) is sent once more when its "OK" got lost: the USB serial adapter drops bytes
        now and then while the HackRF streams."""
        try:
            return self._cmd(line, timeout, raw)
        except ConsoleError as e:
            if not str(e).endswith(": timeout") or line.split()[0] not in ("set", "get", "info", "temp"):
                raise
            self.log.write("# lost reply: once more\n")
            return self._cmd(line, timeout, raw)

    def _cmd(self, line, timeout, raw):
        self.p.reset_input_buffer()
        self.log.write(f"> {line}\n")
        self.p.write((line + "\r\n").encode())
        out = []
        for s in self._lines(timeout):
            if s == "OK":
                return out
            if s.startswith("ERR"):
                raise ConsoleError(f"{line}: {s}")
            if s and (raw or not re.match(r"[DKQTWC] ", s)):
                out.append(s)
        raise ConsoleError(f"{line}: timeout")

    def listen(self, seconds, stop=None):
        """Every line for `seconds` (decodes and slot lines included), or until a line starts with `stop`."""
        out = []
        for s in self._lines(seconds):
            out.append(s)
            if stop and s.startswith(stop):
                break
        return out

    def reopen(self):
        """after a restart or a flash (the CH340 stays, the radio's console comes back)"""
        import serial
        self.p.close()
        self.p = serial.Serial(self.port, 115200, timeout=0.1)

    def close(self):
        self.p.close()


# ---- helpers ----

def field(lines, key):
    """The word after `key` in the first line that has it."""
    for s in lines:
        m = re.search(rf"\b{re.escape(key)} (\S+)", s)
        if m:
            return m.group(1)
    return None


def info(c, key):
    return field(c.cmd("info"), key)


def fw_of(c):
    return next((s for s in c.cmd("info") if s.startswith("fw ")), "")[3:]


def settings(c):
    return dict(x.split("=", 1) for x in c.cmd("get") if "=" in x)


def set_value(c, k, v):
    # a band waits for the radio to be free (a calibration after an app start: up to ~15 s)
    c.cmd(f"band {v}" if k == "band" else f"set {k} {v}", timeout=35 if k == "band" else 3.0)
    if k == "band":
        time.sleep(1.0)


@contextlib.contextmanager
def changed(c, **kv):
    """Settings for the test's time (set k v), the old values set back afterwards; yields the old settings."""
    old = settings(c)
    try:
        for k, v in kv.items():
            c.cmd(f"set {k} {v}")
        yield old
    finally:
        for k in kv:
            if k in old:
                c.cmd(f"set {k} {old[k]}")


@contextlib.contextmanager
def kept(c):
    """the band and Custom 1 (freq) set back after a test that moves them (`band custom <kHz>` sets Custom 1)"""
    old = settings(c)
    try:
        yield old
    finally:
        c.cmd("halt")
        c.cmd("band 10m")  # off Custom 1, so it can be set
        time.sleep(1.0)
        c.cmd(f"set freq {old['freq']}")
        if old["band"] != "3":
            set_value(c, "band", old["band"])


def band_wait(c, band, secs=20):
    """the settings once `band` is in use (taken when the radio is free), or as they are after secs"""
    t_end = time.time() + secs
    while True:
        g = settings(c)
        if g.get("band") == band or time.time() > t_end:
            return g
        time.sleep(0.5)


def wait_rx(c, secs=30):
    """not during the calibration after a start"""
    t_end = time.time() + secs
    while not any(x.startswith("radio rx") for x in c.cmd("info")):
        assert time.time() < t_end, "the radio did not settle to receive"
        time.sleep(1)


def next_slot(period, lead):
    """the start (unix s) of the next slot of `period` s at least `lead` s away"""
    now = time.time()
    e0 = (int(now / period) + 1) * period
    return e0 + period if e0 - now < lead else e0


def sync_clock(c):
    c.cmd(f"time {int(time.time() * 1000)}")


def rx_last_slot(c):
    """the last slot FT8 decoded (`stat`: rx slots N last S ...)"""
    m = re.search(r"rx slots \d+ last (-?\d+)", " ".join(c.cmd("stat")))
    return int(m.group(1)) if m else None


def ft8_decodes_again(c, last, secs=40):
    """seconds until FT8 decodes a slot after `last`, or None"""
    t0 = time.time()
    while time.time() - t0 < secs:
        if rx_last_slot(c) != last:
            return round(time.time() - t0, 1)
        time.sleep(1)
    return None


def tone_hz(c, rows=12, lo=200, hi=3000):
    """the strongest audio tone (`tone`): (Hz, row spread Hz, peak dB over the median)"""
    m = re.search(r"tone (\d+) mHz std ([\d.]+) Hz pk ([\d.-]+)", " ".join(c.cmd(f"tone {lo} {hi} {rows}", timeout=5)))
    return int(m.group(1)) / 1000, float(m.group(2)), float(m.group(3))


def rf_above_floor(f_hz):
    """the HackRF's strongest line within 3 kHz of f_hz, dB over its floor"""
    pk, fl, _, _ = RF.tone(f_hz, lna=8, vga=8)
    return round(pk - fl, 1)


def baseline_check(r, name, key, value, worse_by):
    """Compares value with the stored one (lower is worse); --update-baseline stores it. No stored value: noted."""
    b = json.loads(BASELINE.read_text()) if BASELINE.exists() else {}
    if UPDATE_BASELINE:
        b.setdefault(name, {})[key] = value
        b[name]["fw"] = r.get("fw", "")
        b[name]["date"] = datetime.date.today().isoformat()
        BASELINE.write_text(json.dumps(b, indent=1) + "\n")
        return
    ref = b.get(name, {}).get(key)
    r[f"baseline_{key}"] = ref if ref is not None else "none stored (--update-baseline)"
    assert ref is None or value >= ref - worse_by, f"{key} {value}, baseline {ref} (allowed {worse_by} less)"


def cached(name, make):
    """a generated file in .cache with its messages (.json), made once"""
    CACHE.mkdir(parents=True, exist_ok=True)
    p = CACHE / name
    j = pathlib.Path(str(p) + ".json")
    if not (p.exists() and j.exists()):
        j.write_text(json.dumps(make(str(p))))
    return p, json.loads(j.read_text())


def slot_file(seed, ft4=False):
    """ft8gen slot `seed` (about 5 s to make)"""
    import ft8gen
    return cached(f"{'ft4' if ft4 else 'ft8'}slot_{seed}.cs8", lambda p: ft8gen.slot(seed, p, ft4=ft4))


def reply_file(name, msg, hz=1200, db=0):
    """one station (msg at hz, db over the noise) as a slot for the HackRF"""
    import ft8gen
    p, sigs = cached(f"{name}.cs8", lambda p: ft8gen.slot(1000, p, given=[(msg, hz, db)]))
    if sigs[0]["msg"] != msg:  # the call changed
        pathlib.Path(str(p) + ".json").unlink()
        p, sigs = cached(f"{name}.cs8", lambda p: ft8gen.slot(1000, p, given=[(msg, hz, db)]))
    return p


def wspr_file(seed):
    """wsprgen period `seed` (6 stations, about 20 s to make, 540 MB)"""
    import wsprgen
    return cached(f"wspr_{seed}.cs8", lambda p: wsprgen.period(seed, p))


# ---- tests: name -> (needs, function). needs: set of "radio", "hackrf", "tx", "research" (quick or full: the matrix below) ----
TESTS = {}


def test(*needs):
    def reg(f):
        TESTS[f.__name__] = (set(needs), f)
        return f
    return reg


@test("radio")
def version(c, r):
    r["fw"] = fw_of(c)
    assert "PocketFox" in r["fw"], r["fw"]


@test("radio")
def temp_sensor(c, r):
    mv = [int(field(c.cmd("temp"), "temp")) for _ in range(3)]
    r["mv"] = mv
    assert all(900 <= v <= 1700 for v in mv), f"temp mV out of range: {mv}"
    assert max(mv) - min(mv) <= 10, f"readings spread {max(mv) - min(mv)} mV"


@test("radio")
def keys_idle(c, r):
    """The key matrix with nothing pressed (kscan): every line high, the released rows back up within 50 us, the scan
    accepted and no key read. A stuck line or a slow row would make keys appear by themselves."""
    lines = [s for s in c.cmd("kscan") if s.startswith("kscan ")]
    assert lines, "no kscan line"
    w = lines[-1].split()
    r["kscan"] = " ".join(w[2:])
    assert w[2:4] == ["g", "0"] and w[4:9] == ["r", "0", "0", "0", "0"] and w[9:11] == ["all", "0"], r["kscan"]
    rec = [int(x) for x in w[12:16]]
    assert max(rec) <= 50, f"recovery {rec} us"
    assert w[16:] == ["keys"], f"read {' '.join(w[16:])}"


@test("radio")
def log_add(c, r):
    """QSOs entered by hand. Console: `log add g4abc cw 7020 579 559 IO91` is listed (the call upper case) with its reports and mode, and
    its ADIF has MODE CW, RST 579 / 559 and "entered by hand". On the radio: Log, 0 opens the form, the call typed
    as on a phone (4 / RIGHT / 4444 / RIGHT / 2 / RIGHT / 22 / RIGHT / 222 = G4ABC), UP to Save, OK: logged.
    Both test QSOs are deleted afterwards; the log ends as it was."""
    def log():
        lg = c.cmd("log", timeout=10, raw=True)
        return int(field(lg, "log") or 0), [x for x in lg if x.startswith("Q ")]

    n0, _ = log()
    added = []
    try:
        out = c.cmd("log add g4abc cw 7020 579 559 IO91", timeout=10)
        no = field(out, "no.")
        added.append(no)
        n1, rows = log()
        last = rows[-1].split() if rows else []
        r["console"] = " ".join(last)
        assert n1 == n0 + 1 and last[1] == no, f"log {n0} -> {n1}, last {last}"
        assert last[4:8] == ["G4ABC", "IO91", "579", "559"] and last[8] == "7.020000" and last[9] == "CW", last
        adif = " ".join(c.cmd("log adif", timeout=15, raw=True))
        rec = next((x for x in re.split(r"<EOR>", adif, flags=re.I) if f"no. {no}," in x), "")
        r["adif"] = rec.strip()
        for tag, val in (("CALL", "G4ABC"), ("MODE", "CW"), ("RST_SENT", "579"), ("RST_RCVD", "559"),
                         ("BAND", "40m")):
            assert re.search(rf"<{tag}:\d+>{val}\b", rec), f"ADIF {tag} not {val}: {rec}"
        assert "entered by hand" in rec, rec
        try:
            c.cmd("log add G4ABC cw 7020 5x9", timeout=10)
            raise AssertionError("report 5x9 accepted")
        except ConsoleError:
            pass

        c.cmd("app log")
        time.sleep(0.6)
        for k in ["0", "ok", "4", "right", "4", "4", "4", "4", "right", "2", "right", "2", "2", "right", "2", "2",
                  "2", "ok", "up", "ok"]:
            c.cmd(f"key {k}")
        time.sleep(1.0)
        n2, rows = log()
        last = rows[-1].split() if rows else []
        r["ui"] = " ".join(last)
        if n2 == n1 + 1:
            added.append(last[1])
        assert n2 == n1 + 1 and last[4] == "G4ABC", f"UI: log {n1} -> {n2}, last {last}"
    finally:
        for no in added:
            if no:
                c.cmd(f"log del {no}", timeout=10)
        c.cmd("key back")
        c.cmd("app home")
    assert log()[0] == n0, "the test QSOs were not all deleted"


@test("radio")
def workbench_cmds(c, r):
    """What the Workbench uses besides `set`: `get` has every setting (cwweight, hfssb, hfam, fmactive, fmmic);
    `set hfssb / hfam / cwweight` and `fm a step` take a value and refuse a wrong one; `log edit` changes a QSO's
    call, mode, reports, frequency and time, gives it the next number and deletes the old one. All set back."""
    def log():
        return [x for x in c.cmd("log", timeout=10, raw=True) if x.startswith("Q ")]

    s0 = settings(c)
    r["get"] = {k: s0.get(k) for k in ("cwweight", "hfssb", "hfam", "fmactive", "fmmic")}
    assert all(v is not None for v in r["get"].values()), f"get misses: {r['get']}"
    st0 = fm_status(c)["a"].get("step")
    added = []
    try:
        c.cmd("set hfssb 2200")
        c.cmd("set hfam 2500")
        c.cmd("set cwweight 55")
        s1 = settings(c)
        r["set"] = (s1["hfssb"], s1["hfam"], s1["cwweight"])
        r["bad"] = [refused(c, "set hfssb 2500"), refused(c, "set hfam 500"), refused(c, "set cwweight 90"),
                    refused(c, "fm a step 7000")]
        c.cmd("fm a step 12500")
        r["step"] = fm_status(c)["a"].get("step")

        no = field(c.cmd("log add DL1ABC ft8 28074 -10 -12 JO62", timeout=10), "no.")
        added.append(no)
        out = c.cmd(f"log edit {no} call oz1abc mode cw sent 579 rcvd 559 khz 28040 loc JO65 time 20261222 1530 "
                    "mycall sp5test/p myloc ko02md",
                    timeout=10)
        new = field(out, "now no.") or (out[-1].split()[-1] if out else "")
        added.append(new)
        rows = log()
        r["edited"] = next((x for x in rows if x.split()[1] == new), "")
        r["old_gone"] = not any(x.split()[1] == no for x in rows)
        r["bad_edit"] = [refused(c, f"log edit {new} sent 5x9"), refused(c, f"log edit {new} time 20261322 1530"),
                         refused(c, f"log edit {new} myloc ZZ99"),
                         refused(c, "log edit 999999 call G4ABC")]
    finally:
        for k in ("hfssb", "hfam", "cwweight"):
            c.cmd(f"set {k} {s0[k]}")
        if st0:
            c.cmd(f"fm a step {st0}")
        c.cmd(f"fm {s0['fmactive']}")
        for n in added:
            if n:
                refused(c, f"log del {n}")
    assert r["set"] == ("2200", "2500", "55"), r["set"]
    assert all(r["bad"]), f"a wrong value taken: {r['bad']}"
    assert r["step"] == "12500", r["step"]
    w = r["edited"].split()
    assert w[2:] == ["20261222", "153000", "OZ1ABC", "JO65", "579", "559", "28.040000", "CW", "SP5TEST/P",
                     "KO02"], r["edited"]
    assert r["old_gone"], "the old QSO is still in the log"
    assert all(r["bad_edit"]), f"a wrong edit taken: {r['bad_edit']}"
    r["cell"] = "get all, set hf/cw, fm step, log edit"


@test("radio")
def new_settings(c, r):
    """Brightness (percent), sidetone 0-5, the keyer's Ultimatic and Bug, Paddle swap and Start app: `set` takes
    each one's values and `get` reads them back, wrong values are refused; Custom 1 can be cleared when not in use.
    All set back."""
    s0 = settings(c)
    want = {"light": "25", "sidetone": "3", "cwkeyer": "4", "cwswap": "1", "start": "4"}
    try:
        c.cmd("set light 25")
        c.cmd("set sidetone 3")
        c.cmd("set cwkeyer ultimatic")
        c.cmd("set cwswap on")
        c.cmd("set start cw")
        s1 = settings(c)
        r["set"] = {k: s1.get(k) for k in want}
        c.cmd("set cwkeyer bug")
        r["bug"] = settings(c).get("cwkeyer")
        r["bad"] = [refused(c, "set light 0"), refused(c, "set light 1"), refused(c, "set sidetone 6"),
                    refused(c, "set cwkeyer x"), refused(c, "set start wspr")]
        c.cmd("set light 10")  # the dimmest, then back below: the display stays readable (by eye)
    finally:
        for k in want:
            c.cmd(f"set {k} {s0[k]}")
    r["back"] = {k: settings(c).get(k) for k in want}
    with kept(c) as old:
        c.cmd("band 10m")
        time.sleep(1.0)
        c.cmd("set freq 0")
        r["custom1_cleared"] = settings(c).get("freq")
        c.cmd("set freq 28100")
        c.cmd("band custom1")
        time.sleep(1.0)
        r["in_use_kept"] = refused(c, "set freq 0")
    assert r["set"] == want, r["set"]
    assert r["bug"] == "5", r["bug"]
    assert all(r["bad"]), f"a wrong value taken: {r['bad']}"
    assert r["back"] == {k: s0[k] for k in want}, r["back"]
    assert r["custom1_cleared"] == "0", r["custom1_cleared"]
    assert r["in_use_kept"], "Custom 1 cleared while in use"
    r["cell"] = "light, sidetone, keyer, swap, start, Custom 1 clear"


@test("radio")
def region(c, r):
    for n in (2, 3, 1):
        c.cmd(f"set region {n}")
        got = [s for s in c.cmd("get") if s.startswith("region=")]
        assert got == [f"region={n}"], got
    try:
        c.cmd("set region 4")
        raise AssertionError("region 4 accepted")
    except ConsoleError:
        pass


@test("radio")
def home_nav(c, r):
    def scr():
        return info(c, "screen")

    steps = [("start", scr())]
    for k, name in (("key 1", "1"), ("key back", "back"), ("key ok long", "ok long"), ("key back", "back")):
        c.cmd(k)
        time.sleep(0.3)
        steps.append((name, scr()))
    r["steps"] = steps
    assert [s for _, s in steps] == ["home", "rx", "home", "menu", "home"], steps
    assert info(c, "app") == "FT8"


def ui_menu(c):
    """(screen, settings level) from `info`"""
    line = next((x for x in c.cmd("info") if x.startswith("ui ")), "")
    m = re.search(r" menu (\S+)\s*$", line)
    return field([line], "screen"), m.group(1) if m else "?"


@test("radio")
def quick_menu(c, r):
    """Each mode app opens its own settings from its screen (FT8 and FM: OK held, CW: OK; FM: the VFO in use) and
    BACK returns to the app's screen; # opens help there and BACK closes it."""
    steps, bad = [], []
    for app, screen, key, level in (("ft8", "rx", "key ok long", "ft8"), ("cw", "hf", "key ok", "cw"),
                                    ("fm", "fm", "key ok long", "fm-a|fm-b")):
        c.cmd(f"app {app}", timeout=35)
        time.sleep(1.0)
        got = [ui_menu(c)]
        c.cmd(key)
        time.sleep(0.4)
        got.append(ui_menu(c))
        c.cmd("key back")
        time.sleep(0.4)
        got.append(ui_menu(c))
        c.cmd("key hash")
        time.sleep(0.4)
        got.append(ui_menu(c))
        c.cmd("key back")
        time.sleep(0.4)
        got.append(ui_menu(c))
        if got[1][0] == "menu" and got[1][1] in level.split("|"):
            level = got[1][1]  # FM: VFO A or B, whichever is in use
        want = [(screen, "-"), ("menu", level), (screen, "-"), ("help", "-"), (screen, "-")]
        steps.append({"app": app, "got": got})
        if got != want:
            bad.append(f"{app}: {got}, want {want}")
    c.cmd("app ft8", timeout=35)
    r["steps"] = steps
    assert not bad, "; ".join(bad)


# Home tiles: key, the app's console name, the screen it opens, whether it is a mode app (switching asks)
HOME = [("1", "FT8", "rx", True), ("2", "FT4", "rx", True), ("3", "WSPR", "home", False),  # WSPR off: stays Home
        ("4", "CW", "hf", True),
        ("5", "FM", "fm", True), ("6", "HF_receiver", "hf", True), ("7", "Log", "log", False),
        ("8", "Settings", "menu", False), ("9", "About", "about", False)]


@test("radio")
def ui_screens(c, r):
    """Every Home tile by its number key. A mode app other than the running one asks "Switch to X?" first (OK:
    it runs, its screen opens). BACK goes Home. Ends on FT8 again. The UI must
    answer all the way (no stall, no restart), every task keep 200 B of stack (`stat`)."""
    def ui():
        x = c.cmd("info")
        return field(x, "screen"), field(x, "app"), field(x, "ask"), float(field(x, "s") or 0)

    up0 = ui()[3]  # the clock: back near 0 after a restart
    seen, bad = {}, {}
    for k, app, screen, mode_app in HOME + [HOME[0]]:  # FT8 again at the end: a switch back
        running = ui()[1]
        c.cmd(f"key {k}")
        time.sleep(0.6)
        first = ui()
        if mode_app and app != running:
            if first[:3] != ("home", running, app):
                bad[app] = f"no question: {first[:3]}"
            c.cmd("key ok")
            time.sleep(1.5)
        got = ui()
        c.cmd("key back")
        time.sleep(0.6)
        back = ui()
        seen[app] = {"screen": got[0], "app": got[1], "after_back": back[0]}
        want_app = app if mode_app else running
        if (got[0], got[1], back[0]) != (screen, want_app, "home"):
            bad[app] = f"(screen, app, after BACK) {(got[0], got[1], back[0])}, want {(screen, want_app, 'home')}"
    r["tiles"] = seen
    up1 = ui()[3]
    r["clock_s"] = [up0, up1]
    st = c.cmd("stat")
    r["stacks_free"] = {m.group(1): int(m.group(2)) for x in st for m in [re.match(r"stack (\S+) free (\d+)", x)] if m}
    r["heap"] = next((x for x in st if x.startswith("heap")), "")
    assert not bad, f"tiles: {bad}"
    low = {k: v for k, v in r["stacks_free"].items() if v < 200}
    assert r["stacks_free"] and not low, f"task stacks under 200 B free: {low or 'none listed'}"
    assert up1 >= up0, f"the radio restarted: clock {up0} -> {up1} s"


@test("radio")
def app_switch(c, r):
    """FT8 -> FT4 -> HF receiver -> CW -> FM -> FT8 -> Home from the console (`app`): each app runs and its
    screen opens, as Home + OK; FT8 decodes again within 40 s afterwards (the receive path
    comes back from every app). WSPR is off (2026-12-22): `app wspr` refused, the app that runs unchanged."""
    wait_rx(c)
    steps = []
    for name, want_app, want_screen, want_extra in (
            ("ft4", "FT4", "rx", "slot 7500 ms"), ("hf", "HF_receiver", "hf", ""),
            ("cw", "CW", "hf", ""), ("fm", "FM", "fm", ""), ("ft8", "FT8", "rx", "slot 15000 ms"), ("home", "FT8", "home", "")):
        out = " ".join(c.cmd(f"app {name}", timeout=35))
        steps.append({"app": name, "out": out, "info": [info(c, "app"), info(c, "screen")]})
        assert f"app {want_app} screen {want_screen}" in out and want_extra in out, f"app {name}: {out!r}"
        assert steps[-1]["info"] == [want_app, want_screen], f"app {name}: info {steps[-1]['info']}"
        time.sleep(1.0)
    r["steps"] = steps
    try:
        out = c.cmd("app wspr")
        raise AssertionError(f"app wspr accepted: {out}")
    except ConsoleError as e:
        assert "not in this version" in str(e), f"app wspr: {e}"
    assert info(c, "app") == "FT8", f"app wspr changed the app: {info(c, 'app')}"
    r["ft8_back_s"] = ft8_decodes_again(c, rx_last_slot(c))
    assert r["ft8_back_s"] is not None, "FT8 did not decode again within 40 s"


@test("radio")
def custom_freqs(c, r):
    """Custom 1-4 on the console: set Custom 2, switch to it (band and dial), the one in use not cleared, the
    presets' order passes over Custom ones not set, Custom 2 cleared again; the user's Custom 2-4 set back."""
    s0 = settings(c)
    if "custom2" not in s0:
        r["skip"] = "firmware without Custom 2-4"
        return
    c.cmd("app ft8", timeout=35)  # after a restart nothing runs: a band asked for waits for FT8 / FT4 / WSPR
    time.sleep(1.0)
    wait_rx(c, 40)  # a band is taken when the radio is free (FT8's calibration after a restart)
    c.cmd("band 10m")
    time.sleep(1.0)
    for k in ("custom2", "custom3", "custom4"):
        c.cmd(f"set {k} 0")
    c.cmd("set custom2 28180")
    assert settings(c)["custom2"] == "28180", settings(c)
    c.cmd("band custom2")
    g = band_wait(c, "13")
    r["after_switch"] = {"band": g["band"], "custom2": g["custom2"]}
    assert g["band"] == "13", g["band"]  # Custom 2 is band 13
    for cmd, what in (("set custom2 0", "the Custom in use was cleared"),
                      ("band custom3", "switched to a Custom not set")):  # Custom 1 may be cleared (new_settings)
        try:
            c.cmd(cmd)
            raise AssertionError(what)
        except ConsoleError:
            pass
    c.cmd("band custom 3 28190")  # sets Custom 3 and switches to it
    g = band_wait(c, "14")
    assert g["band"] == "14" and g["custom3"] == "28190", g
    c.cmd("band 10m")
    time.sleep(1.0)
    c.cmd("set custom2 0")
    c.cmd("set custom3 0")
    g = settings(c)
    for k in ("custom2", "custom3", "custom4"):  # the user's own back
        c.cmd(f"set {k} {s0[k]}")
    assert g["custom2"] == "0" and g["custom3"] == "0" and g["band"] == "3", g


@test("radio", "tx")  # a broken lock would key a carrier: only with the radio on the attenuators
def band_lock(c, r):
    """TX refused outside the region's amateur bands we key, CB always. Checked with `tune` (the carrier is the
    quickest TX request); on an allowed band the carrier is NOT keyed here (that is tx_lock_rf, into the HackRF)."""
    res = {}
    with kept(c):
        _band_lock(c, res)
    r["refusals"] = res
    assert all(v == "refused" for v in res.values()), res


def _band_lock(c, res):
    c.cmd("app ft8", timeout=35)  # after a restart nothing runs (Home): FT8 takes the bands and the tune requests
    for name, khz in (("CB 27.265", 27265), ("CB edge 26.000", 26000), ("25 MHz (not amateur)", 25000),
                      ("20m (RX only)", 14074), ("11m-10m edge 27.999", 27999), ("above 10m 29.800", 29800)):
        c.cmd(f"band custom {khz}")
        time.sleep(0.5)
        keyed = any("tune on" in s for s in c.cmd("tune on"))
        c.cmd("halt")
        res[name] = "KEYED" if keyed else "refused"


@test("radio", "hackrf", "tx")
def tx_lock_rf(c, r):
    """The HackRF listens (through >= 60 dB): no RF where TX is refused (CB, 25 MHz, 20 m, above 10 m), RF on 10 m.
    The refusals come first, then the 10 m carrier (about 2 s)."""
    meas = {}
    with kept(c), changed(c, power="2"):
        _tx_lock_rf(c, meas)
    r["rf"] = meas
    bad = [k for k, v in meas.items() if not k.startswith("10m") and (v["keyed"] or v["above_floor_db"] > 10)]
    assert not bad, f"RF where TX is refused: {bad}"
    ten = meas["10m 28075.44 kHz"]
    assert ten["keyed"] and ten["above_floor_db"] > 30, f"no 10 m carrier on the HackRF: {ten}"


def _tx_lock_rf(c, meas):
    for khz in (27265, 25000, 26000, 14074, 29800):
        c.cmd(f"band custom {khz}")
        time.sleep(0.3)
        out = c.cmd("tune on")
        worst = max(rf_above_floor(f) for f in (khz * 1000 + 1444, khz * 1000))
        c.cmd("halt")
        meas[f"{khz} kHz"] = {"keyed": any("tune on" in s for s in out), "above_floor_db": worst}
    c.cmd("band 10m")
    time.sleep(0.3)
    out = c.cmd("tune on")
    pk, fl, off, clip = RF.tone(28075440, lna=8, vga=8)
    c.cmd("halt")
    meas["10m 28075.44 kHz"] = {"keyed": any("tune on" in s for s in out), "above_floor_db": round(pk - fl, 1),
                                "offset_hz": off, "clip": clip}


@test("radio", "hackrf", "tx")
def tx_stop(c, r):
    """Every way of stopping TX stops the RF (the HackRF listens 0.25 s, > 10 dB over its floor = RF):
    a CW message stopped by leaving the app (`app ft8`) and by `halt` right after `cw send` (before the key); an FT8
    CQ stopped by switching to FT4 mid-transmission."""
    meas = {}
    f = 28050000
    with changed(c, power="2", calauto="0", timeauto="0", txhz="1500", cqslot="1st"):
        c.cmd("app cw")
        time.sleep(2.0)
        c.cmd(f"hf {f} cw")
        time.sleep(1.5)
        c.cmd("cw send PARIS PARIS PARIS PARIS")
        time.sleep(1.5)
        meas["cw keying"] = rf_above_floor(f)
        c.cmd("app ft8")  # FT8 runs: the message must stop
        time.sleep(0.5)
        meas["cw after app ft8"] = rf_above_floor(f)
        time.sleep(1)
        c.cmd("app cw")
        time.sleep(2.0)
        c.cmd(f"hf {f} cw")
        time.sleep(1.5)
        c.cmd("cw send PARIS PARIS PARIS PARIS")
        c.cmd("halt")
        time.sleep(0.5)
        meas["cw halted before the key"] = rf_above_floor(f)
        r["cw"] = c.cmd("cw")
        c.cmd("app ft8", timeout=35)
        wait_rx(c)
        time.sleep(2.5)  # a calibration key (if one ran) leaves a 2 s gap
        c.cmd("band 10m")
        c.cmd("qso clear")
        sync_clock(c)
        e0 = next_slot(30, 4)
        time.sleep(max(0, e0 - 3 - time.time()))
        c.cmd("qso cq")
        c.cmd("qso tx on")
        time.sleep(max(0, e0 + 3 - time.time()))
        meas["ft8 keying"] = rf_above_floor(DIAL + 1500)
        c.cmd("app ft4")
        time.sleep(0.5)
        meas["ft8 after app ft4"] = rf_above_floor(DIAL + 1500)
        r["qso_after"] = c.cmd("qso")[:1]
        c.cmd("halt")
        c.cmd("qso clear")
        c.cmd("app ft8")
    r["above_floor_db"] = meas
    assert meas["cw keying"] > 30 and meas["ft8 keying"] > 30, f"no RF where it should be: {meas}"
    bad = {k: v for k, v in meas.items() if "keying" not in k and v > 10}
    assert not bad, f"RF after a stop: {bad}"
    assert "tx 0" in " ".join(r["qso_after"]), f"the QSO still has TX on after the switch: {r['qso_after']}"


def hf_rx(c, r, cases, am_hz):
    """HF receiver: the HackRF's carrier heard as the tone it should be in USB and LSB, AM shows the carrier on the
    signal level; FT8 decodes nothing meanwhile and decodes again after. Ends back on FT8. Tolerance: the Si4732's
    kHz grid error (coarse calibration only, agent-docs/si4732-khz-grid.md), half the grid step and the crystal's
    default error: +-250 Hz below 18 MHz, +-400 Hz above (step 585 Hz at 28 MHz). LSB is checked where a band uses
    it (below 10 MHz): on 10 m it is heard about 330 Hz lower than USB on the same kHz (recorded, not checked)."""
    res = []
    try:
        c.cmd("app hf")
        time.sleep(2.0)
        assert info(c, "app") == "HF_receiver", c.cmd("info")
        last0 = rx_last_slot(c)
        for dial, mode, car in cases:
            c.cmd(f"hf {dial} {mode}")
            time.sleep(1.5)
            h = RF.carrier(car)
            try:
                time.sleep(1.5)
                hz, std, pk = tone_hz(c)
            finally:
                h.stop()
            time.sleep(0.3)
            res.append({"dial": dial, "mode": mode, "carrier": car - dial, "tone": hz, "std": std, "pk_db": pk})
        c.cmd(f"hf {am_hz} am")  # AM: the signal level with and without the carrier
        time.sleep(2.0)
        q0 = int(field(c.cmd("hf"), "rssi"))
        h = RF.carrier(am_hz)
        try:
            time.sleep(1.5)
            q1 = int(field(c.cmd("hf"), "rssi"))
        finally:
            h.stop()
        r["am_rssi"] = [q0, q1]
        time.sleep(16)  # a whole slot with the HF receiver: not decoded
        r["ft8_last_slot"] = [last0, rx_last_slot(c)]
    finally:
        c.cmd("app ft8")
    r["tones"] = res
    r["ft8_back_s"] = ft8_decodes_again(c, r["ft8_last_slot"][1])
    assert info(c, "app") == "FT8"
    def off(x):
        return abs(x["tone"] - (x["carrier"] if x["mode"] == "usb" else -x["carrier"]))

    checked = [x for x in res if x["mode"] == "usb" or x["dial"] < 10_000_000]
    bad = [x for x in checked if off(x) > (250 if x["dial"] < 18_000_000 else 400) or x["pk_db"] < 15]
    assert not bad, f"tones off: {bad}"
    assert r["am_rssi"][1] >= r["am_rssi"][0] + 10, f"AM: the carrier not seen, rssi {r['am_rssi']}"
    assert r["ft8_last_slot"][0] == r["ft8_last_slot"][1], f"FT8 decoded while the HF receiver ran: {r['ft8_last_slot']}"
    assert r["ft8_back_s"] is not None, "FT8 did not decode again within 40 s"
    r["cell"] = "max " + str(max(round(off(x)) for x in checked)) + " Hz off"


@test("radio", "hackrf")
def rx_hf_40m(c, r):
    """HF receiver on 40 m (Si4732): USB and LSB tones, the AM carrier (hf_rx)."""
    hf_rx(c, r, [(7100000, "usb", 7101000), (7100000, "lsb", 7099000), (7074000, "usb", 7075500)], 7300000)


@test("radio", "hackrf")
def hf_cw_keys(c, r):
    """HF receiver: UP / DOWN step the filter (USB 3.0 -> 4.0 -> 2.2 kHz), `hf` shows it; with 1.0 kHz a HackRF carrier
    1800 Hz up is cut, with 3.0 kHz heard. CW app: digits type a frequency straight away, # the point (28040.5 OK);
    side key 2 opens
    the messages, 5 there clears the decoded text and closes, nothing is sent."""
    def heard(f):
        h = RF.carrier(f, amp=8, vga=0)
        try:
            time.sleep(1.5)
            return list(tone_hz(c, rows=8, lo=200, hi=3000))
        finally:
            h.stop()
            time.sleep(0.3)

    try:
        c.cmd("app hf")
        time.sleep(2.0)
        c.cmd("hf 28100000 usb")
        c.cmd("hf bw 3000")
        time.sleep(1.0)
        bws = []
        for k in ("up", "down", "down"):
            c.cmd(f"key {k}")
            time.sleep(0.3)
            bws.append(int(field(c.cmd("hf"), "bw")))
        r["bw"] = bws
        c.cmd("hf bw 1000")
        time.sleep(0.8)
        r["narrow"] = heard(28_101_800)
        c.cmd("hf bw 3000")
        time.sleep(0.8)
        r["wide"] = heard(28_101_800)
        c.cmd("app cw")
        time.sleep(2.0)
        for k in ("2", "8", "0", "4", "0", "hash", "5"):  # # is the point: 28040.5 kHz
            c.cmd(f"key {k}")
        c.cmd("key ok")
        time.sleep(0.5)
        r["typed"] = int(c.cmd("hf")[0].split()[2])
        c.cmd("key side2")
        time.sleep(0.3)
        r["menu"] = info(c, "screen")
        c.cmd("key 5")
        time.sleep(0.5)
        r["cw"] = c.cmd("cw")
    finally:
        c.cmd("app hf")  # the filter back to its default (hf bw: the HF receiver's modes)
        time.sleep(1.0)
        c.cmd("hf bw 3000")
        c.cmd("app ft8")
    assert r["bw"] == [4000, 3000, 2200], f"filter steps {r['bw']}"
    assert r["wide"][2] >= 18 and abs(r["wide"][0] - 1800) <= 400, f"3.0 kHz: {r['wide']}"
    assert not (r["narrow"][2] >= 18 and abs(r["narrow"][0] - 1800) <= 400), f"1.0 kHz passed 1800 Hz: {r['narrow']}"
    assert r["typed"] == 28040500, f"typed {r['typed']}"
    assert not any("sending" in x for x in r["cw"]), f"sent: {r['cw']}"
    r["cell"] = "filter, digits, messages"


@test("radio", "hackrf")
def rx_hf_10m(c, r):
    """HF receiver on 10 m (Si4732): USB and LSB tones, the AM carrier (hf_rx)."""
    hf_rx(c, r, [(28074000, "usb", 28075000), (28500000, "usb", 28501500), (28500000, "lsb", 28499000)], 29000000)


def cw_rx(c, r, f):
    """CW app receiving a weak HackRF carrier, after the user's calibration (`cw cal`, Side 1 long: the automatic one
    is FT8's and leaves the Si4732 up to about 250 Hz off on 10 m; 18-30 MHz only, below that RIT): heard at the
    pitch (400 / 600 / 800 Hz) when on the frequency shown, RIT +-200 Hz moves it by -+200 Hz (+-120 Hz: the
    Si4732's kHz grid); each filter passes the pitch, and the narrow ones (500 Hz, 1.0 and 1.2 kHz) do not pass a
    carrier 1.2 kHz up (an 1800 Hz tone). Back on FT8 the receiver has its full width again (an 1800 Hz tone heard
    with the 500 Hz CW filter set)."""
    def heard(off_hz, lo=200, hi=3000, at=f):
        h = RF.carrier(at + off_hz, amp=8, vga=0)  # weak: the 6-bit waterfall does not saturate
        try:
            time.sleep(1.5)
            return tone_hz(c, rows=8, lo=lo, hi=hi)
        finally:
            h.stop()
            time.sleep(0.3)

    tones, filt = [], []
    with changed(c, cwpitch="600", cwfilter="500"):
        try:
            c.cmd("app cw")
            time.sleep(2.0)
            assert info(c, "app") == "CW", c.cmd("info")
            c.cmd(f"hf {f} cw")
            c.cmd("cw rit 0")
            time.sleep(1.0)
            if f >= 18_000_000:  # the BK4829 keys the calibration carrier from 18 MHz up; below, RIT only
                c.cmd("cw cal", timeout=15)
                r["cal"] = c.cmd("cw")
                time.sleep(1.0)
            for pitch, rit in ((600, 0), (400, 0), (800, 0), (600, 200), (600, -200)):
                c.cmd(f"set cwpitch {pitch}")
                c.cmd(f"cw rit {rit}")
                time.sleep(0.5)
                hz, std, pk = heard(0)
                tones.append({"pitch": pitch, "rit": rit, "want": pitch - rit, "tone": hz, "pk_db": pk})
            r["cw"] = c.cmd("cw")
            c.cmd("cw rit 0")
            c.cmd("set cwpitch 600")
            for w in (500, 1000, 1200, 2200, 3000):
                c.cmd(f"set cwfilter {w}")
                time.sleep(0.5)
                p_hz, _, p_pk = heard(0)
                o_hz, _, o_pk = heard(1200)
                filt.append({"filter": w, "pitch": [p_hz, p_pk], "off1800": [o_hz, o_pk]})
            c.cmd("set cwfilter 500")
        finally:
            c.cmd("app ft8")
        time.sleep(2.0)
        wait_rx(c, 40)  # opening FT8 calibrates: the receiver is the calibration's until then
        dial = int(next(re.match(r"band \S+ \S+ (\d+)", x).group(1) for x in c.cmd("info") if x.startswith("band ")))
        r["ft8_1800"] = list(heard(1800, at=dial))
    r["tones"], r["filters"] = tones, filt
    assert info(c, "app") == "FT8"
    # FT8's width back: the 1800 Hz carrier heard (the 500 Hz CW filter would cut it); its exact tone is the automatic
    # calibration's (the Si4732 up to about 250 Hz off), which FT8's decoder does not need
    assert abs(r["ft8_1800"][0] - 1800) <= 400 and r["ft8_1800"][2] >= 18, f"FT8 after CW: {r['ft8_1800']}"
    bad = [x for x in tones if abs(x["tone"] - x["want"]) > 120 or x["pk_db"] < 18]
    assert not bad, f"pitch / RIT off: {bad}"
    passed = lambda hz_pk, want: abs(hz_pk[0] - want) <= 120 and hz_pk[1] >= 18  # noqa: E731
    bad = [x for x in filt if not passed(x["pitch"], 600) or passed(x["off1800"], 1800) != (x["filter"] >= 2200)]
    assert not bad, f"filters: {bad}"
    r["cell"] = f"pitch max {max(round(abs(x['tone'] - x['want'])) for x in tones)} Hz off"


@test("radio", "hackrf")
def rx_cw_40m(c, r):
    """CW receive on 40 m, 7.030 MHz (cw_rx: pitch, RIT, filters)."""
    cw_rx(c, r, 7_030_000)


@test("radio", "hackrf")
def rx_cw_10m(c, r):
    """CW receive on 10 m, 28.050 MHz (cw_rx: pitch, RIT, filters)."""
    cw_rx(c, r, 28_050_000)


def cw_file(text, wpm, amp=20.0):
    """keyed carrier on the dial (CW heard at the pitch with the receiver on the dial + pitch), 5 ms edges, 1 s of
    silence before and after: an IQ file for the HackRF (ft8gen's format: it tunes DIAL - SHIFT)"""
    import numpy as np
    import ft8gen

    def make(path):
        fs = ft8gen.FS
        env = [np.zeros(fs)]
        edge = 0.5 - 0.5 * np.cos(np.pi * np.arange(int(0.005 * fs)) / int(0.005 * fs))
        for on, ms in cw_periods(text, wpm):
            n = int(ms * fs / 1000)
            e = np.ones(n) if on else np.zeros(n)
            if on and n > 2 * len(edge):
                e[:len(edge)], e[-len(edge):] = edge, edge[::-1]
            env.append(e)
        env.append(np.zeros(fs))
        y = amp * np.concatenate(env) * np.exp(2j * np.pi * ft8gen.SHIFT * np.arange(sum(map(len, env))) / fs)
        iq = np.empty(2 * len(y), np.int8)
        iq[0::2] = np.clip(np.round(y.real), -127, 127)
        iq[1::2] = np.clip(np.round(y.imag), -127, 127)
        iq.tofile(path)
        return {"text": text, "wpm": wpm}

    return cached(f"cw_{wpm}_{text.replace(' ', '_')}.cs8", make)


@test("radio", "hackrf", "tx")
def rx_cw_decode_10m(c, r):
    """CW app: `cw cal` (three calibration keys, the PA at a low drive) leaves a correction; a HackRF carrier on the
    frequency shown is then heard at the pitch within 60 Hz (without: up to about 200 Hz off, the Si4732's kHz grid).
    The decoder reads keyed CW from the HackRF (20 WPM): the callsign in the text."""
    f = 28_050_000
    path, _ = cw_file("CQ CQ DE DL1ABC DL1ABC K", 20)
    with changed(c, cwpitch="600", cwfilter="500"):
        try:
            c.cmd("app cw")
            time.sleep(2.0)
            c.cmd(f"hf {f} cw")
            c.cmd("cw rit 0")
            time.sleep(1.0)
            c.cmd("cw cal", timeout=15)
            r["cw"] = c.cmd("cw")
            fix = field(r["cw"], "fix")
            assert fix and fix != "none", f"no correction: {r['cw']}"
            h = RF.carrier(f, amp=8, vga=0)
            try:
                time.sleep(1.5)
                r["tone"] = list(tone_hz(c, rows=8, lo=200, hi=1500))
            finally:
                h.stop()
            c.cmd("cw clear")
            time.sleep(0.5)
            p = RF.play(path, f - ft8gen_shift())
            p.wait(timeout=30)
            time.sleep(1.0)
            r["cwrx"] = next((x for x in c.cmd("cw") if x.startswith("cwrx")), "")
        finally:
            c.cmd("app ft8")
    assert abs(r["tone"][0] - 600) <= 60 and r["tone"][2] >= 18, f"after cw cal the carrier is heard at {r['tone']}"
    assert "DL1ABC" in r["cwrx"], f"decoder: {r['cwrx']}"


def cw_rx_bk(c, r, f, amp=8):
    """CW app on 2 m / 70 cm (the BK4829 in DSB, no calibration): a weak HackRF carrier on the frequency shown is
    heard near the pitch (off by the crystal's error); RIT +-200 Hz and a 100 Hz step (the LO only, no full set-up)
    move the tone by 200 / 100 Hz within 30 Hz (the other way round when the crystal puts the carrier under the LO:
    DSB). With the RIT taking up the crystal's error the decoder reads keyed CW (20 WPM): the callsign in the text."""
    path, _ = cw_file("CQ CQ DE DL1ABC DL1ABC K", 20)

    def heard(lo=200, hi=3000):
        h = RF.carrier(f, amp=amp, vga=0)
        try:
            time.sleep(1.5)
            return list(tone_hz(c, rows=8, lo=lo, hi=hi))
        finally:
            h.stop()
            time.sleep(0.3)

    moves = []
    with changed(c, cwpitch="600", cwfilter="500"):
        try:
            c.cmd("app cw")
            time.sleep(2.0)
            assert info(c, "app") == "CW", c.cmd("info")
            out = c.cmd(f"hf {f} cw")
            assert not any("ERR" in x for x in out), f"hf {f} cw: {out}"
            c.cmd("cw rit 0")
            time.sleep(1.5)
            r["hf"] = c.cmd("hf")
            r["tone0"] = t0 = heard()
            for what, cmd, want in (("rit +200", "cw rit 200", -200), ("rit -200", "cw rit -200", 200),
                                    ("step +100", f"hf {f + 100} cw", -100)):
                c.cmd(cmd)
                time.sleep(0.5)
                moves.append({"move": what, "want": want, "got": round(heard()[0] - t0[0])})
                c.cmd("cw rit 0")
                c.cmd(f"hf {f} cw")
            sign = 1 if moves[0]["got"] < 0 else -1  # -1: the carrier is under the LO (DSB: the tone moves the other way)
            rit = int(round(sign * (t0[0] - 600) / 10.0)) * 10
            r["rit"] = rit
            c.cmd(f"cw rit {rit}")
            time.sleep(0.5)
            r["tone_rit"] = heard()
            c.cmd("cw clear")
            time.sleep(0.5)
            p = RF.play(path, f - ft8gen_shift())
            p.wait(timeout=30)
            time.sleep(1.0)
            r["cwrx"] = next((x for x in c.cmd("cw") if x.startswith("cwrx")), "")
        finally:
            c.cmd("cw rit 0")
            c.cmd("app ft8")
    r["moves"] = moves
    assert t0[2] >= 18, f"carrier not heard: {t0}"
    bad = [m for m in moves if abs(abs(m["got"]) - abs(m["want"])) > 30]
    assert not bad, f"RIT / step: {bad}"
    assert abs(r["tone_rit"][0] - 600) <= 60, f"with RIT {rit} the carrier is heard at {r['tone_rit']}"
    assert "DL1ABC" in r["cwrx"], f"decoder: {r['cwrx']}"
    r["cell"] = f"crystal {round(t0[0] - 600):+d} Hz, decoded"


@test("radio", "hackrf")
def rx_cw_2m(c, r):
    """CW receive on 2 m, 144.050 MHz (cw_rx_bk: BK4829 chip 0, RIT, step, decoder)."""
    cw_rx_bk(c, r, 144_050_000)


@test("radio", "hackrf")
def rx_cw_70cm(c, r):
    """CW receive on 70 cm, 432.050 MHz (cw_rx_bk: BK4829 chip 1, RIT, step, decoder; the HackRF's carrier stronger:
    at 8 it was 16 dB over the noise)."""
    cw_rx_bk(c, r, 432_050_000, amp=20)


# ---- FM ----

def fm_file(seconds, tone_hz=1000.0, dev_hz=2500.0, sub=None, sub_dev=500.0, amp=20.0):
    """an FM signal for the HackRF (ft8gen's format: it tunes the frequency - SHIFT): a steady audio tone at dev_hz
    deviation plus a sub-tone: ("ctcss", Hz) or ("dcs", 23-bit word, inverted), at sub_dev"""
    import numpy as np
    import ft8gen

    def make(path):
        fs = ft8gen.FS
        n = int(seconds * fs)
        t = np.arange(n) / fs
        f = dev_hz * np.sin(2 * np.pi * tone_hz * t) if tone_hz else np.zeros(n)
        if sub and sub[0] == "ctcss":
            f += sub_dev * np.sin(2 * np.pi * sub[1] * t)
        elif sub and sub[0] == "dcs":
            bits = [(sub[1] >> k) & 1 for k in range(23)]  # sent from bit 0 on
            if sub[2]:
                bits = [1 - b for b in bits]
            idx = (t * 134.4).astype(int) % 23
            nrz = np.array(bits, float)[idx] * 2 - 1
            k = int(fs / 300)  # a short moving average: the edges softened
            nrz = np.convolve(nrz, np.ones(k) / k, mode="same")
            f += sub_dev * nrz
        ph = 2 * np.pi * np.cumsum(f) / fs
        y = amp * np.exp(1j * (ph + 2 * np.pi * ft8gen.SHIFT * t))
        iq = np.empty(2 * n, np.int8)
        iq[0::2] = np.clip(np.round(y.real), -127, 127)
        iq[1::2] = np.clip(np.round(y.imag), -127, 127)
        iq.tofile(path)
        return {"seconds": seconds}

    tag = "none" if not sub else f"{sub[0]}{sub[1]}{'i' if len(sub) > 2 and sub[2] else ''}"
    return cached(f"fm_{seconds}_{tone_hz}_{dev_hz}_{tag}_{amp}.cs8", make)


def dcs_word(code9):
    """fmtone.c's Golay (23,12) word for a DCS code (9 bits)"""
    data = 0x800 | code9
    r = data << 11
    for b in range(22, 10, -1):
        if r & (1 << b):
            r ^= 0xC75 << (b - 11)
    return data | (r & 0x7FF) << 12


def fm_status(c):
    """{"a": {...}, "b": {...}, "heard": ..., "tx": ...} from `fm`"""
    out = {}
    for line in c.cmd("fm"):
        w = line.split()
        if len(w) > 2 and w[0] == "fm" and w[1] in ("a", "b"):
            d = {"hz": int(w[2])}
            for k in ("shift", "txtone", "rxtone", "power", "step", "squelch", "mem", "dbm", "noise", "open", "ant", "weak"):
                if k in w:
                    d[k] = w[w.index(k) + 1]
            d["wide"] = "wide" in w
            d["state"] = next((x for x in ("active", "mute", "off") if x in w), "?")
            out[w[1]] = d
        elif w[:1] == ["fm"]:
            out["heard"] = w[w.index("heard") + 1] if "heard" in w else "?"
            out["tx"] = w[w.index("tx") + 1] if "tx" in w else "?"
            out["squelch"] = w[w.index("squelch") + 1] if "squelch" in w else "?"
            out["active"] = w[w.index("active") + 1] if "active" in w else "?"
    return out


@contextlib.contextmanager
def fm_kept(c):
    """the FM app on; its settings (both VFOs, squelch, the selected VFO) set back afterwards, FT8 back"""
    wait_rx(c, 40)  # FT8 calibrates after the app before (3 keys, 2 s off after each): no key until then
    c.cmd("app fm", timeout=35)
    time.sleep(1.0)
    old = fm_status(c)
    try:
        yield old
    finally:
        c.cmd("fm ptt off")
        for v in ("a", "b"):
            o = old[v]
            if o["hz"]:
                c.cmd(f"fm {v} {o['hz']}")
            c.cmd(f"fm {v} shift {o['shift']}")
            c.cmd(f"fm {v} txtone {o['txtone']}")
            c.cmd(f"fm {v} rxtone {o['rxtone']}")
            c.cmd(f"fm {v} {'wide' if o['wide'] else 'narrow'}")
            c.cmd(f"fm {v} power {o['power']}")
            c.cmd(f"fm {v} {o['state']}")
            if "squelch" in o:  # per VFO since 0.9.6
                c.cmd(f"fm {v} squelch {o['squelch']}")
        if "squelch" not in old["a"]:
            c.cmd(f"fm squelch {old['squelch']}")
        c.cmd(f"fm {old['active']}")
        c.cmd("save")
        c.cmd("app ft8", timeout=35)


def fm_open_while(c, path, f, v, settle=2.0):
    """play an FM file at f, read `fm` while it plays: (open during, dBm during, open after)"""
    p = RF.play(path, f - ft8gen_shift())
    time.sleep(settle)
    st = fm_status(c)[v]
    p.wait(timeout=30)
    time.sleep(1.0)
    after = fm_status(c)[v]
    return st["open"] == "1", int(st["dbm"]), after["open"] == "1"


def fm_rx_at(c, r, v, f, squelch=3):
    """FM app: a HackRF FM signal (1 kHz, 2.5 kHz deviation) opens VFO `v`'s squelch (level 3) on f; it is shut
    before and closes again when the signal stops. Returns the status after (the per-VFO squelch read back)."""
    path, _ = fm_file(6.0)
    c.cmd(f"fm {v} {f}")
    c.cmd(f"fm {v} rxtone off")
    c.cmd(f"fm {v} squelch {squelch}")
    c.cmd(f"fm {v} active")
    time.sleep(1.5)
    quiet = fm_status(c)[v]
    op, dbm, after = fm_open_while(c, path, f, v)
    r["run"] = {"quiet_open": quiet["open"] == "1", "open": op, "dbm": dbm, "open_after": after}
    assert quiet["open"] != "1", f"{f}: squelch open with no signal"
    assert op and dbm > -120, f"{f}: not opened by the signal (dBm {dbm})"
    assert not after, f"{f}: still open after the signal"
    r["cell"] = f"{dbm} dBm"
    return fm_status(c)


@test("radio", "hackrf")
def rx_fm_10m(c, r):
    """FM receive on 10 m: VFO B 29.600 MHz (the BK4829 through the relay), squelch 3."""
    with fm_kept(c):
        fm_rx_at(c, r, "b", 29_600_000)


@test("radio", "hackrf")
def rx_fm_dual_10m(c, r):
    """FM 2 m + 10 m: A 145.500 MHz and B 29.600 MHz both active. The relay goes with the selected VFO: a HackRF
    carrier on the selected VFO's band is heard in full, the other VFO is marked weak and hears its band's carrier
    much lower (the relay's leak, ~29 dB on the bench, 2026-12-22). RX only."""
    with fm_kept(c):
        c.cmd("fm a 145500000")
        c.cmd("fm b 29600000")
        c.cmd("fm a active")
        c.cmd("fm b active")
        res = {}
        for sel in ("a", "b"):
            c.cmd(f"fm {sel}")
            time.sleep(1.5)
            for v, f in (("a", 145_500_000), ("b", 29_600_000)):
                h = RF.carrier(f, amp=40, vga=20)
                try:
                    time.sleep(2.0)
                    st = fm_status(c)
                finally:
                    h.stop()
                time.sleep(0.5)
                res[f"sel {sel}, {v}"] = {"dbm": int(st[v]["dbm"]), "ant": st[v].get("ant"),
                                          "weak": st[v].get("weak")}
        r["res"] = res
    full_a, full_b = res["sel a, a"], res["sel b, b"]
    leak_a, leak_b = res["sel b, a"], res["sel a, b"]
    assert full_a["weak"] == "0" and full_b["weak"] == "0", f"the selected VFO marked weak: {res}"
    assert leak_a["weak"] == "1" and leak_b["weak"] == "1", f"the other VFO not marked weak: {res}"
    assert all(x["ant"] == "1" for x in res.values()), f"a VFO without a path: {res}"
    assert full_a["dbm"] > -95 and full_b["dbm"] > -95, f"the selected VFO not heard in full: {res}"
    assert full_a["dbm"] - leak_a["dbm"] > 15 and full_b["dbm"] - leak_b["dbm"] > 15, f"no relay difference: {res}"
    r["cell"] = f"2 m {full_a['dbm']}/{leak_a['dbm']}, 10 m {full_b['dbm']}/{leak_b['dbm']} dBm"


@test("radio", "hackrf")
def rx_fm_70cm(c, r):
    """FM receive on 70 cm: VFO B 433.500 MHz, squelch 3."""
    with fm_kept(c):
        fm_rx_at(c, r, "b", 433_500_000)


@test("radio", "hackrf")
def rx_fm_2m(c, r):
    """FM receive on 2 m, VFO A 145.500 MHz: the squelch per VFO (A 3 opens on the signal while B keeps 9); a
    signal with an 88.5 Hz CTCSS tone opens a receiver set to 88.5 and not one set to 100.0 (the RSSI high both
    times); DCS D023N opens one set to D023N; D023I is recorded (not a pass condition: the polarity of the path)."""
    f = 145_500_000
    p885, _ = fm_file(6.0, sub=("ctcss", 88.5))
    pdcs, _ = fm_file(6.0, sub=("dcs", dcs_word(0o23), False))
    with fm_kept(c):
        c.cmd("fm b squelch 9")
        st = fm_rx_at(c, r, "a", f, squelch=3)
        r["squelch"] = [st["a"].get("squelch"), st["b"].get("squelch")]
        res = {}
        for name, tone, path in (("88.5", "88.5", p885), ("100.0", "100.0", p885), ("D023N", "D023N", pdcs),
                                 ("D023I", "D023I", pdcs)):
            c.cmd(f"fm a rxtone {tone}")
            time.sleep(1.0)
            res[name] = fm_open_while(c, path, f, "a")
        r["tones"] = res
    assert r["squelch"] == ["3", "9"], f"squelch per VFO (A, B): {r['squelch']}"
    assert res["88.5"][0], f"88.5 Hz not opened: {res}"
    assert not res["100.0"][0] and res["100.0"][1] > -120, f"100.0 Hz opened by 88.5: {res}"
    assert res["D023N"][0], f"DCS D023N not opened: {res}"
    r["cell"] = "squelch A/B, CTCSS, DCS"


def refused(c, line):
    """the console's error for a command expected to be refused; "" when it was taken"""
    try:
        c.cmd(line)
        return ""
    except ConsoleError as e:
        return str(e)


def fm_mem_list(c):
    """the selected VFO's band's memories: {slot: (Hz, name)}"""
    out = {}
    for x in c.cmd("fm mem list"):
        w = x.split()
        if w[:1] == ["m"]:
            out[int(w[1])] = (int(w[2]), " ".join(w[12:]))  # m <n> <hz> shift . txtone . rxtone . <width> step . name
    return out


@test("radio")
def fm_keys(c, r):
    """FM by its keys (`key`, as pressed): digits type 145.5125 MHz; * OK, a name typed as on a phone (HIL, a letter
    deleted with *) and OK store it in the first free memory (the VFO then shows it); V/M goes to VFO mode and back to
    a memory, DOWN walks the memories; * on ours (memory mode) asks, OK deletes it; A/B selects VFO B, 0 switches it 70 cm / 10 m and back, 2 m typed on
    B is refused. Needs a free 2 m memory (the radio's own are
    left alone)."""
    def st():
        return fm_status(c)

    def key(*ks):
        for k in ks:
            c.cmd(f"key {k}")
            time.sleep(0.4)
        time.sleep(0.6)  # the UI task acts on the keys (a memory: a flash write)

    steps = {}
    with fm_kept(c):
        c.cmd("fm a")
        c.cmd("fm a active")
        time.sleep(0.5)
        if info(c, "screen") != "fm":
            c.cmd("app fm", timeout=35)
        mem0 = fm_mem_list(c)
        if len(mem0) >= 16:
            r["cell"] = "no free 2 m memory: not checked"
            return
        key(*"1455125")
        a = st()["a"]
        steps["typed"] = (a["hz"], a.get("mem"))
        # * OK: the memory, then its name as on a phone: 44 RIGHT 444 555 = HIL, a 2 typed and deleted (*)
        key("star", "ok", "4", "4", "right", "4", "4", "4", "5", "5", "5", "2", "star", "ok")
        mem1 = fm_mem_list(c)
        new = sorted(set(mem1) - set(mem0))
        a = st()["a"]
        steps["stored"] = (new, a.get("mem"))
        assert steps["typed"] == (145_512_500, "0"), f"typed: {steps['typed']}"
        assert len(new) == 1 and mem1[new[0]] == (145_512_500, "HIL") and a.get("mem") == str(new[0]), \
            f"stored: new {new}, {mem1}, shows mem {a.get('mem')}"
        n = new[0]
        key("vm")
        steps["vfo"] = st()["a"].get("mem")
        key("vm")
        first = st()["a"]
        steps["first"] = (first.get("mem"), first["hz"])
        for _ in range(16):  # to ours
            if st()["a"].get("mem") == str(n):
                break
            key("down")
        steps["walked"] = st()["a"].get("mem")
        key("star", "ok")
        mem2 = fm_mem_list(c)
        steps["deleted"] = (n in mem2, st()["a"].get("mem"))
        key("abc")
        b0 = st()
        key("0")
        b1 = st()["b"]["hz"]
        key("0")
        b2 = st()["b"]["hz"]
        key(*"1455000")  # 2 m on VFO B: refused ("2m on VFO A: ABC switches"), B keeps its frequency
        steps["b_2m_refused"] = st()["b"]["hz"] == b2
        key("abc")
        steps["vfo_b"] = (b0["active"], b0["b"]["hz"], b1, b2)
    r["steps"] = steps
    assert steps["vfo"] == "0", f"V/M did not go to VFO mode: {steps}"
    lo = min(mem1)
    assert steps["first"] == (str(lo), mem1[lo][0]), f"V/M did not load the first memory: {steps['first']}"
    assert steps["walked"] == str(n), f"DOWN did not reach memory {n}: {steps}"
    assert steps["deleted"] == (False, "0"), f"* OK did not delete memory {n}: {steps['deleted']}"
    act, h0, h1, h2 = steps["vfo_b"]
    band = lambda hz: "10m" if hz < 30_000_000 else "70cm"  # noqa: E731
    assert act == "b" and band(h1) != band(h0) and band(h2) == band(h0), f"VFO B / 0: {steps['vfo_b']}"
    assert steps["b_2m_refused"], f"2 m typed on VFO B was taken: {steps}"
    r["cell"] = "type, store, V/M, delete, B band, B refuses 2 m"


@test("radio")
def fm_mem(c, r):
    """FM memories: store VFO B (70 cm) to memory 16 with a name, list it, load it after a retune, delete it; then
    10 m memory 16 by band (`fm mem put / list / del 10m`, the Workbench), a frequency outside the band and a bad step
    refused."""
    with fm_kept(c):
        c.cmd("fm b 433450000")
        c.cmd("fm b shift 0")
        c.cmd("fm b txtone 88.5")
        c.cmd("fm mem store 16 HILTEST")
        r["list"] = c.cmd("fm mem list")
        c.cmd("fm b 433000000")
        c.cmd("fm mem load 16")
        st = fm_status(c)["b"]
        c.cmd("fm mem del 16")
        r["after"] = c.cmd("fm mem list")
        # any band directly (the Workbench): 10 m memory 16 written, listed, rewritten, deleted; one there before is
        # put back as it was
        old = [x for x in c.cmd("fm mem list 10m") if x.startswith("m 16 ")]
        c.cmd("fm mem put 10m 16 29620000 -100000 67.0 off narrow 10000 HIL 10")
        r["put"] = [x for x in c.cmd("fm mem list 10m") if x.startswith("m 16 ")]
        r["bad"] = [refused(c, "fm mem put 10m 16 145500000 0 off off narrow 10000 X"),
                    refused(c, "fm mem put 2m 16 145500000 0 off off narrow 7000 X")]
        c.cmd("fm mem del 10m 16")
        r["put_after"] = [x for x in c.cmd("fm mem list 10m") if x.startswith("m 16 ")]
        if old:
            w = old[0].split()
            c.cmd(f"fm mem put 10m 16 {w[2]} {w[4]} {w[6]} {w[8]} {w[9]} {w[11]} {' '.join(w[12:])}")
    assert any(x.startswith("m 16 433450000") and "HILTEST" in x for x in r["list"]), r["list"]
    assert st["hz"] == 433450000 and st["txtone"] == "88.5", st
    assert not any(x.startswith("m 16 ") for x in r["after"]), r["after"]
    assert r["put"] == ["m 16 29620000 shift -100000 txtone 67.0 rxtone Off narrow step 10000 HIL 10"], r["put"]
    assert all(r["bad"]), f"put outside the band / bad step taken: {r['bad']}"
    assert not r["put_after"], r["put_after"]
    r["cell"] = "store, list, load, del; put / list / del any band"


def fm_inst(iq_path, shift_hz, skip_s, secs):
    """the instantaneous frequency (Hz, carrier offset removed) at 50 kS/s and the offset"""
    import numpy as np
    from scipy.signal import resample_poly
    raw = np.fromfile(iq_path, dtype=np.int8)
    iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
    iq = iq[int(skip_s * RF.FS):int((skip_s + secs) * RF.FS)]
    n = np.arange(len(iq))
    x = resample_poly(iq * np.exp(-2j * np.pi * shift_hz * n / RF.FS), 1, 40)
    fs = RF.FS / 40
    fi = np.angle(x[1:] * np.conj(x[:-1])) * fs / (2 * np.pi)
    off = float(np.median(fi))
    return fi - off, fs, off


def fm_demod(iq_path, shift_hz, skip_s, secs):
    """(carrier offset Hz, sub-tone Hz, sub-tone peak deviation Hz) from a Record file tuned shift_hz below"""
    import numpy as np
    a, fs, off = fm_inst(iq_path, shift_hz, skip_s, secs)
    sp = np.abs(np.fft.rfft(a * np.hanning(len(a))))
    fr = np.fft.rfftfreq(len(a), 1 / fs)
    sel = (fr > 60) & (fr < 260)
    k = np.argmax(np.where(sel, sp, 0))
    from scipy.signal import butter, sosfiltfilt
    sos = butter(4, [fr[k] * 0.8, fr[k] * 1.25], btype="band", fs=fs, output="sos")
    dev = float(np.percentile(np.abs(sosfiltfilt(sos, a)), 99))
    return off, float(fr[k]), dev


def fm_dcs(iq_path, shift_hz, skip_s, secs, code9):
    """whether the DCS word of code9 is in the recording's sub-audio (134.4 bit/s). Both bit orders and both
    polarities are tried: the recording cannot tell N from I (the demodulator's sign is not known)."""
    import numpy as np
    from scipy.signal import butter, sosfiltfilt
    a, fs, _ = fm_inst(iq_path, shift_hz, skip_s, secs)
    lp = sosfiltfilt(butter(4, 300, btype="low", fs=fs, output="sos"), a)
    w = "".join(str((dcs_word(code9) >> i) & 1) for i in range(23))
    wants = (w, w[::-1])
    spb = fs / 134.4
    for ph in np.arange(0, spb, spb / 16):
        idx = (ph + np.arange(int((len(lp) - ph) / spb)) * spb).astype(int)
        bits = "".join("1" if v > 0 else "0" for v in lp[idx])
        inv = bits.translate(str.maketrans("01", "10"))
        if any(x in bits or x in inv for x in wants):
            return True
    return False


def fm_tx_at(c, r, v, f, tone="88.5", secs=2.0, tol_hz=2000):
    """FM TX on VFO `v` at f, simplex, `tone` (CTCSS or D023N), narrow, High, `secs` keyed by `fm ptt`: the HackRF
    hears the carrier on frequency (tol_hz), the sub-tone (CTCSS 88.5 +-1 Hz with 200-1200 Hz deviation, or the DCS
    word); the key log, the MCU temperature before and after. Returns the measurement."""
    import tempfile
    c.cmd(f"fm {v} {f}")
    c.cmd(f"fm {v} shift 0")
    c.cmd(f"fm {v} txtone {tone}")
    c.cmd(f"fm {v} narrow")
    c.cmd(f"fm {v} power 2")
    c.cmd(f"fm {v} active")
    time.sleep(2.5)  # a calibration key (the runner's check) leaves a 2 s gap
    x = {"temp_before": field(c.cmd("temp"), "temp")}
    with tempfile.TemporaryDirectory() as d:
        rec = RF.record(f"{d}/fm.iq", f - 250_000, secs + 2.0)
        time.sleep(0.8)
        c.cmd("fm ptt on")
        lines = c.listen(secs)
        c.cmd("fm ptt off")
        lines += c.listen(1.5, stop="K fm tx off")
        rec.wait(timeout=30)
        x["key"] = [y for y in lines if y.startswith("K fm")]
        x["off_hz"], x["sub_hz"], x["sub_dev"] = fm_demod(f"{d}/fm.iq", 250_000, 1.4, secs - 0.6)
        if tone.startswith("D"):
            x["dcs"] = fm_dcs(f"{d}/fm.iq", 250_000, 1.4, secs - 0.6, int(tone[1:4], 8))
    x["temp_after"] = field(c.cmd("temp"), "temp")
    name = f"{f} {tone}"
    r[name] = x
    assert any("K fm tx on" in y for y in x["key"]), f"{name}: not keyed: {x['key']}"
    assert any("K fm tx off" in y for y in x["key"]), f"{name}: not unkeyed: {x['key']}"
    assert abs(x["off_hz"]) <= tol_hz, f"{name}: carrier {x['off_hz']:+.0f} Hz off"
    if tone.startswith("D"):
        assert x["dcs"], f"{name}: no DCS word in the sub-audio"
    else:
        assert abs(x["sub_hz"] - float(tone)) <= 1.0, f"{name}: sub-tone at {x['sub_hz']:.1f} Hz"
        assert 200 <= x["sub_dev"] <= 1200, f"{name}: sub-tone deviation {x['sub_dev']:.0f} Hz"
    time.sleep(1.0)
    return x


@test("radio", "hackrf", "tx")
def tx_fm_10m(c, r):
    """FM TX on 10 m (VFO B 29.600 MHz, CTCSS 88.5, High, 3 s): carrier +-300 Hz, the sub-tone (fm_tx_at)."""
    with fm_kept(c):
        x = fm_tx_at(c, r, "b", 29_600_000, secs=3.0, tol_hz=300)
    r["cell"] = f"{x['off_hz']:+.0f} Hz"


@test("radio", "hackrf", "tx")
def tx_fm_2m(c, r):
    """FM TX on 2 m (VFO A 145.500 MHz, High, 2 s each): CTCSS 88.5, then DCS D023N (the word decoded from the
    recording); carrier within +-2 kHz (the BK4829's crystal, not corrected)."""
    with fm_kept(c):
        x = fm_tx_at(c, r, "a", 145_500_000, "88.5")
        fm_tx_at(c, r, "a", 145_500_000, "D023N")
    r["cell"] = f"{x['off_hz']:+.0f} Hz, CTCSS + DCS"


@test("radio", "hackrf", "tx")
def tx_fm_70cm(c, r):
    """FM TX on 70 cm (VFO B 433.500 MHz, CTCSS 88.5, High, 2 s): carrier within +-2 kHz, the sub-tone."""
    with fm_kept(c):
        x = fm_tx_at(c, r, "b", 433_500_000, "88.5")
    r["cell"] = f"{x['off_hz']:+.0f} Hz"


@test("radio", "hackrf", "tx")
def tx_fm_shift_10m(c, r):
    """FM TX through a 10 m repeater offset: VFO B 29.640 MHz with -100 kHz transmits on 29.540 MHz (the HackRF
    finds the carrier there, nothing on 29.640); 2 s at High."""
    import tempfile
    with fm_kept(c):
        c.cmd("fm b 29640000")
        c.cmd("fm b shift -100000")
        c.cmd("fm b txtone off")
        c.cmd("fm b power 2")
        c.cmd("fm b active")
        time.sleep(2.5)  # a calibration key leaves a 2 s gap
        with tempfile.TemporaryDirectory() as d:
            rec = RF.record(f"{d}/fm.iq", 29_540_000 - 250_000, 4.0)
            time.sleep(0.8)
            c.cmd("fm ptt on")
            lines = c.listen(2.0)
            c.cmd("fm ptt off")
            lines += c.listen(1.5, stop="K fm tx off")
            rec.wait(timeout=30)
            r["key"] = [x for x in lines if x.startswith("K fm")]
            r["off_hz"], _, _ = fm_demod(f"{d}/fm.iq", 250_000, 1.4, 1.0)
            import numpy as np
            raw = np.fromfile(f"{d}/fm.iq", dtype=np.int8)
            iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
            seg = iq[int(1.4 * RF.FS):int(2.4 * RF.FS)]
            sp = np.abs(np.fft.fftshift(np.fft.fft(seg))) ** 2
            fr = np.fft.fftshift(np.fft.fftfreq(len(seg), 1 / RF.FS))
            def pw(fc):
                return 10 * np.log10(np.sum(sp[np.abs(fr - fc) < 5000]) + 1e-12)
            r["db_tx"], r["db_rx"] = float(pw(250_000)), float(pw(350_000))
    assert any("29540000" in x for x in r["key"]), f"keyed where: {r['key']}"
    assert abs(r["off_hz"]) <= 300, f"carrier {r['off_hz']:+.0f} Hz off 29.540"
    assert r["db_tx"] - r["db_rx"] >= 20, f"29.540 {r['db_tx']:.0f} dB vs 29.640 {r['db_rx']:.0f} dB"


def ft8gen_shift():
    import ft8gen
    return ft8gen.SHIFT


def cw_periods(text, wpm, weight=50):
    """cwkey.c's periods for text: [(on, ms)] (letters, digits, / and spaces)"""
    code = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/", (
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--", "-.", "---",
        ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..", "-----", ".----", "..---",
        "...--", "....-", ".....", "-....", "--...", "---..", "----.", "-..-.")))
    unit = 1200 // wpm
    don = 2 * unit * weight // 100
    doff = 2 * unit - don
    out, gap, anyel = [], 0, False
    for ch in text:
        if ch == " ":
            gap = 7 if anyel else 0
            continue
        for e in code[ch]:
            if anyel:
                out.append((False, doff + (gap - 1) * unit if gap > 1 else doff))
            out.append((True, 2 * unit + don if e == "-" else don))
            anyel, gap = True, 1
        gap = 3
    out.append((False, doff))
    return out


def tx_cw(c, r, f, text):
    """CW test keyer at High into the attenuators: the HackRF's envelope has the elements of the text at the WPM
    asked (+-2 %), the key-up level well under the key-down, and the spectrum narrow (-40 dB width); the MCU's
    temperature before and after."""
    import numpy as np
    import tempfile
    wpm = 20
    want = cw_periods(text, wpm)
    total_s = sum(ms for _, ms in want) / 1000
    with changed(c, power="2"):
        try:
            c.cmd("app cw")
            time.sleep(2.0)
            c.cmd(f"hf {f} cw")
            c.cmd(f"cw wpm {wpm}")
            c.cmd("cw weight 50")
            time.sleep(1.5)
            r["temp_key"] = field(c.cmd("temp"), "temp")
            with tempfile.TemporaryDirectory() as d:
                rec = RF.record(f"{d}/cw.iq", f - 250_000, total_s + 4.0)
                time.sleep(1.0)
                c.cmd(f"cw send {text}")
                t0 = time.time()
                while "sending" in " ".join(c.cmd("cw")) and time.time() - t0 < total_s + 10:
                    time.sleep(0.3)
                r["cw"] = c.cmd("cw")
                rec.wait()
                env = RF.cw_envelope(f"{d}/cw.iq", 250_000)
                hi = np.percentile(env, 99)
                on = env > hi - 20  # the key down: within 20 dB of the top
                idx = np.flatnonzero(on)
                assert len(idx), "no carrier recorded"
                seg = on[idx[0]:idx[-1] + 1]
                edges = np.flatnonzero(np.diff(seg.astype(int))) + 1
                runs = np.diff(np.concatenate([[0], edges, [len(seg)]]))
                got = [(bool(seg[0]) if i % 2 == 0 else not seg[0], int(n)) for i, n in enumerate(runs)]
                r["elements"] = [sum(1 for o, _ in got if o), sum(1 for o, _ in want if o)]
                span = len(seg)  # WPM from the whole: first key-down to last key-up (without the last gap)
                want_span = sum(ms for _, ms in want[:-1])
                r["span_ms"] = [span, want_span]
                r["wpm"] = round(wpm * want_span / span, 2)
                keydown = env[idx[0]:idx[-1] + 1][seg]
                keyup = env[idx[0]:idx[-1] + 1][~seg]
                r["keyup_dbc"] = round(float(np.median(keyup) - np.median(keydown)), 1)
                t_on = idx[0] / 1000.0
                r["width40_hz"], r["peak_hz"] = RF.cw_width(f"{d}/cw.iq", 250_000, t_on, t_on + want_span / 1000)
            r["temp_after"] = field(c.cmd("temp"), "temp")
        finally:
            c.cmd("halt")
            c.cmd("app ft8")
    assert r["elements"][0] == r["elements"][1], f"elements {r['elements']}"
    assert abs(r["wpm"] - wpm) <= wpm * 0.02, f"WPM {r['wpm']}"
    assert r["keyup_dbc"] < -30, f"key-up only {r['keyup_dbc']} dB under key-down"
    assert r["width40_hz"] < 600, f"-40 dB width {r['width40_hz']} Hz"  # 385-500 Hz measured on 10 m
    r["cell"] = f"{r['wpm']} WPM, key-up {r['keyup_dbc']} dB"


@test("radio", "hackrf", "tx")
def tx_cw_10m(c, r):
    """CW on 10 m, 28.050 MHz (tx_cw: elements, WPM, key-up, width, MCU temperature)."""
    tx_cw(c, r, 28_050_000, "PARIS PARIS")


@test("radio", "hackrf", "tx")
def tx_cw_2m(c, r):
    """CW on 2 m, 144.050 MHz, BK4829 chip 0 (tx_cw; short: one word)."""
    tx_cw(c, r, 144_050_000, "PARIS")


@test("radio", "hackrf", "tx")
def tx_cw_70cm(c, r):
    """CW on 70 cm, 432.050 MHz, BK4829 chip 1 (tx_cw; short: one word)."""
    tx_cw(c, r, 432_050_000, "PARIS")


def tx_tune(c, r, band):
    """The tuning carrier (`tune on`, FT8 on `band`, High): the HackRF hears it at the dial + 1440 Hz (within its
    1 kHz bin; the BK4829's crystal on 2 m / 70 cm), and it stops by itself after 30 s (`K tune <ms>`, 29.5-30.5 s,
    no RF after)."""
    dial = DIALS["ft8"][band]
    f = dial + 1440
    with in_app(c, "ft8", band), changed(c, power="2", uart="1", calauto="0"):  # no calibration key after the stop
        time.sleep(2.5)  # a calibration key leaves a 2 s gap
        wait_rx(c, 40)
        r["temp_key"] = field(c.cmd("temp"), "temp")
        out = c.cmd("tune on")
        assert any("tune on" in x for x in out), f"tune refused: {out}"
        time.sleep(1.0)
        pk, fl, off, clip = RF.tone(f, lna=8, vga=8)
        r["carrier"] = {"above_floor_db": round(pk - fl, 1), "offset_hz": off, "clip": clip}
        lines = c.listen(33, stop="K tune ")
        time.sleep(0.5)
        r["after_db"] = rf_above_floor(f)
        r["temp_after"] = field(c.cmd("temp"), "temp")
    r["key"] = [x for x in lines if x.startswith("K tune")]
    held = re.search(r"K tune (\d+) ms", " ".join(r["key"]))
    assert r["carrier"]["above_floor_db"] > 30, f"no carrier: {r['carrier']}"
    assert abs(off) <= (1500 if band in ("40m", "10m") else 3000), f"carrier {off:+.0f} Hz off"
    assert held and 29500 <= int(held.group(1)) <= 30500, f"did not stop at 30 s: {r['key']}"
    assert r["after_db"] < 10, f"RF after the stop: {r['after_db']} dB"
    r["cell"] = f"{int(held.group(1)) / 1000:.1f} s"


@test("radio", "hackrf", "tx")
def tx_tune_10m(c, r):
    """Tune on 10 m (tx_tune)."""
    tx_tune(c, r, "10m")


@test("radio", "hackrf", "tx")
def tx_tune_2m(c, r):
    """Tune on 2 m (tx_tune)."""
    tx_tune(c, r, "2m")


@test("radio", "hackrf", "tx")
def tx_tune_70cm(c, r):
    """Tune on 70 cm (tx_tune)."""
    tx_tune(c, r, "70cm")


@test("radio", "hackrf", "tx")
def tx_tot(c, r):
    """TOT 30 s on 10 m at High: a CW message longer than 30 s (8 WPM) and FM with PTT held (VFO B 29.600 MHz)
    both stop by themselves at 30 s (29-31 s); the HackRF hears nothing after."""
    f = 28_050_000
    with changed(c, cwtot="30", fmtot="30", power="2", uart="1"):
        try:
            c.cmd("app cw")
            time.sleep(2.0)
            c.cmd(f"hf {f} cw")
            c.cmd("cw wpm 8")
            time.sleep(2.5)
            c.cmd("cw send " + " ".join(["PARIS"] * 10))  # 75 s at 8 WPM
            lines = c.listen(40, stop="K cw ")
            r["cw_after_db"] = rf_above_floor(f)
            r["cw_key"] = [x for x in lines if x.startswith("K cw")]
        finally:
            c.cmd("halt")
            c.cmd("cw wpm 20")
            c.cmd("app ft8")
        with fm_kept(c):
            c.cmd("fm b 29600000")
            c.cmd("fm b shift 0")
            c.cmd("fm b power 2")
            c.cmd("fm b active")
            time.sleep(2.5)
            c.cmd("fm ptt on")
            lines = c.listen(40, stop="K fm tx off")
            r["fm_after_db"] = rf_above_floor(29_600_000)
            c.cmd("fm ptt off")
            r["fm_key"] = [x for x in lines if x.startswith("K fm")]
    cw = re.search(r"K cw (\d+) ms", " ".join(r["cw_key"]))
    fm = re.search(r"K fm tx off (\d+) ms", " ".join(r["fm_key"]))
    assert cw and 29000 <= int(cw.group(1)) <= 31000, f"CW: {r['cw_key']}"
    assert fm and 29000 <= int(fm.group(1)) <= 31000, f"FM: {r['fm_key']}"
    assert r["cw_after_db"] < 10 and r["fm_after_db"] < 10, f"RF after TOT: CW {r['cw_after_db']}, FM {r['fm_after_db']}"
    r["cell"] = f"CW {int(cw.group(1)) / 1000:.1f} s, FM {int(fm.group(1)) / 1000:.1f} s"


@test("radio", "hackrf", "tx")
def tx_power(c, r):
    """Low, Medium, High (the tuning carrier, 2 s each) on 10 m and 2 m: the HackRF's level rises at each step (1 dB
    at least), High 3-20 dB over Low, never clipped."""
    res = {}
    with changed(c, uart="1") as old:
        for band in ("10m", "2m"):
            f = DIALS["ft8"][band] + 1440
            lv = {}
            with in_app(c, "ft8", band):
                for pw in ("0", "1", "2"):
                    c.cmd(f"set power {pw}")
                    time.sleep(2.5)
                    wait_rx(c, 40)  # a calibration (3 keys, 2 s off after each) ends first
                    c.cmd("tune on")
                    time.sleep(1.0)
                    pk, fl, off, clip = RF.tone(f, lna=8, vga=8)
                    c.cmd("halt")
                    lv[power_name(pw)] = {"db": round(pk, 1), "above_floor_db": round(pk - fl, 1), "clip": clip}
                c.cmd(f"set power {old['power']}")
            res[band] = lv
    r["levels"] = res
    for band, lv in res.items():
        lo, mid, hi = (lv[k]["db"] for k in ("Low", "Medium", "High"))
        assert lo + 1 <= mid and mid + 1 <= hi, f"{band}: Low {lo} Medium {mid} High {hi} dB"
        assert 3 <= hi - lo <= 20, f"{band}: High {hi - lo:.1f} dB over Low"
        assert all(x["clip"] < 0.01 for x in lv.values()), f"{band}: clipped {lv}"
    r["cell"] = ", ".join(f"{b} +{v['High']['db'] - v['Low']['db']:.0f} dB" for b, v in res.items())


def power_name(pw):
    return {"0": "Low", "1": "Medium", "2": "High"}[pw]


# FT8 and FT4 on 10 m: slot length, dial, stations per slot and their levels, decode budget (ms, checked between
# candidates: one LDPC / OSD run past it), seconds of a slot to listen to
FTX = {"ft8": {"period": 15.0, "n": 10, "levels": (12, 0, -12), "ms_max": 1300, "listen": 19},
       "ft4": {"period": 7.5, "n": 8, "levels": (12, 0, -8), "ms_max": 1100, "listen": 10}}
# the presets' dials (src/core/app.c bands, ft4_dial, wspr_dial)
DIALS = {"ft8": {"40m": 7_074_000, "10m": 28_074_000, "2m": 144_174_000, "70cm": 432_174_000},
         "ft4": {"40m": 7_047_500, "10m": 28_180_000, "2m": 144_170_000, "70cm": 432_174_000},
         "wspr": {"40m": 7_038_600, "10m": 28_124_600, "2m": 144_489_000, "70cm": 432_300_000}}


@contextlib.contextmanager
def in_app(c, mode, band):
    """`mode`'s app on `band` for the test; its band set back afterwards (each app keeps its own), FT8 back"""
    wait_rx(c)
    c.cmd("qso clear")
    c.cmd(f"app {mode}", timeout=35)
    b0 = info(c, "band")
    c.cmd(f"band {band}")
    time.sleep(1.0)
    wait_rx(c, 40)  # a band without a correction is calibrated first
    try:
        yield
    finally:
        c.cmd("halt")
        c.cmd("qso clear")
        if info(c, "app") != mode.upper():
            c.cmd(f"app {mode}", timeout=35)
        set_value(c, "band", b0)
        c.cmd("app ft8", timeout=35)


def ftx_rx(c, r, mode, band, need=None, base=None, slots=None):
    """Generated slots from the HackRF in `mode` on `band` (8 in full, 4 in quick), the decodes from the console.
    PASS: at least `need` decoded (85 %; 70 % on the BK4829: both sidebands, the file's noise twice), no false decode,
    every slot's decode within the budget, not below the baseline `base` (scaled to 8 slots, 4 decodes allowed)."""
    slots = slots or (4 if SUITE == "quick" else 8)
    need = need or (0.85 if band in ("40m", "10m") else 0.70)
    m = dict(FTX[mode], dial=DIALS[mode][band])
    r["fw"] = fw_of(c)
    out = []
    with in_app(c, mode, band), changed(c, calauto="0", timeauto="0", uart="1"):
        time.sleep(1.0)
        wait_rx(c, 40)  # entering the app calibrates a band without a correction
        for seed in range(1, slots + 1):
            path, sigs = slot_file(seed, ft4=mode == "ft4")
            sync_clock(c)
            e0 = next_slot(m["period"], (3 if mode == "ft8" else 2) + (m["period"] if seed == 1 else 0))
            time.sleep(max(0, e0 - 0.30 - time.time()))  # hackrf_transfer starts about 0.3 s late
            h = RF.play(path, m["dial"] - 100_000)
            hms = time.strftime("%H:%M:%S", time.gmtime(int(e0)))
            lines = c.listen(max(0, e0 + m["listen"] - time.time()), stop="S " + hms)
            h.wait()
            dec = [x.split(None, 5) for x in lines if x.startswith("D " + hms)]
            got = {" ".join(d[5].split()) for d in dec if len(d) > 5}
            want = {s["msg"] for s in sigs}
            s = next((x for x in lines if x.startswith("S " + hms)), None)
            per = {lv: [sum(x["msg"] in got for x in sigs if x["db"] == lv), sum(x["db"] == lv for x in sigs)]
                   for lv in m["levels"]}
            out.append({"seed": seed, "hms": hms, "hit": len(want & got), "false": sorted(got - want),
                        "ms": int(field([s], "ms")) if s else None, "per_level": per, "S": s})
            print(f"      slot {seed} {hms}: {len(want & got)}/{m['n']} " +
                  " ".join(f"{k:+d}:{v[0]}/{v[1]}" for k, v in per.items()) + f" ms {out[-1]['ms']}", flush=True)
    hit = sum(x["hit"] for x in out)
    r["slots"] = out
    r["decoded"] = f"{hit}/{m['n'] * len(out)}"
    missing = [x["hms"] for x in out if x["S"] is None]
    assert not missing, f"no slot line (S) for {missing}: the radio's clock or the slot timing is off"
    r["ms_max"] = max(x["ms"] for x in out)
    false = [f for x in out for f in x["false"]]
    assert not false, f"false decodes: {false}"
    assert hit >= need * m["n"] * len(out), f"decoded {r['decoded']}"
    assert r["ms_max"] <= m["ms_max"], f"a decode took {r['ms_max']} ms (budget {m['ms_max']})"
    r["cell"] = r["decoded"]
    if base:
        baseline_check(r, base, "hits", round(hit * 8 / len(out)), 4 * 8 // len(out))


# FT8: 10 stations a slot (+12 / 0 / -12 dB, ft8gen seeds 1..8), budget 1300 ms (rx.c rx_budget_ms). FT4: 8 stations
# (+12 / 0 / -8 dB, ft8gen ft4 seeds, checked with WSJT-X's jt9), budget 1000 ms (+ 100: one candidate past it).
@test("radio", "hackrf")
def rx_ft8_40m(c, r):
    """FT8 receive on 40 m (7.074 MHz) through the Si4732 (ftx_rx)."""
    ftx_rx(c, r, "ft8", "40m", base="rx_ft8_40m")


@test("radio", "hackrf")
def rx_ft8_10m(c, r):
    """FT8 receive on 10 m (28.074 MHz) through the Si4732 (ftx_rx); the regression baseline."""
    ftx_rx(c, r, "ft8", "10m", base="rx_ft8_10m")


@test("radio", "hackrf")
def rx_ft8_2m(c, r):
    """FT8 receive on 2 m (144.174 MHz) through the BK4829 (ftx_rx)."""
    ftx_rx(c, r, "ft8", "2m", base="rx_ft8_2m")


@test("radio", "hackrf")
def rx_ft8_70cm(c, r):
    """FT8 receive on 70 cm (432.174 MHz) through the BK4829 (ftx_rx)."""
    ftx_rx(c, r, "ft8", "70cm", base="rx_ft8_70cm")


@test("radio", "hackrf")
def rx_ft4_40m(c, r):
    """FT4 receive on 40 m (7.0475 MHz) through the Si4732 (ftx_rx)."""
    ftx_rx(c, r, "ft4", "40m", base="rx_ft4_40m")


@test("radio", "hackrf")
def rx_ft4_10m(c, r):
    """FT4 receive on 10 m (28.180 MHz) through the Si4732 (ftx_rx)."""
    ftx_rx(c, r, "ft4", "10m", base="rx_ft4_10m")


@test("radio", "hackrf")
def rx_ft4_2m(c, r):
    """FT4 receive on 2 m (144.170 MHz) through the BK4829 (ftx_rx)."""
    ftx_rx(c, r, "ft4", "2m", base="rx_ft4_2m")


@test("radio", "hackrf")
def rx_ft4_70cm(c, r):
    """FT4 receive on 70 cm (432.174 MHz) through the BK4829 (ftx_rx)."""
    ftx_rx(c, r, "ft4", "70cm", base="rx_ft4_70cm")


WSPR_PERIODS = 2


def wspr_rx(c, r, band):
    """WSPR receive on `band`: WSPR_PERIODS 2-minute periods of 6 stations (-12 to -26 dB, wsprgen seeds 1.., checked
    with WSJT-X's wsprd: 6/6) from the HackRF. PASS: at least 9 of 12 decoded, no false decode, SNR within 4 dB,
    every period decoded within 8 s; FT8 back afterwards."""
    r["fw"] = fw_of(c)
    r["skip"] = "WSPR is off (2026-12-22)"
    return
    dial = DIALS["wspr"][band]
    periods = []
    with in_app(c, "wspr", band):
        with changed(c, calauto="0", timeauto="0", uart="1"):
            for seed in range(1, WSPR_PERIODS + 1):
                path, sigs = wspr_file(seed)
                sync_clock(c)
                e0 = next_slot(120, 3)
                print(f"      period {seed}: waiting {e0 - time.time():.0f} s for "
                      f"{time.strftime('%H:%M', time.gmtime(e0))}", flush=True)
                time.sleep(max(0, e0 - 0.30 - time.time()))
                h = RF.play(path, dial - 100_000)
                hms = time.strftime("%H:%M:%S", time.gmtime(int(e0)))
                lines = c.listen(max(0, e0 + 126 - time.time()), stop="WS " + hms)
                h.wait(timeout=20)
                dec = [x.split(None, 6) for x in lines if x.startswith("W " + hms)]
                got = {" ".join(d[6].split()): int(d[2]) for d in dec if len(d) > 6}
                want = {m["msg"]: m["db"] for m in sigs}
                ws = next((x for x in lines if x.startswith("WS " + hms)), None)
                snr_err = {m: got[m] - want[m] for m in want if m in got}
                periods.append({"seed": seed, "hms": hms, "hit": len(snr_err), "false": sorted(set(got) - set(want)),
                                "snr_err": snr_err, "missed": sorted(m for m in want if m not in got),
                                "ms": int(field([ws], "ms")) if ws else None, "WS": ws})
                print(f"      period {seed} {hms}: {len(snr_err)}/6, SNR error " +
                      " ".join(f"{want[m]:+d}:{e:+d}" for m, e in snr_err.items()) + f", ms {periods[-1]['ms']}",
                      flush=True)
    back = c.cmd("app")
    hit = sum(x["hit"] for x in periods)
    r["periods"] = periods
    r["decoded"] = f"{hit}/{6 * len(periods)}"
    assert any("app FT8" in x for x in back), f"FT8 not back: {back}"
    missing = [x["hms"] for x in periods if x["WS"] is None]
    assert not missing, f"no period line (WS) for {missing}"
    r["ms_max"] = max(x["ms"] for x in periods)
    false = [f for x in periods for f in x["false"]]
    errs = [e for x in periods for e in x["snr_err"].values()]
    assert not false, f"false decodes: {false}"
    assert hit >= 0.75 * 6 * len(periods), f"decoded {r['decoded']}"
    assert all(abs(e) <= 4 for e in errs), f"SNR errors {errs}"
    assert r["ms_max"] <= 8000, f"a decode took {r['ms_max']} ms"
    r["cell"] = r["decoded"]
    baseline_check(r, f"rx_wspr_{band}", "hits", hit, 2)


@test("radio", "hackrf")
def rx_wspr_40m(c, r):
    """WSPR receive on 40 m (7.0386 MHz) through the Si4732 (wspr_rx)."""
    wspr_rx(c, r, "40m")


@test("radio", "hackrf")
def rx_wspr_10m(c, r):
    """WSPR receive on 10 m (28.1246 MHz) through the Si4732 (wspr_rx)."""
    wspr_rx(c, r, "10m")


@test("radio", "hackrf")
def rx_wspr_2m(c, r):
    """WSPR receive on 2 m (144.489 MHz) through the BK4829 (wspr_rx)."""
    wspr_rx(c, r, "2m")


@test("radio", "hackrf")
def rx_wspr_70cm(c, r):
    """WSPR receive on 70 cm (432.300 MHz) through the BK4829 (wspr_rx)."""
    wspr_rx(c, r, "70cm")


def jt9(audio, fa=12000, ft4=False):
    """WSJT-X's decoder on 15 s of audio (slot start at 0; FT4: -5): [(snr, dt, hz, text)]"""
    import tempfile
    import wave

    import numpy as np
    a = np.zeros(15 * fa)
    a[:min(len(a), len(audio))] = audio[:len(a)]
    a = (a / (np.max(np.abs(a)) + 1e-9) * 20000).astype(np.int16)
    with tempfile.TemporaryDirectory() as d:
        w = wave.open(f"{d}/s.wav", "wb")
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(fa)
        w.writeframes(a.tobytes())
        w.close()
        out = subprocess.run(["jt9", "-5" if ft4 else "-8", "-d", "3", "-a", d, "-t", d, f"{d}/s.wav"],
                             capture_output=True, text=True, timeout=60, cwd=d).stdout
    res = []
    for line in out.splitlines():
        m = re.match(r"\s*\d+\s+(-?\d+)\s+(-?[\d.]+)\s+(\d+)\s+[~+]\s+(.*?)\s*$", line)
        if m:
            res.append((int(m.group(1)), float(m.group(2)), int(m.group(3)), " ".join(m.group(4).split())))
    return res


def key_span_ms(iq_path, shift_hz, ms=5.0, within_db=15):
    """how long the carrier at shift_hz above the recording's centre was keyed: first to last block (ms) within
    within_db of the top"""
    import numpy as np
    env = RF.cw_envelope(iq_path, shift_hz, ms=ms)
    idx = np.flatnonzero(env > np.percentile(env, 99) - within_db)
    return int((idx[-1] - idx[0] + 1) * ms) if len(idx) else 0


FTX_KEY_MS = {"ft8": (12000, 15000), "ft4": (4000, 7000)}  # the key: about 12.6 / 4.5 s, the limits 15 / 7 s


def ftx_tx(c, r, mode, band, hz_tol=25):
    """The radio calls CQ once at High on `band` into the attenuators; the HackRF records the slot and WSJT-X's jt9
    decodes it: our message at our TX frequency (hz_tol), DT within +-0.5 s, the key within its limit. FT8 also: the
    lines within +-50 kHz. Returns the measurement."""
    import tempfile
    ft4 = mode == "ft4"
    m = dict(FTX[mode], dial=DIALS[mode][band])
    hz = 1500
    r["fw"] = fw_of(c)
    with in_app(c, mode, band), changed(c, calauto="0", timeauto="0", txhz=str(hz), cqslot="1st", power="2") as old:
        out = " ".join(c.cmd("app"))
        assert f"app {mode.upper()} " in out, f"app: {out!r}"
        sync_clock(c)
        e0 = next_slot(2 * m["period"], 4 if not ft4 else 3)  # the next even (1st) slot
        time.sleep(max(0, e0 - (3 if not ft4 else 2.5) - time.time()))
        r["temp_key"] = field(c.cmd("temp"), "temp")
        c.cmd("qso cq")
        c.cmd("qso tx on")
        with tempfile.TemporaryDirectory() as d:
            time.sleep(max(0, e0 - 1.0 - time.time()))
            rec = RF.record(f"{d}/tx.iq", m["dial"] - 250_000, m["period"] + 1.0)
            c.listen(max(0, e0 + m["period"] - 1.5 + (0.2 if ft4 else 0) - time.time()))
            c.cmd("halt")
            c.cmd("qso clear")
            rec.wait()
            skip = max(0.0, (e0 - rec.t0) - 0.30)  # the first sample about 0.3 s after the start
            x = {"decoded": jt9(RF.usb_audio(f"{d}/tx.iq", 250_000, skip_s=skip), ft4=ft4),
                 "key_ms": key_span_ms(f"{d}/tx.iq", 250_000 + hz)}
            if not ft4:
                spur, floor = RF.spurs(f"{d}/tx.iq", 250_000, hz, skip_s=skip + 1.0, secs=10.0)
                x.update(spur_dbc=round(spur, 1), floor_dbc=round(floor, 1), lines=getattr(RF.spurs, "lines", []))
    r["High"] = x
    want = f"CQ {old.get('call', '')} {old.get('grid', '')}"
    hit = [d for d in x["decoded"] if d[3] == want]
    assert hit, f"{want!r} not decoded: {x['decoded']}"
    x["snr"], x["dt"], x["hz"], _ = hit[0]
    assert abs(x["hz"] - hz) <= hz_tol, f"at {x['hz']} Hz, sent at {hz}"
    assert abs(x["dt"]) <= 0.5, f"DT {x['dt']} s"
    lo, hi = FTX_KEY_MS[mode]
    assert lo <= x["key_ms"] <= hi, f"keyed {x['key_ms']} ms (want {lo}-{hi})"
    r["cell"] = f"{x['hz'] - hz:+d} Hz, DT {x['dt']:+.1f}"
    return x


# CQ at High, decoded by jt9: the HackRF's reference is off by up to about 2 ppm (50 Hz at 28 MHz), the BK4829's
# crystal about +10 Hz on 2 m and +45 Hz on 70 cm (inside jt9's search): +-25 Hz on 10 m, +-150 Hz above.
@test("radio", "hackrf", "tx")
def tx_ft8_10m(c, r):
    """FT8 CQ on 10 m at High (ftx_tx). Lines within 50 kHz (first measured 2026-12-20, 0.9.6): at High +41 / -38
    kHz, -40 to -45 dBc (the radio's own). So: a gross limit of -35 dBc, and held to the baseline (6 dB)."""
    x = ftx_tx(c, r, "ft8", "10m")
    assert x["spur_dbc"] < -35, f"a line {x['spur_dbc']} dB under the signal within 50 kHz ({x['lines']})"
    baseline_check(r, "tx_ft8_10m", "high_spur_margin", -x["spur_dbc"], 6)


@test("radio", "hackrf", "tx")
def tx_ft8_2m(c, r):
    """FT8 CQ on 2 m (144.174 MHz) at High (ftx_tx)."""
    ftx_tx(c, r, "ft8", "2m", hz_tol=150)


@test("radio", "hackrf", "tx")
def tx_ft8_70cm(c, r):
    """FT8 CQ on 70 cm (432.174 MHz) at High (ftx_tx)."""
    ftx_tx(c, r, "ft8", "70cm", hz_tol=150)


@test("radio", "hackrf", "tx")
def tx_ft4_10m(c, r):
    """FT4 CQ on 10 m (28.180 MHz) at High (ftx_tx)."""
    ftx_tx(c, r, "ft4", "10m")


@test("radio", "hackrf", "tx")
def tx_ft4_2m(c, r):
    """FT4 CQ on 2 m (144.170 MHz) at High (ftx_tx)."""
    ftx_tx(c, r, "ft4", "2m", hz_tol=150)


@test("radio", "hackrf", "tx")
def tx_ft4_70cm(c, r):
    """FT4 CQ on 70 cm (432.174 MHz) at High (ftx_tx)."""
    ftx_tx(c, r, "ft4", "70cm", hz_tol=150)


@test("radio", "hackrf", "tx")
def tx_qso_10m(c, r):
    """A whole QSO with the HackRF as the other station: the radio calls CQ (10 m, High, into the attenuators), the
    HackRF answers in the odd slots with prepared messages (locator, R-report, 73), the sequencer runs by itself.
    PASS: the radio sends CQ, the report, RR73 in turn, ends the QSO and logs it (log and ADIF right, mode FT8).
    The test QSO is deleted from the log afterwards."""
    wait_rx(c)
    dx, dx_grid = "DL1ABC", "JO62"
    c.cmd("qso clear")
    c.cmd("band 10m")
    n0 = int(field(c.cmd("log", timeout=10, raw=True), "log") or 0)
    seq, ok_log, n1 = [], False, None
    with changed(c, calauto="0", timeauto="0", txhz="1500", cqslot="1st", autoseq="1", autocq="0",
                 power="2") as old:
        me, grid = old.get("call", ""), old.get("grid", "")
        files = [reply_file(f"qso_{me}_{i}", m) for i, m in
                 enumerate((f"{me} {dx} {dx_grid}", f"{me} {dx} R-07", f"{me} {dx} 73"))]
        try:
            sync_clock(c)
            e0 = next_slot(30, 4)
            time.sleep(max(0, e0 - 3 - time.time()))
            c.cmd("qso cq")
            c.cmd("qso tx on")
            for k in range(6):
                e = e0 + 15 * k
                if k % 2 == 0:  # the radio's slot: what it sends
                    time.sleep(max(0, e + 7 - time.time()))
                    q = c.cmd("qso")
                    step = int(field(q, "step") or 0)
                    tx = field(q, "tx") or "0"
                    text = next((x[4:] for x in q if x.startswith(f"tx{step} ")), "")
                    seq.append({"slot": k, "tx_on": tx == "1", "step": step, "text": text})
                    print(f"      slot {k}: radio step {step} tx {tx}: {text}", flush=True)
                else:  # the HackRF's slot
                    time.sleep(max(0, e - 0.30 - time.time()))
                    h = RF.play(files[k // 2], DIAL - 100_000)
                    c.listen(max(0, e + 14 - time.time()))
                    h.wait()
            time.sleep(max(0, e0 + 15 * 6 + 3 - time.time()))  # the 73's decode
            r["end"] = c.cmd("qso")[:2]
        finally:
            c.cmd("halt")
            c.cmd("qso clear")
            lg = c.cmd("log", timeout=10, raw=True)
            n1 = int(field(lg, "log") or 0)
            last = ([x for x in lg if x.startswith("Q ")][-1:] or [""])[0]
            r["log_last"] = last
            if n1 == n0 + 1 and f" {dx} " in last:  # ours: read its ADIF, then delete it
                ok_log = True
                adif = " ".join(c.cmd("log adif", timeout=15, raw=True))
                rec = next((x for x in re.split(r"<EOR>", adif, flags=re.I) if re.search(rf"<CALL:\d+>{dx}\b", x)),
                           "")
                r["adif"] = rec.strip()
                c.cmd(f"log del {last.split()[1]}", timeout=10)
    r["sent"] = seq
    want = [f"CQ {me} {grid}", f"{dx} {me} ", f"{dx} {me} RR73"]
    got = [x["text"] for x in seq]
    assert all(x["tx_on"] for x in seq), f"TX went off: {seq}"
    assert len(got) == 3 and got[0] == want[0] and got[1].startswith(want[1]) and \
        got[1][len(want[1]):][:1] in "+-" and got[2] == want[2], f"sent {got}, want {want}"
    assert "done 1" in " ".join(r["end"]), f"the QSO did not end: {r['end']}"
    assert ok_log, f"not logged: {n0} -> {n1}, last {r['log_last']}"
    need = {"CALL": dx, "GRIDSQUARE": dx_grid, "MODE": "FT8", "BAND": "10m"}
    r["adif_fields"] = {t: (re.search(rf"<{t}:\d+>(\S+)", r["adif"], re.I) or [None, None])[1]
                        for t in ("CALL", "GRIDSQUARE", "MODE", "BAND", "RST_SENT", "RST_RCVD", "QSO_DATE", "TIME_ON")}
    wrong = {t: r["adif_fields"][t] for t in r["adif_fields"]
             if r["adif_fields"][t] is None or (t in need and r["adif_fields"][t].upper() != need[t].upper())}
    assert not wrong, f"ADIF fields missing or wrong: {wrong} ({r['adif']})"


# ---- restarts and flashing ----
# settings the test changes (key, test value): numbers as `get` prints them
PERSIST = [("txhz", "1234"), ("tot", "10"), ("pick", "2"), ("drift", "1"), ("autocq", "1"), ("cqslot", "2"),
           ("region", "2"), ("signal", "1")]


def restart(c, how):
    """`reboot`, or flashing a file (tools/flash.py, which restarts it itself); back when it receives"""
    if how == "reboot":
        try:
            c.cmd("reboot", timeout=2)
        except ConsoleError:
            pass
    else:
        if not hasattr(c, "port"):  # --dry
            return
        c.p.close()
        out = subprocess.run([sys.executable, str(FLASH), c.port, str(how)], capture_output=True, text=True,
                             timeout=180)
        assert out.returncode == 0, f"flash {how}: {out.stdout[-300:]} {out.stderr[-300:]}"
    time.sleep(12)
    c.reopen()
    t_end = time.time() + 40
    while True:
        try:
            if any(x.startswith("radio rx") for x in c.cmd("info")):
                return
        except ConsoleError:
            pass
        assert time.time() < t_end, "the radio did not come back"
        time.sleep(1)


def persist_check(c, r, how):
    old = settings(c)
    keys = [(k, v) for k, v in PERSIST if k in old]  # an older version may lack some (0.9.5: region)
    r["not_in_old"] = [k for k, _ in PERSIST if k not in old]
    try:
        for k, v in keys:
            c.cmd(f"set {k} {v}")
        c.cmd("save")
        restart(c, how)
        got = settings(c)
        r["after"] = {k: got.get(k) for k, _ in PERSIST}
        r["kept"] = {k: got.get(k) == old.get(k) for k in ("call", "grid", "band", "power", "log")}
    finally:
        for k, _ in keys:
            c.cmd(f"set {k} {old[k]}")
        c.cmd("save")
    if r["not_in_old"]:
        r["new_keys"] = {k: r["after"].get(k) for k in r["not_in_old"]}
        assert r["new_keys"].get("region", "1") == "1", f"a new key not at its default: {r['new_keys']}"
    bad = {k: (v, r["after"][k]) for k, v in keys if r["after"][k] != v}
    assert not bad, f"settings not kept (want, got): {bad}"
    assert all(r["kept"].values()), f"changed by the restart: {r['kept']}"


@test("radio")
def boot_home(c, r):
    """After a restart nothing runs: Home, no app, no calibration, no decoding (no slot lines), the speaker path
    si-am; `app ft8` starts FT8 and it decodes within 40 s."""
    restart(c, "reboot")
    r["info"] = {k: info(c, k) for k in ("app", "screen", "path")}
    heard = c.listen(20)
    r["cal_lines"] = [x for x in heard if x.startswith("C ")]
    r["slot_lines"] = [x for x in heard if x.startswith("S ")]
    assert r["info"] == {"app": "-", "screen": "home", "path": "si-am"}, f"after a start: {r['info']}"
    assert not r["cal_lines"] and not r["slot_lines"], f"FT8 ran at start: {(r['cal_lines'] + r['slot_lines'])[:4]}"
    last = rx_last_slot(c)
    c.cmd("app ft8", timeout=35)
    r["ft8_s"] = ft8_decodes_again(c, last, secs=60)  # a calibration first (the band has none yet): about 8 s
    assert r["ft8_s"] is not None, "FT8 did not decode after app ft8"


def hf_state(c):
    """the HF receiver / CW app's tuning (`hf`): (Hz, mode)"""
    m = re.search(r"hf \w+ (\d+) (\w+)", " ".join(c.cmd("hf")))
    return (int(m.group(1)), m.group(2).lower()) if m else None


def settled_band(c, secs=20):
    """`info band` once it holds for 2 s: an app opened takes its band back only when the radio is free (after a
    calibration, a slot)."""
    t_end = time.time() + secs
    b = info(c, "band")
    while time.time() < t_end:
        time.sleep(2)
        n = info(c, "band")
        if n == b:
            return b
        b = n
    return b


@test("radio")
def app_state(c, r):
    """Each app comes back as it was left: the HF receiver's frequency and mode, the CW app's frequency, FT4's band
    (FT8 keeps its own), after switching apps and after a restart (saved 5 s after the change). The old state is set
    back afterwards."""
    c.cmd("app hf", timeout=35)
    hf0 = hf_state(c)
    c.cmd("app cw", timeout=35)
    cw0 = hf_state(c)
    c.cmd("app ft4", timeout=35)
    ft4_0 = info(c, "band")
    c.cmd("app ft8", timeout=35)
    ft8_0 = settled_band(c)
    want = {"hf": (14205500, "usb"), "cw": (28023000, "cw"), "ft4": "2"}
    try:
        c.cmd("app hf", timeout=35)
        c.cmd("hf 14205500 usb")
        c.cmd("app cw", timeout=35)
        c.cmd("hf 28023000 cw")
        c.cmd("app ft4", timeout=35)
        c.cmd("band 12m", timeout=35)  # taken after FT4's start calibration
        time.sleep(7)  # saved 5 s after the last change
        got = {}
        for how in ("switch", "restart"):
            if how == "restart":
                restart(c, "reboot")
            c.cmd("app ft8", timeout=35)
            g = {"ft8": settled_band(c)}
            c.cmd("app hf", timeout=35)
            g["hf"] = hf_state(c)
            c.cmd("app cw", timeout=35)
            g["cw"] = hf_state(c)
            c.cmd("app ft4", timeout=35)
            t_end = time.time() + 20  # the band is taken when the radio is free (a calibration after a restart)
            while time.time() < t_end and info(c, "band") != want["ft4"]:
                time.sleep(1)
            g["ft4"] = info(c, "band")
            got[how] = g
        r["got"] = got
    finally:
        c.cmd("app hf", timeout=35)
        c.cmd(f"hf {hf0[0]} {hf0[1]}")
        c.cmd("app cw", timeout=35)
        c.cmd(f"hf {cw0[0]} cw")
        c.cmd("app ft4", timeout=35)
        set_value(c, "band", ft4_0)
        c.cmd("app ft8", timeout=35)
        time.sleep(7)
    for how, g in got.items():
        assert g["ft8"] == ft8_0, f"{how}: FT8's band {g['ft8']}, was {ft8_0}"
        bad = {k: (g[k], v) for k, v in want.items() if g[k] != v}
        assert not bad, f"{how}: not as left (got, want): {bad}"


@test("radio")
def settings_persist(c, r):
    """Settings saved, the radio restarted (`reboot`): every one back as set; call, locator, band, power and the log
    count untouched. The old values are set back afterwards."""
    persist_check(c, r, "reboot")


@test("radio")
def memtool_cycle(c, r):
    """The memory tool from build/ flashed: it sets 96 KB (restarting once), answers `get` and `ram` (read from EOPB0:
    96 KB); PocketFox from build/ flashed again: 224 KB (`usd`), every setting and the log as before."""
    if not hasattr(c, "port"):  # --dry
        r["skip"] = "flashing: radio only"
        return
    fw = FW.with_suffix(".bin")
    assert MEMTOOL.exists() and fw.exists(), f"build both images first: {MEMTOOL.name}, {fw.name}"
    old = settings(c)
    c.p.close()
    out = subprocess.run([sys.executable, str(FLASH), c.port, str(MEMTOOL)], capture_output=True, text=True,
                         timeout=180)
    assert out.returncode == 0, f"flash the memory tool: {out.stdout[-300:]} {out.stderr[-300:]}"
    time.sleep(8)  # 96 KB written, a restart
    c.reopen()
    r["tool_get"] = c.cmd("get")
    r["tool_ram"] = c.cmd("ram")
    try:
        assert any("PocketFox memory tool" in x for x in r["tool_get"]), f"memory tool get: {r['tool_get']}"
        assert any(x.startswith("ram 96 KB") for x in r["tool_ram"]), f"memory tool ram: {r['tool_ram']}"
    finally:
        restart(c, fw)  # PocketFox back whatever happened (it sets 224 KB at its start)
    r["usd"] = [x for x in c.cmd("usd") if "ram" in x]
    assert any("ram 224 KB" in x for x in r["usd"]), f"after PocketFox: {r['usd']}"
    new = settings(c)
    changed_keys = {k: (old.get(k), new.get(k)) for k in set(old) | set(new) if k not in ("fw", "clock") and
                    old.get(k) != new.get(k)}
    assert not changed_keys, f"settings changed (before, after): {changed_keys}"
    r["cell"] = "96 KB, back to 224 KB"


def fw_version_of_build():
    """the firmware version in build/'s image, as `info` prints it after "fw " (from the .bin: the .btf is coded)"""
    b = FW.with_suffix(".bin")
    m = re.search(rb"\x00(\d+\.\d+\.\d+(?:-rc\d+)?-[0-9a-f]{7,}(?:-dirty)?)\x00", b.read_bytes()) if b.exists() else None
    return f"PocketFox-RT950Pro {m.group(1).decode()}" if m else None


# ---- research: the VHF / UHF transmit spectrum (the gate for 2 m / 70 cm TX, AGENTS.md hardware safety) ----

def vu_line(iq, f_off, span=20_000):
    """(peak dBFS within +-span of f_off from the capture's centre, its offset Hz) in 1 kHz bins"""
    import numpy as np
    fs, nfft = RF.FS, 2000
    m = len(iq) // nfft
    w = np.hanning(nfft)
    p = np.mean(np.abs(np.fft.fftshift(np.fft.fft(iq[:m * nfft].reshape(m, nfft) * w, axis=1), axes=1)) ** 2, axis=0)
    db = 10 * np.log10(p / (nfft * np.sum(w ** 2)) + 1e-20)
    f = (np.arange(nfft) - nfft // 2) * fs / nfft
    sel = np.abs(f - f_off) <= span
    i = np.argmax(np.where(sel, db, -999))
    return float(db[i]), float(f[i] - f_off), db, f


@test("radio", "hackrf", "tx", "research")
def vu_tx_spectrum(c, r):
    """FM carrier (no tone, narrow, no microphone) on 145.500 and 433.500 MHz into the attenuators, about 1.5 s
    per key: the HackRF measures the carrier, the strongest line within -1.25..+0.75 MHz of it (dBc) and the 2nd and
    3rd harmonics (dBc; captured with 20 dB more HackRF gain, taken off by its nominal step: +-3 dB). Low, then
    High (short keys). PASS: harmonics <= -40 dBc and nearby lines <= -35 dBc, the gate the 10 m FT8 test uses (the
    same +-40 kHz lines at about -40 dBc show there). A bench gate, not a type approval."""
    import numpy as np
    G0, G1 = dict(lna=8, vga=8), dict(lna=24, vga=12)  # +16 + 4 dB
    gain = 20.0
    res = {}

    def keyed(hz, **g):
        c.cmd("fm ptt on")
        try:
            time.sleep(0.4)
            return RF.capture(hz, 0.5, **g)
        finally:
            c.cmd("fm ptt off")
            time.sleep(0.3)

    with fm_kept(c):
        time.sleep(2.5)  # a calibration key (the runner's check) leaves a 2 s gap
        for v, band, f in (("a", "2m", 145_500_000), ("b", "70cm", 433_500_000)):
            c.cmd(f"fm {v} {f}")
            c.cmd(f"fm {v} shift 0")
            c.cmd(f"fm {v} txtone off")
            c.cmd(f"fm {v} narrow")
            c.cmd(f"fm {v} active")
            for power, pname in (("0", "Low"), ("2", "High")):
                c.cmd(f"fm {v} power {power}")
                x = {"temp_before": field(c.cmd("temp"), "temp")}
                iq = keyed(f, **G0)
                x["clip"] = round(float(np.mean((np.abs(iq.real) > 0.99) | (np.abs(iq.imag) > 0.99))), 4)
                pk, off, db, fr = vu_line(iq, RF.OFFSET)
                x["carrier_dbfs"], x["carrier_off_hz"] = round(pk, 1), round(off)
                # the HackRF's own lines sit on a 250 kHz grid from its centre (steady in dBFS whatever the carrier)
                grid = np.abs(fr - 250_000 * np.round(fr / 250_000)) > 3_000
                near = (np.abs(fr - RF.OFFSET) > 25_000) & grid & (np.abs(fr) < 0.95 * RF.FS / 2)
                i = np.argmax(np.where(near, db, -999))
                x["near_dbc"], x["near_at_khz"] = round(float(db[i] - pk), 1), round(float(fr[i] - RF.OFFSET) / 1e3, 1)
                x["floor_dbc"] = round(float(np.median(db[near]) - pk), 1)
                lines = []  # the strongest lines 5 kHz apart: (kHz from the carrier, dBc)
                for j in np.argsort(np.where(near, db, -999))[::-1]:
                    k = round(float(fr[j] - RF.OFFSET) / 1e3, 1)
                    if all(abs(k - q) > 5 for q, _ in lines):
                        lines.append((k, round(float(db[j] - pk), 1)))
                    if len(lines) == 6:
                        break
                x["lines"] = lines
                x["fm"] = [w for w in c.cmd("fm") if " tx " in w or "err" in w]
                for n in (2, 3):
                    h, hoff, hdb, hfr = vu_line(keyed(n * f, **G1), RF.OFFSET, span=50_000)
                    x[f"h{n}_dbc"] = round(h - gain - pk, 1)
                    x[f"h{n}_floor_dbc"] = round(float(np.median(hdb)) - gain - pk, 1)
                x["temp_after"] = field(c.cmd("temp"), "temp")
                res[f"{band} {pname}"] = x
                print(f"  {band} {pname}: {x}", flush=True)
                time.sleep(1.0)
    r["runs"] = res
    for k, x in res.items():
        assert x["clip"] < 0.001, f"{k}: the HackRF clips ({x['clip']}): more attenuation"
        assert abs(x["carrier_off_hz"]) <= 2000, f"{k}: carrier {x['carrier_off_hz']:+} Hz off"
        for n in (2, 3):
            assert x[f"h{n}_dbc"] <= -40, f"{k}: harmonic {n} at {x[f'h{n}_dbc']} dBc"
        assert x["near_dbc"] <= -35, f"{k}: a line at {x['near_at_khz']} kHz, {x['near_dbc']} dBc"


# ---- research (the Si4732 kHz grid: coarse calibration decided 2026-12-20, kept for measurements only) ----

@test("radio", "hackrf", "research")
def si_smooth(c, r):
    """Smooth SSB tuning of the Si4732 (console `siv`): the HackRF sends a carrier at FC; the dial steps 100 Hz from a
    BFO near the window edge (16 kHz) across one kHz move. Inside the window dial + tone must stay the same (no jump)
    and the tone level must not drop at a large BFO; the jump at the kHz move is the chip's own grid
    (agent-docs/si4732-khz-grid.md), reported, not judged. RIT 200 Hz must lower the tone by 200 Hz."""
    fc = 28_090_000
    wait_rx(c)
    with changed(c, calauto="0"):
        hk = RF.carrier(fc)
        try:
            time.sleep(1.0)
            c.cmd(f"siv {fc - 18000}")  # the chip's kHz 18 kHz below: the BFO meets its window edge in the sweep
            rows = []
            for dial in range(fc - 2600, fc - 400 + 1, 100):
                out = " ".join(c.cmd(f"siv {dial}"))
                time.sleep(0.3)
                hz, _, pk = tone_hz(c, lo=200, hi=2900)
                rows.append((dial, hz, "tune" in out, int(field([out], "bfo") or 0), pk))
            c.cmd(f"siv {fc - 1500}")
            time.sleep(0.3)
            t0 = tone_hz(c, lo=200, hi=2900)[0]
            c.cmd(f"siv {fc - 1500} 200")
            time.sleep(0.3)
            r["rit_200_hz"] = round(tone_hz(c, lo=200, hi=2900)[0] - t0, 1)
        finally:
            hk.stop()
            c.cmd("band 10m")
    r["sweep"] = [f"{d} tone {t:.1f} bfo {b} pk {p:.1f}{' tune' if f else ''}" for d, t, f, b, p in rows]
    r["kHz_moves"] = sum(f for _, _, f, _, _ in rows)
    sums = [d + t for d, t, _, _, _ in rows]
    segs, cur = [], [sums[0]]
    for (d, t, f, _, _), sm in zip(rows[1:], sums[1:]):
        if f:
            segs.append(cur)
            cur = []
        cur.append(sm)
    segs.append(cur)
    r["spread_in_window_hz"] = round(max(max(x) - min(x) for x in segs), 1)
    r["jumps_at_moves_hz"] = [round(sum(b) / len(b) - sum(a) / len(a), 1) for a, b in zip(segs, segs[1:])]
    big = [p for _, _, _, b, p in rows if abs(b) > 12000]
    small = [p for _, _, _, b, p in rows if abs(b) < 4000]
    b = round(sum(big) / len(big), 1) if big else None
    sm = round(sum(small) / len(small), 1) if small else None
    r["pk_db_big_vs_small_bfo"] = [b, sm]
    assert r["kHz_moves"] >= 1, "the sweep never moved the kHz: the test did not cross the window edge"
    assert r["spread_in_window_hz"] < 6, f"inside the BFO window dial + tone moved {r['spread_in_window_hz']} Hz"
    assert abs(r["rit_200_hz"] + 200) < 6, f"RIT 200 Hz moved the tone {r['rit_200_hz']} Hz"
    assert b is None or sm is None or b > sm - 3, f"the tone is weaker at a large BFO: {b} vs {sm} dB"


@test("radio", "hackrf", "tx", "research")
def si_grid(c, r):
    """The Si4732's per-kHz error on the 28 kHz grid (`sigrid`): calibrate 10 m, learn the grid points 28.0-28.2 MHz
    with calibration keys (BK4829 into the attenuators), then at each grid boundary hear one HackRF carrier through
    the kHz on either side (hysteresis zone): the difference is the jump a tuning knob would hear there. Without
    the table (cleared) it is the chip's grid; with it, the median under 10 Hz and none over 80 Hz."""
    wait_rx(c)
    g = 28
    with changed(c, calauto="0"):
        c.cmd("band 10m")
        corr = int(info(c, "si_corr") or 51000)

        def jump(k1):
            """carrier 14.5 kHz above grid point k1 (13.5 below k1 + 28): tone via k1 minus tone via k1 + 28"""
            dial = round((k1 * 1000 + 14500) / (1 - corr / 1e9))
            hk = RF.carrier(dial + 1500)
            try:
                time.sleep(0.6)
                tones = []
                for k in (k1, k1 + g):
                    c.cmd(f"siv {round(k * 1000 / (1 - corr / 1e9))}")  # onto grid point k (BFO ~0)
                    out = " ".join(c.cmd(f"siv {dial}"))
                    assert f"khz {k} " in out, out
                    time.sleep(0.3)
                    tones.append(tone_hz(c, lo=200, hi=2900)[0])
            finally:
                hk.stop()
            return round(tones[0] - tones[1], 1)

        try:
            c.cmd("cal now", timeout=15)
            time.sleep(9)
            pts = list(range(28000, 28200 + 1, g))
            c.cmd("sigrid clear")
            r["jumps_without_hz"] = {k: jump(k) for k in pts[:-1]}
            learned = c.cmd(f"sigrid {pts[0]} {pts[-1]}", timeout=12 * len(pts) + 10)
            r["grid"] = [x for x in learned if x.startswith("grid")]
            assert not any("failed" in x for x in r["grid"]), r["grid"]
            r["jumps_with_hz"] = {k: jump(k) for k in pts[:-1]}
        finally:
            c.cmd("band 10m")
    v = sorted(abs(x) for x in r["jumps_with_hz"].values())
    r["worst_with_hz"], r["median_with_hz"] = v[-1], v[len(v) // 2]
    # learned with the BK4829 key the Si4732 hears by leakage: about 50 Hz off at some grid points (agent-docs)
    assert v[len(v) // 2] < 10 and v[-1] < 80, f"jumps left with the table: {v}"


# ---- the matrix (tests/hil/MATRIX.md): what runs in quick and full, and the report's tables ----
# A cell: (suite, tests[, why none]) with suite "Q" (quick and full) or "F" (full only); "-": nothing applies; no
# tests: the report says "no test yet".
RX_COLS = ("FT8", "FT4", "CW", "SSB / AM", "FM")  # WSPR: the app is off (2026-12-22), its tests skip
TX_COLS = ("FT8", "FT4", "CW", "FM", "Tune")
RX_ROWS = [
    ("40 m (RX only, Si4732)", [("F", ["rx_ft8_40m"]), ("F", ["rx_ft4_40m"]), ("F", ["rx_cw_40m"]), ("F", ["rx_hf_40m"]), "-"]),
    ("10 m (Si4732)", [("Q", ["rx_ft8_10m"]), ("F", ["rx_ft4_10m"]),
                       ("Q", ["rx_cw_10m", "rx_cw_decode_10m"]), ("F", ["rx_hf_10m", "hf_cw_keys"]), ("Q", ["rx_fm_10m", "rx_fm_dual_10m"])]),
    ("2 m (BK4829)", [("Q", ["rx_ft8_2m"]), ("F", ["rx_ft4_2m"]), ("Q", ["rx_cw_2m"]), "-",
                      ("Q", ["rx_fm_2m"])]),
    ("70 cm (BK4829)", [("F", ["rx_ft8_70cm"]), ("F", ["rx_ft4_70cm"]),
                        ("F", ["rx_cw_70cm"]), "-", ("F", ["rx_fm_70cm"])]),
]
TX_ROWS = [
    ("10 m", [("Q", ["tx_ft8_10m"]), ("F", ["tx_ft4_10m"]), ("Q", ["tx_cw_10m"]),
              ("F", ["tx_fm_10m", "tx_fm_shift_10m"]), ("Q", ["tx_tune_10m"])]),
    ("2 m", [("Q", ["tx_ft8_2m"]), ("F", ["tx_ft4_2m"]), ("Q", ["tx_cw_2m"]),
             ("Q", ["tx_fm_2m"]), ("Q", ["tx_tune_2m"])]),
    ("70 cm", [("F", ["tx_ft8_70cm"]), ("F", ["tx_ft4_70cm"]), ("F", ["tx_cw_70cm"]),
               ("F", ["tx_fm_70cm"]), ("F", ["tx_tune_70cm"])]),
]
RX_MORE = [("First slot after our TX (10 m)", ("F", [])), ("Strong next to weak (10 m)", ("F", [])),
           ("WSPR, 40 m / 10 m / 2 m / 70 cm (the app is off: skipped)",
            ("F", ["rx_wspr_40m", "rx_wspr_10m", "rx_wspr_2m", "rx_wspr_70cm"]))]
TX_SAFETY = [("TX lock", ("Q", ["tx_lock_rf"])), ("Band lock", ("Q", ["band_lock"])), ("TX stop", ("Q", ["tx_stop"])),
             ("TOT", ("F", ["tx_tot"])), ("Power", ("F", ["tx_power"])), ("QSO", ("F", ["tx_qso_10m"]))]
SYSTEM = [("Version", ("Q", ["version"])), ("MCU temperature", ("Q", ["temp_sensor"])), ("Keys", ("Q", ["keys_idle"])),
          ("Start", ("Q", ["boot_home"])), ("Home and screens", ("Q", ["home_nav", "ui_screens"])),
          ("Quick menu", ("Q", ["quick_menu"])), ("FM keys", ("Q", ["fm_keys"])), ("Apps", ("Q", ["app_switch", "app_state"])),
          ("Settings", ("Q", ["settings_persist", "custom_freqs", "region", "fm_mem", "new_settings"])),
          ("QSO log", ("Q", ["log_add", "workbench_cmds"])), ("Update", ("F", [])), ("Memory tool", ("F", ["memtool_cycle"]))]


def matrix_cells():
    """every cell in the order the tests run: System, RX, TX, TX safety"""
    for _, cell in SYSTEM:
        yield cell
    for _, row in RX_ROWS:
        yield from row
    for _, cell in RX_MORE:
        yield cell
    for _, row in TX_ROWS:
        yield from row
    for _, cell in TX_SAFETY:
        yield cell


def suite_tests(suite):
    """the tests of a suite, in run order, each once"""
    out = []
    for cell in matrix_cells():
        if cell != "-" and (suite == "full" or cell[0] == "Q"):
            out += [n for n in cell[1] if n not in out]
    return out


def cell_text(cell, res, suite):
    """a report cell from the results of its tests"""
    if cell == "-":
        return "-"
    if not cell[1]:
        return "no test yet"
    rs = [res.get(n) for n in cell[1]]
    if any(x is None for x in rs):
        return "not run (full)" if suite == "quick" and cell[0] == "F" else "not run"
    why = lambda x: (x.get("why", "") or "")[:70].replace("|", "/")  # noqa: E731
    for k in ("ERROR", "FAIL", "TODO", "SKIP"):
        bad = [x for x in rs if x["result"] == k]
        if bad:
            return f"{k} " + "; ".join(f"{x['test']}: {why(x)}" if len(rs) > 1 else why(x) for x in bad)
    return ("PASS " + "; ".join(str(x["cell"]) for x in rs if x.get("cell"))).strip()


def report_tables(res, suite):
    def table(head, rows):
        return (f"| {' | '.join(head)} |\n|{'---|' * len(head)}\n" +
                "".join(f"| {name} | {' | '.join(cell_text(cl, res, suite) for cl in cells)} |\n" for name, cells in rows))

    def lst(head, rows):
        return table(head, [(name, [cell]) for name, cell in rows])
    return ("## RX: the HackRF transmits, the radio receives\n\n" + table(("Band",) + RX_COLS, RX_ROWS) + "\n" +
            lst(("More receive tests", "Result"), RX_MORE) +
            "\n## TX: the radio transmits at High into the attenuators, the HackRF listens\n\n" +
            table(("Band",) + TX_COLS, TX_ROWS) + "\n" + lst(("TX safety", "Result"), TX_SAFETY) +
            "\n## System\n\n" + lst(("Test", "Result"), SYSTEM))


# settings that change by themselves (the clock, GPS, the log count is the QSO test's own check)
VOLATILE = {"fw", "clock", "grid", "modeband", "bandname"}  # bandname follows band


# ---- runner ----

def prep(c):
    """the state every test starts from: TX off, FT8 running, Home"""
    c.cmd("halt")
    if "unset" in " ".join(x for x in c.cmd("info") if x.startswith("utc ")):
        sync_clock(c)  # after a restart: a clock set mid-slot loses that slot
    if info(c, "app") != "FT8":
        c.cmd("app ft8", timeout=35)
    c.cmd("app home")


def settings_guard(c, before):
    """the settings a test left changed: set back; {key: (before, left)}"""
    after = settings(c)
    left = {k: (v, after.get(k)) for k, v in before.items() if k not in VOLATILE and after.get(k) != v}
    for k, (v, _) in left.items():
        set_value(c, k, v)
    if left:
        again = settings(c)
        still = {k: (v, again.get(k)) for k, (v, _) in left.items() if again.get(k) != v}
        if still:
            raise ConsoleError(f"settings could not be set back: {still}")
    return left


def run_one(c, n, f, r):
    log = c.log
    log.write(f"\n=== {n}\n")
    t0 = time.time()
    before = None
    try:
        try:
            r["temp_before"] = field(c.cmd("temp"), "temp")
        except ConsoleError:  # an older version without `temp`
            r["temp_before"] = None
        prep(c)
        before = settings(c)
        f(c, r)
        r["result"] = "SKIP" if r.get("skip") else "PASS"
        if r.get("skip"):
            r["why"] = r["skip"]
    except NotImplementedError as e:
        r["result"], r["why"] = "TODO", str(e)
    except AssertionError as e:
        r["result"], r["why"] = "FAIL", str(e)
    except Exception as e:  # console timeout, serial error: the run goes on
        r["result"], r["why"] = "ERROR", f"{type(e).__name__}: {e}"
        log.write(traceback.format_exc())
    finally:
        try:
            c.cmd("halt")
            if before is not None:
                left = settings_guard(c, before)
                if left:
                    r["settings_left"] = left
                    if r["result"] == "PASS":
                        r["result"], r["why"] = "FAIL", f"settings left changed (set back now): {left}"
            r["temp_after"] = field(c.cmd("temp"), "temp")
        except Exception as e:
            r.setdefault("why", f"after the test: {type(e).__name__}: {e}")
            if r.get("result") == "PASS":
                r["result"] = "ERROR"
    r["s"] = round(time.time() - t0, 1)


def git_head():
    try:
        return subprocess.run(["git", "-C", str(REPO), "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                              timeout=5).stdout.strip()
    except Exception:
        return ""


def main():
    global RF, UPDATE_BASELINE, WORK, CACHE, SUITE
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port")
    ap.add_argument("--dry", action="store_true", help="fake radio and clock, no hardware (checks the runner)")
    ap.add_argument("--hackrf", action="store_true")
    ap.add_argument("--tx", action="store_true", help="tests that key the radio into the HackRF")
    ap.add_argument("--atten-db", type=float, default=0)
    ap.add_argument("--only")
    ap.add_argument("--suite", choices=("quick", "full"),
                    help="the cells of tests/hil/MATRIX.md: quick (Q) after every change, full (Q and F) before a "
                         "merge to dev")
    ap.add_argument("--research", action="store_true", help="also the Si4732 measurement tests")
    ap.add_argument("--update-baseline", action="store_true", help="store this run's numbers in baseline.json")
    ap.add_argument("--work", default=os.environ.get("HIL_WORK", str(REPO / "build-hil")),
                    help="cache, results, tools (default $HIL_WORK or build-hil)")
    a = ap.parse_args()
    if not a.dry and not a.port:
        ap.error("--port or --dry")
    if a.tx and a.atten_db < 60:
        ap.error("--tx needs --atten-db 60 or more (30 dB rated 10 W first, then 30 dB)")
    WORK = pathlib.Path(a.work).resolve()
    CACHE = WORK / ".cache"
    os.environ["HIL_WORK"] = str(WORK)  # ft8gen / wsprgen: the tools
    have = {"radio"} | ({"hackrf"} if a.hackrf else set()) | ({"tx"} if a.tx else set()) | \
        ({"research"} if a.research else set())
    SUITE = a.suite or "full"
    in_matrix = suite_tests("full")
    missing = [n for n in in_matrix if n not in TESTS] + \
        [n for n, (needs, _) in TESTS.items() if n not in in_matrix and "research" not in needs]
    assert not missing, f"tests and the matrix differ (hil.py RX_ROWS ...): {missing}"
    names = a.only.split(",") if a.only else suite_tests(a.suite) if a.suite else \
        in_matrix + [n for n in TESTS if n not in in_matrix]
    for n in names:
        if n not in TESTS:
            ap.error(f"unknown test {n}; tests: {', '.join(TESTS)}")

    now = datetime.datetime.now()
    out = WORK / "results" / now.strftime("%Y-%m-%d") / (now.strftime("%H%M%S") + ("-dry" if a.dry else ""))
    out.mkdir(parents=True)
    log = open(out / "console.log", "w", buffering=1)
    if a.dry:
        import hilfake
        hilfake.ConsoleError = ConsoleError  # the fake raises the runner's own (this module runs as __main__)
        hilfake.install_clock()
        c = hilfake.FakeConsole(log)
        c.cfg["fw"] = fw_version_of_build() or c.cfg["fw"]  # the fake runs "this build"
        RF = hilfake.FakeRF(c)
    else:
        c = Console(a.port, log)
        if a.hackrf:
            import hackrf
            RF = hackrf
    UPDATE_BASELINE = a.update_baseline
    results, head = [], git_head()
    try:
        radio_fw = fw_of(c)
        built = fw_version_of_build()
        note = f"radio {radio_fw}; repo HEAD {head}; build/ {built}"
        print(note)
        if not a.dry and head and head not in radio_fw:
            print(f"WARNING: the radio does not run HEAD {head}: the results are for {radio_fw}")
        # the paddle takes the console's pins in the CW app: off while the tests run, set back at the end
        st0 = settings(c)
        keyer0 = st0.get("cwkeyer", "0")
        if keyer0 != "0":
            c.cmd("set cwkeyer off")
            c.cmd("save")  # boot_home restarts the radio
        # a test that keys needs a callsign and a locator: a test one for the run when the radio has none
        call0 = (st0.get("call", ""), st0.get("grid", "")) if "tx" in have and not st0.get("call") else None
        if call0:
            c.cmd(f"set call {TEST_CALL[0]}")
            if not call0[1]:
                c.cmd(f"set grid {TEST_CALL[1]}")
            c.cmd("save")
            print(f"no callsign on the radio: {TEST_CALL[0]} for the run")
        for n in names:
            needs, f = TESTS[n]
            r = {"test": n}
            if not needs <= have:
                r["result"], r["why"] = "SKIP", "needs " + ", ".join(sorted(needs - have))
            elif a.dry and n in hilfake.DRY_SKIP:
                r["result"], r["why"] = "SKIP", "--dry: " + hilfake.DRY_SKIP[n]
            else:
                run_one(c, n, f, r)
            results.append(r)
            print(f"{r['result']:5} {n}" + (f" ({r['s']} s)" if "s" in r else "") +
                  (f": {r['why']}" if "why" in r else ""), flush=True)
    except KeyboardInterrupt:
        print("interrupted")
        note = locals().get("note", "")
    except ConsoleError as e:
        print(f"the radio does not answer: {e}")
        note = f"the radio does not answer: {e}"
    finally:
        try:
            c.cmd("halt")
            k0 = locals().get("keyer0", "0")
            if k0 != "0":
                c.cmd("app ft8", timeout=35)
                c.cmd("set cwkeyer " + {"1": "b", "2": "a", "3": "straight", "4": "ultimatic", "5": "bug"}.get(k0, "off"))
                c.cmd("save")
            cl0 = locals().get("call0")
            if cl0:
                c.cmd("set call -")
                if not cl0[1]:
                    c.cmd("set grid -")
                c.cmd("save")
        except Exception:
            print("WARNING: halt failed: check the radio by hand")
        c.close()
        log.close()
    (out / "results.json").write_text(json.dumps(results, indent=1))
    count = {k: sum(r["result"] == k for r in results) for k in ("PASS", "FAIL", "ERROR", "TODO", "SKIP")}
    rows = "\n".join(f"| {r['test']} | {r['result']} | {r.get('temp_before', '')} -> {r.get('temp_after', '')} | "
                     f"{r.get('s', '')} | {r.get('why', '')} |" for r in results)
    suite = a.suite or ("only" if a.only else "full")
    (out / "report.md").write_text(f"# HIL {now:%Y-%m-%d %H:%M}{' (dry)' if a.dry else ''}, suite {suite}\n\n"
                                   f"{note}\n\n" + " ".join(f"{k} {v}" for k, v in count.items()) + "\n\n"
                                   + report_tables({r["test"]: r for r in results}, a.suite) +
                                   "\n## Tests\n\n"
                                   "| Test | Result | MCU mV before -> after | s | Note |\n|---|---|---|---|---|\n"
                                   f"{rows}\n")
    print(" ".join(f"{k} {v}" for k, v in count.items()))
    print(out / "report.md")
    return 0 if results and count["FAIL"] == count["ERROR"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
