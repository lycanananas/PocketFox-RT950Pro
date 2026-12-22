# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""A stand-in for the radio's console, the HackRF and the clock, for `hil.py --dry`: every test's own logic runs
(parsing, timing, settings set back) in seconds, without hardware. It models the firmware only as far as the tests
look at it; a test PASSing here says nothing about the radio. Recording tests (CW, TX decode) end as TODO."""
import json
import pathlib
import time

_now = [0.0]


def install_clock():
    """time.time / time.sleep on a fake clock that moves only when someone sleeps (the tests wait for slots)"""
    _now[0] = time.time()
    time.time = lambda: _now[0]
    time.sleep = lambda s: _now.__setitem__(0, _now[0] + max(0.0, s))


ConsoleError = Exception  # hil.py sets its own


def _err(msg):
    raise ConsoleError(msg)


TILES = {"1": "FT8", "2": "FT4", "4": "CW", "5": "FM", "6": "HF_receiver", "7": "Log", "8": "Settings",
         "9": "About"}
MODE_APPS = {"FT8": "rx", "FT4": "rx", "CW": "hf", "HF_receiver": "hf", "FM": "fm"}  # WSPR off (2026-12-22)
# tests the fake does not model: --dry lists them as SKIP with the reason
DRY_SKIP = {
    **{n: "FM: VFOs, memories and the FM signal not in the fake" for n in (
        "fm_keys", "fm_mem", "rx_fm_10m", "rx_fm_dual_10m", "rx_fm_2m", "rx_fm_70cm", "tx_fm_10m", "tx_fm_shift_10m", "tx_fm_2m",
        "tx_fm_70cm")},
    "quick_menu": "the apps' settings menus not in the fake",
    "workbench_cmds": "the Workbench's console commands (get keys, log edit, fm step) not in the fake",
    "new_settings": "the settings' value checks (setdesc) not in the fake",
    "hf_cw_keys": "the HF filter and the CW screen keys not in the fake",
    "tx_tot": "FM's TOT (fm ptt) not in the fake",
    "tx_power": "power levels: the fake's RF has one level",
    **{n: "the CW decoder's text not in the fake" for n in ("rx_cw_decode_10m", "rx_cw_2m", "rx_cw_70cm")},
    "memtool_cycle": "flashing: radio only",
}
OTHER = {"Log": "log", "Settings": "menu", "About": "about"}
CUSTOM_BAND = {"custom2": 13, "custom3": 14, "custom4": 15}  # Custom 1 is 12 (src/core/app.h BAND_QRG)
BANDS = {"17m": (0, 18100000), "15m": (1, 21074000), "12m": (2, 24915000), "10m": (3, 28074000)}


class FakeConsole:
    def __init__(self, log):
        self.log = log
        self.mv = 1290
        self.cfg = {"fw": "PocketFox-RT950Pro 0.9.6-dry", "call": "SP9ABC", "grid": "JO90", "band": "3",
                    "freq": "27265", "power": "2", "txhz": "0", "cq": "0", "custom2": "0", "custom3": "0",
                    "custom4": "0", "autoseq": "1", "calauto": "1", "timeauto": "1", "light": "100", "uart": "1",
                    "pick": "0", "autocq": "0", "tot": "6", "bat": "1", "signal": "0", "gps": "1",
                    "cqslot": "1", "agc": "0", "rx": "0", "drift": "0", "region": "1", "log": "5", "clock": "unset",
                    "cwpitch": "600", "cwfilter": "500", "cwwpm": "20", "cwkeyer": "0", "sidetone": "5", "cwswap": "0", "start": "0",
                    "cwtot": "60", "fmtot": "180", "modeband": "3,3,3"}
        self.saved = dict(self.cfg)
        self.screen, self.app, self.ask = "home", "FT8", None
        self.dial = 28074000
        self.keyed = None  # what transmits: "tune", "cw", "ft8"
        self.cw_busy = False
        self.qso = {"active": 0, "tx": 0, "step": 6, "done": 0}
        self.hf = {"hz": 28074000, "mode": "usb", "rit": 0}
        self.cw_fix = None  # `cw cal`'s correction (Hz)
        self.kept = {}  # each app's own band / tuning (_run)
        self.heard = None  # the HackRF's carrier (Hz)
        self.played = []
        self.last_slot = 100
        self.log_n = 5
        self.hand = []  # QSOs entered by hand: [no., call, sent, rcvd, kHz, mode, grid]
        self.form = None  # the Log app's "Add a QSO" form: {"sel", "edit", "call", "last"}
        self.boot = time.time()

    # -- the console --
    def cmd(self, line, timeout=3.0, raw=False):
        self.log.write(f"> {line}\n")
        a = line.split()
        out = getattr(self, "c_" + a[0], self.c_unknown)(a) or []
        self.log.write("".join(f"< {s}\n" for s in out) + "< OK\n")
        return out

    def c_unknown(self, a):
        _err(f"{a[0]}: ERR unknown command")

    def _ft8_slot(self):
        """FT8 decodes every slot while it runs (the last slot it decoded)"""
        if self.app == "FT8":
            self.last_slot = int(time.time() / 15) - 1
        return self.last_slot

    def c_info(self, a):
        s = time.time() - self.boot + 1000
        return [f"fw {self.cfg['fw']}", f"utc 12:00:00 set s {s:.3f} slot 1 pos 0",
                f"band {self.cfg['band']} 10m {self.dial} path {'si-am' if self.app == '-' else 'hf'} relay_sw 0",
                "radio rx last_err - si_corr 0",
                f"ui screen {self.screen} app {self.app} ask {self.ask or '-'} region {self.cfg['region']} "
                f"menu {'ft8' if self.screen == 'menu' else '-'}"]

    def c_temp(self, a):
        self.mv -= 1
        return [f"temp {self.mv} mV, about 30 C (chips differ by up to 20 C), +0.4 C since 10 s ago"]

    def c_kscan(self, a):
        return ["kscan 1000 g 0 r 0 0 0 0 all 0 rec 0 0 0 0 keys"]

    def c_get(self, a):
        names = {**{str(n): b for b, (n, _) in BANDS.items()}, "12": "custom1",
                 **{str(n): k for k, n in CUSTOM_BAND.items()}}
        return [f"{k}={v}" for k, v in self.cfg.items()] + [f"bandname={names.get(self.cfg['band'], '')}"]

    def c_set(self, a):
        k, v = a[1], a[2]
        if k == "region" and v not in ("1", "2", "3"):
            _err("ERR region 1|2|3")
        if k in ("custom1",) and v == "0":
            _err("ERR Custom 1 is always set")
        if k in CUSTOM_BAND and v == "0" and self.cfg["band"] == str(CUSTOM_BAND[k]):
            _err("ERR in use")
        if k == "cqslot":
            v = {"1st": "1", "2nd": "2"}.get(v, v)
        if k not in self.cfg and k != "custom1":
            _err(f"ERR set {k}")
        self.cfg["freq" if k == "custom1" else k] = v

    def c_save(self, a):
        self.saved = dict(self.cfg)

    def c_time(self, a):
        pass

    def c_halt(self, a):
        self.keyed, self.cw_busy, self.qso["tx"] = None, False, 0

    def c_band(self, a):
        if a[1] == "custom":
            if len(a) == 4:
                k = f"custom{a[2]}"
                self.cfg[k] = a[3]
                self.cfg["band"], self.dial = str(CUSTOM_BAND[k]), int(a[3]) * 1000
            else:
                self.cfg["band"], self.cfg["freq"], self.dial = "12", a[2], int(a[2]) * 1000
        elif a[1] in CUSTOM_BAND:
            if self.cfg[a[1]] == "0":
                _err("ERR not set")
            self.cfg["band"], self.dial = str(CUSTOM_BAND[a[1]]), int(self.cfg[a[1]]) * 1000
        elif a[1] in BANDS:
            self.cfg["band"], self.dial = str(BANDS[a[1]][0]), BANDS[a[1]][1]
        elif a[1].isdigit():
            self.cfg["band"] = a[1]

    def _run(self, app):
        if app != self.app:
            self.c_halt(None)  # the firmware's ui_run_app: qso_halt on every switch
            # each app keeps its own: FT8 / FT4 / WSPR their band, the HF receiver and CW their tuning
            self.kept[self.app] = (self.cfg["band"], self.dial) if self.app in ("FT8", "FT4", "WSPR") else \
                dict(self.hf) if self.app in ("CW", "HF_receiver") else None
            k = self.kept.get(app)
            if k and app in ("FT8", "FT4", "WSPR"):
                self.cfg["band"], self.dial = k
            elif k:
                self.hf = dict(k)
            self.app = app

    def c_app(self, a):
        names = {"ft8": "FT8", "ft4": "FT4", "cw": "CW", "hf": "HF_receiver", "fm": "FM", "log": "Log",
                 "settings": "Settings", "about": "About", "home": "home"}
        if len(a) > 1:
            if a[1] not in names:
                _err("ERR app: not in this version")
            t = names[a[1]]
            self.ask = None
            if t == "home":
                self.screen = "home"
            elif t in MODE_APPS:
                self._run(t)
                self.screen = MODE_APPS[t]
                if t == "CW" and self.hf["mode"] != "cw":
                    self.hf.update(mode="cw", hz=28030000, rit=0)
            else:
                self.screen = OTHER[t]
        slot = {"FT8": " slot 15000 ms", "FT4": " slot 7500 ms"}.get(self.app, "")
        return [f"app {self.app} screen {self.screen}{slot}"]

    def c_wspr(self, a):
        return [f"wspr {'on' if self.app == 'WSPR' else 'off'} period 1 rows 0, last 0 dec 0 cand 0 ms 0"]

    def c_hf(self, a):
        if len(a) > 1:
            self.hf = {"hz": int(a[1]), "mode": a[2] if len(a) > 2 else self.hf["mode"], "rit": self.hf["rit"]}
        on = self.heard is not None and abs(self.heard - self.hf["hz"]) < 5000
        return [f"hf on {self.hf['hz']} {self.hf['mode'].upper()} step 100 band 10m rssi {40 if on else 2} snr 0 err 0"]

    def c_tone(self, a):
        if self.heard is None:
            return ["tone 0 mHz std 0.00 Hz pk 0.0 dB"]
        if self.app not in ("CW", "HF_receiver"):  # FT8 / FT4 / WSPR: USB on the band's dial, full width
            return [f"tone {int((self.heard - self.dial) * 1000)} mHz std 0.20 Hz pk 30.0 dB"]
        off = self.heard - self.hf["hz"]
        hz = off if self.hf["mode"] != "lsb" else -off
        if self.hf["mode"] == "cw":  # the pitch below, the RIT; the Si4732's filter (passes 300 Hz to its width)
            hz += int(self.cfg["cwpitch"]) - self.hf["rit"]
            w = int(self.cfg["cwfilter"])
            top = {500: 850, 1000: 1500}.get(w, w + 100)
            if not 300 <= hz <= top:
                return ["tone 612000 mHz std 80.00 Hz pk 15.0 dB"]  # noise
        return [f"tone {int(hz * 1000)} mHz std 0.20 Hz pk 30.0 dB"]

    def c_tune(self, a):
        if a[1] == "on":
            ok = 28000000 <= self.dial <= 29700000 or 18068000 <= self.dial <= 18168000
            if ok and self.app == "FT8":
                self.keyed = "tune"
        elif a[1] == "off":
            self.keyed = None
        return ["tune on, 29700 ms left" if self.keyed == "tune" else "tune off"]

    def c_cw(self, a):
        if len(a) > 2 and a[1] == "send":
            if self.app not in ("HF_receiver", "CW"):
                _err("ERR cw: run the CW app (app cw)")
            self.cw_busy, self.keyed = True, "cw"
        elif len(a) == 1:
            busy, self.cw_busy = self.cw_busy, False  # done by the next look
            if not busy and self.keyed == "cw":
                self.keyed = None
            fix = "none 0" if self.cw_fix is None else f"{self.cw_fix:+d} {self.hf['hz']}"
            return [f"cw wpm 20 weight 50 {'sending' if busy else 'idle'} last ok pitch {self.cfg['cwpitch']} "
                    f"filter {self.cfg['cwfilter']} rit {self.hf['rit']} fix {fix} keyer Off sidetone 5",
                    "cwrx wpm 0 chars 0 text "]
        elif a[1] == "cal":
            if not 18000000 <= self.hf["hz"] <= 30000000:
                _err("ERR Calibration: 18-30 MHz only")
            self.cw_fix = 12
        elif len(a) > 2 and a[1] == "rit":
            if self.hf["mode"] != "cw":
                _err("ERR cw: run the CW app (app cw)")
            self.hf["rit"] = max(-2000, min(2000, int(a[2])))

    TAPS = {"1": "1/", "2": "ABC2", "3": "DEF3", "4": "GHI4", "5": "JKL5", "6": "MNO6", "7": "PQRS7", "8": "TUV8",
            "9": "WXYZ9", "0": "0"}

    def _form_key(self, k):
        """the Add-a-QSO form: the call typed as on a phone (a key again = its next letter), UP / DOWN choose the
        row (8 rows, the last Save), OK edits / ends / saves, BACK closes"""
        f = self.form
        if f["edit"]:
            if k in self.TAPS:
                t = self.TAPS[k]
                if f["last"] == k:
                    f["call"] = f["call"][:-1] + t[(t.index(f["call"][-1]) + 1) % len(t)]
                else:
                    f["call"] += t[0]
                f["last"] = k
            elif k == "right":
                f["last"] = None
            elif k == "star":
                f["call"], f["last"] = f["call"][:-1], None
            elif k in ("ok", "back"):
                f["edit"] = False
        elif k in ("up", "down"):
            f["sel"] = (f["sel"] + (7 if k == "up" else 1)) % 8
        elif k == "ok" and f["sel"] == 7:
            if f["call"]:
                self._hand_add(f["call"], "", "", "28074", "FT8", "")
                self.form = None
        elif k == "ok" and f["sel"] == 0:
            f["edit"], f["last"] = True, None
        elif k == "back":
            self.form = None

    def _hand_add(self, call, sent, rcvd, khz, mode, grid):
        self.log_n += 1
        self.cfg["log"] = str(self.log_n)
        no = 100 + len(self.hand)
        self.hand.append([str(no), call, sent, rcvd, khz, mode, grid])
        return no

    def c_key(self, a):
        k = a[1]
        if self.screen == "log" and self.form is not None:
            self._form_key(k)
            return
        if self.screen == "log" and k == "0":
            self.form = {"sel": 0, "edit": False, "call": "", "last": None}
            return
        if len(a) > 2 and a[2] == "long" and k == "ok":
            self.screen = "menu"
        elif self.screen != "home":
            if k == "back":
                self.screen = "home"
        elif self.ask:
            if k == "ok":
                self._run(self.ask)
                self.screen, self.ask = MODE_APPS[self.app], None
            elif k == "back":
                self.ask = None
        elif k in TILES or k == "ok":
            t = TILES.get(k, "FT8")
            if t in MODE_APPS:
                if t == self.app:
                    self.screen = MODE_APPS[t]
                else:
                    self.ask = t
            elif t in OTHER:
                self.screen = OTHER[t]

    def c_stat(self, a):
        return [f"rx slots 10 last {self._ft8_slot()} dec 0 cand 0 ms 700", "stack ui free 400", "stack rx free 300",
                "heap free 24000"]

    def c_qso(self, a):
        if len(a) > 1 and a[1] == "clear":
            self.c_halt(None)
            self.qso = {"active": 0, "tx": 0, "step": 6, "done": 0}
        elif len(a) > 1 and a[1] == "cq":
            self.qso.update(active=1, step=6, cq=1)
            self.sent = 0
        elif len(a) > 2 and a[1] == "tx":
            self.qso["tx"] = 1 if a[2] == "on" else 0
            self.keyed = "ft8" if self.qso["tx"] else None
        else:
            q = self.qso
            c, g = self.cfg["call"], self.cfg["grid"]
            n = getattr(self, "sent", 0)  # the sequence the QSO test plays: CQ, report, RR73, then done
            self.sent = n + 1
            q["done"] = int(n >= 3)
            step = {0: 6, 1: 2, 2: 4}.get(n, 6)
            dx = "DL1ABC " if n else ""
            tx = [f"tx1 {dx}{c} {g}", f"tx2 {dx}{c} -07", f"tx3 {dx}{c} R-07", f"tx4 {dx}{c} RR73", f"tx5 {dx}{c} 73",
                  f"tx6 CQ {c} {g}"]
            return [f"qso active {q['active']} tx {q['tx']} cq 1 step {step} done {q['done']}", "qso from_cq 1"] + tx

    def c_log(self, a):
        if len(a) > 1 and a[1] == "add":
            modes = {"ft8": "FT8", "ft4": "FT4", "cw": "CW", "ssb": "SSB", "fm": "FM", "am": "AM"}
            if len(a) < 5 or a[3].lower() not in modes:
                _err("ERR log add <call> <mode> <kHz> [sent|-] [rcvd|-] [locator]")
            mode = modes[a[3].lower()]
            rep = [x if x != "-" else "" for x in (a[5:7] + ["", ""])[:2]]
            for x in rep:
                if x and not (x.isdigit() and 2 <= len(x) <= 3 and "1" <= x[0] <= "5"):
                    _err("ERR report: RST (599) or RS (59)")
            return [f"log added no. {self._hand_add(a[2].upper(), rep[0], rep[1], a[4], mode, (a[7:8] or [''])[0])}"]
        if len(a) > 1 and a[1] == "adif":
            hand = [f"<CALL:{len(h[1])}>{h[1]} <MODE:{len(h[5])}>{h[5]} <BAND:3>40m <RST_SENT:{len(h[2])}>{h[2]} "
                    f"<RST_RCVD:{len(h[3])}>{h[3]} <COMMENT:40>PocketFox-RT950Pro no. {h[0]}, entered by hand <EOR>"
                    for h in self.hand]
            return ["<CALL:6>DL1ABC <GRIDSQUARE:4>JO62 <MODE:3>FT8 <BAND:3>10m <RST_SENT:3>-07 <RST_RCVD:3>-07 "
                    "<QSO_DATE:8>20261221 <TIME_ON:6>120000 <EOR>"] + hand
        if len(a) > 2 and a[1] == "del":
            self.log_n -= 1
            self.cfg["log"] = str(self.log_n)
            self.hand = [h for h in self.hand if h[0] != a[2]]
            return []
        if self.hand:
            return [f"log {self.log_n}"] + [
                f"Q {h[0]} 20261221 120000 {h[1]} {h[6] or '-'} {h[2] or '--'} {h[3] or '--'} "
                f"{int(h[4]) // 1000}.{int(h[4]) % 1000:03d}000 {h[5]}" for h in self.hand]
        if getattr(self, "sent", 0) >= 3 and self.log_n == 5:
            self.log_n = 6
            self.cfg["log"] = "6"
        return [f"log {self.log_n}"] + ([f"Q {self.log_n} 2026-12-21 12:00 DL1ABC JO62 -07 -07"]
                                        if self.log_n == 6 else [])

    def c_reboot(self, a):
        self.cfg = dict(self.saved)
        self.boot = time.time()
        self.screen, self.app, self.ask = "home", "-", None  # after a start nothing runs (the apps' state kept)

    # -- the console's other side --
    def listen(self, seconds, stop=None):
        """the slot the fake HackRF played, all decoded at once"""
        time.sleep(1.0)
        if stop == "K tune " and self.keyed == "tune":  # the tune signal's 30 s limit
            self.keyed = None
            return ["K tune 30000 ms"]
        t = stop.split(" ", 1)[1] if stop else time.strftime("%H:%M:%S", time.gmtime(int(time.time())))
        if self.app not in ("FT8", "FT4", "WSPR"):  # nothing decodes
            self.played = []
            return []
        if stop and stop.startswith("WS "):
            out = [f"W {t} {m['db']} 0.5 {1500} 0 {m['msg']}" for m in self.played]
            out.append(f"WS {t} dec {len(out)} cand 20 ms 4000")
        else:
            out = [f"D {t} {m['db']:3d} {m['dt']:+4.1f} {m['hz']:4d} {m['msg']}" for m in self.played]
            out.append(f"S {t} dec {len(out)} cand 40 ms 700 search 160 drift 0/0/90ms dt 0")
        self.played = []
        return out

    def reopen(self):
        pass

    def close(self):
        pass


class FakeRF:
    """the HackRF: carriers the radio hears, slots it decodes, the radio's RF while something keys"""

    def __init__(self, c):
        self.c = c

    def carrier(self, f_hz, **kw):
        self.c.heard = f_hz
        c = self.c

        class H:
            def stop(self):
                c.heard = None
        return H()

    def play(self, path, f_hz, **kw):
        j = pathlib.Path(str(path) + ".json")
        self.c.played = json.loads(j.read_text()) if j.exists() else []

        class H:
            def wait(self, timeout=0):
                pass
        return H()

    def tone(self, f_hz, **kw):
        on = self.c.keyed is not None
        return (-30.0 if on else -79.5), -80.0, 0.0, 0.0

    def record(self, *a, **kw):
        raise NotImplementedError("--dry: no recording (CW and TX decode need the HackRF)")
