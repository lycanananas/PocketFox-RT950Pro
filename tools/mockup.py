#!/usr/bin/env python3
"""GUI mock-up: the screens at the display's real size (240 x 320, RGB565) and font (8x16), drawn on the PC.
Usage: tools/mockup.py [out.png]   (default docs/mockup.png)"""
import re, sys, pathlib
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
FONT_C = ROOT.parent / "rt950-poc-fw" / "src" / "font8x16.c"
W, H, CW, CH = 240, 320, 8, 16

glyphs = [[int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", line)]
          for line in FONT_C.read_text().splitlines() if line.strip().startswith("{0x")]
assert len(glyphs) == 95

BLACK, WHITE, GRAY, DARK = (0, 0, 0), (255, 255, 255), (132, 132, 132), (33, 33, 33)
GREEN, RED, YELLOW, CYAN = (0, 220, 0), (255, 60, 60), (255, 220, 0), (0, 210, 230)
BLUE, ORANGE, HEAD = (40, 90, 255), (255, 140, 0), (16, 40, 96)


class Screen:
    def __init__(self, title):
        self.img = Image.new("RGB", (W, H), BLACK)
        self.d = ImageDraw.Draw(self.img)
        self.title = title

    def text(self, col, row, s, fg=WHITE, bg=None, px=None):
        x0, y0 = (px if px else (col * CW, row * CH))
        for i, ch in enumerate(s):
            x = x0 + i * CW
            if x + CW > W:
                break
            if bg:
                self.d.rectangle([x, y0, x + CW - 1, y0 + CH - 1], fill=bg)
            g = glyphs[ord(ch) - 32] if 32 <= ord(ch) < 127 else glyphs[0]
            for yy, bits in enumerate(g):
                for xx in range(8):
                    if bits & (0x80 >> xx):
                        self.img.putpixel((x + xx, y0 + yy), fg)

    def bar(self, row, fg=WHITE, bg=HEAD, s=""):
        self.d.rectangle([0, row * CH, W - 1, row * CH + CH - 1], fill=bg)
        self.text(0, row, s, fg, None)

    def rect(self, x, y, w, h, c):
        self.d.rectangle([x, y, x + w - 1, y + h - 1], fill=c)


# Waterfall from the radio's own decoder data (ft8wf dumps, 2026-12-09 bench slots A and B): 80 ms rows of 369
# bins at 6.25 Hz (ft8_lib units, 0.5 dB). The GUI keeps a history of 92 channels x 25 Hz x 4 bits every 160 ms.
import numpy as np
_D = ROOT / "docs" / "mockup-data"
_RAW = np.concatenate([np.load(_D / f"wf_r4_{k}.npy").reshape(-1, 369).astype(float) for k in "AB"])
_P = 10 ** (_RAW[:, :368] / 20.0)                                     # power, 0.5 dB units
_CH = _P.reshape(len(_P), 92, 4).max(axis=2)                          # 25 Hz channels
_LINES = _CH.reshape(-1, 2, 92).mean(axis=1)                          # 160 ms lines
_DB = 10 * np.log10(_LINES)
_FLOOR = np.median(_DB, axis=1, keepdims=True)
HIST = np.clip(np.round((_DB - _FLOOR - 1.0) / 2.0), 0, 15).astype(int)  # 4 bits: 2 dB steps above the floor
PAL = [(0, 0, 0), (0, 0, 40), (0, 0, 80), (0, 20, 120), (0, 50, 160), (0, 90, 190), (0, 130, 210), (0, 170, 200),
       (40, 200, 160), (100, 220, 100), (170, 230, 40), (230, 230, 0), (255, 190, 0), (255, 130, 0), (255, 60, 0),
       (255, 255, 255)]


def chx(i):
    return 5 + int(i * 230 / 92)


def waterfall(s, y0, lines, lh, agg=1, cursor=None, tx=None, rec=None, slot_marks=()):
    """`lines` most recent history lines (each `agg` 160 ms lines, max-held), `lh` px each, newest on top."""
    h = HIST[-lines * agg:]
    h = h.reshape(lines, agg, 92).max(axis=1)[::-1]
    for r, row in enumerate(h):
        for i, q in enumerate(row):
            s.rect(chx(i), y0 + r * lh, chx(i + 1) - chx(i), lh, PAL[q])
    for r in slot_marks:                                               # slot boundaries
        s.rect(0, y0 + r * lh, 4, 1, GRAY)
        s.rect(236, y0 + r * lh, 4, 1, GRAY)
    if cursor is not None:
        s.rect(chx(cursor), y0, 1, lines * lh, WHITE)
    return y0 + lines * lh


def axis(s, row, tx=None, rec=None):
    y = row * CH
    if rec is not None:
        s.rect(chx(rec), y, chx(rec + 2) - chx(rec), 3, CYAN)
    if tx is not None:
        s.rect(chx(tx), y, chx(tx + 2) - chx(tx), 3, RED)
    s.text(0, 0, " 200   800  1400  2000  2500", GRAY, None, px=(0, y + 1))


def header(s, band="10m 28.074", clock="12:34:52", sync=GREEN, tx=False):
    s.bar(0, s=f"{band} USB")
    if tx:
        s.text(16, 0, "TX", WHITE, RED)
    s.text(22, 0, clock, sync)


def chips(s, row, items):
    """One line of key caps + labels: the 2-3 actions that matter on this screen (the rest: # Help)."""
    s.rect(0, row * CH, W, CH, DARK)
    x = 2
    for key, label in items:
        w = len(key) * CW + 4
        s.d.rounded_rectangle([x, row * CH + 1, x + w - 1, row * CH + CH - 2], radius=3, fill=(200, 200, 200))
        s.text(0, 0, key, BLACK, None, px=(x + 2, row * CH))
        x += w + 3
        s.text(0, 0, label, WHITE, None, px=(x, row * CH))
        x += len(label) * CW + 9


def txbar(s, row, state):
    """Always-visible transmit status."""
    if state == "off":
        s.bar(row, GRAY, (25, 25, 25), " TX off")
    elif state == "armed":
        s.bar(row, BLACK, YELLOW, " TX next 2nd  1625 Hz  Tx3")
    elif state == "cq":
        s.bar(row, BLACK, YELLOW, " CQ armed 1st  1460 Hz")
    else:
        s.bar(row, WHITE, RED, " TX OZ1ABC SP9ABC R-03  9s")


# Busy map: 46 channels x 50 Hz (200-2500 Hz), 3 bits of level; recommended free slot; our TX channel.
LEVELS = [0, 0, 1, 0, 6, 0, 3, 5, 0, 0, 2, 6, 0, 1, 0, 4, 0, 0, 7, 1, 0, 0, 5, 0, 0, 0, 0, 3, 6, 0, 0, 0, 5, 0, 2,
          0, 6, 0, 0, 0, 4, 7, 0, 0, 1, 0]
LCOL = [DARK, (30, 70, 30), (60, 120, 40), (150, 150, 0), (200, 140, 0), (230, 100, 0), (240, 50, 30), (255, 0, 0)]


def busy(s, row, rec=25, tx=None):
    y = row * CH + 1
    for i, l in enumerate(LEVELS):
        s.rect(5 + i * 5, y, 4, 12, LCOL[l])
    s.rect(5 + rec * 5, y + 12, 4, 4, CYAN)                  # recommended free channel (advice only)
    if tx is not None:
        s.rect(5 + tx * 5, y + 12, 4, 4, RED)                # our TX channel
    s.text(0, row + 1, " 200   800  1400  2000  2500", GRAY)


def progress(s, row, frac=0.86, tx=False):
    y = row * CH + 4
    s.rect(4, y, 232, 8, DARK)
    s.rect(4, y, int(232 * 0.84), 8, (170, 20, 20) if tx else (0, 90, 160))  # 12.64 s of signal
    s.rect(4 + int(232 * 0.84), y, int(232 * 0.16), 8, (70, 40, 0))        # decode window
    s.rect(4 + int(232 * frac), y - 2, 2, 12, WHITE)


DEC = [  # (snr, hz, text): slot A of the 2026-12-09 bench run
    ("-08", "418", "CQ LZ1ABC FP38", GREEN), ("-15", "606", "TNX FER QSO", WHITE),
    ("-19", "725", "DL2ABC LY1ABC -23", WHITE), ("+02", "806", "I1ABC S51ABC RR73", WHITE),
    ("-14", "1118", "CQ DX SQ2ABC KE36", GREEN), ("+05", "1206", "CQ NA OH1ABC GN39", GREEN),
    ("-03", "1625", "SP9ABC OZ1ABC -10", RED), ("-11", "1768", "M0ABC ZL1ABC R-05", WHITE),
    ("-17", "1925", "CQ EA8/LY2ABC", GREEN), ("-09", "2050", "CQ EU LZ2ABC JM96", GREEN),
]
SEL = (50, 50, 90)


def decode_list(s, first, sel=6, n=len(DEC)):
    s.text(0, first, "--- 12:34:30 ---------------", GRAY)
    for i, (snr, hz, t, c) in enumerate(DEC[:n]):
        r = first + 1 + i
        bg = SEL if i == sel else None
        if bg:
            s.rect(0, r * CH, W, CH, bg)
        s.text(0, r, f"{snr}{hz:>5} {t}", c, bg)
    s.text(0, first + 1 + n, "--- 12:34:45 receiving ----", GRAY)


def screen_rx():
    s = Screen("1. Receive (main)")
    header(s)
    s.text(0, 1, "CAL -84Hz  DT+0.1  dec 10/30", GRAY)
    progress(s, 2)
    waterfall(s, 3 * CH, 24, 2, agg=4)
    axis(s, 6, rec=50)
    decode_list(s, 7, n=9)
    txbar(s, 18, "off")
    chips(s, 19, [("OK", "Open"), ("*", "CQ"), ("#", "Help")])
    return s


def screen_tx():
    s = Screen("2. Transmitting")
    header(s, tx=True)
    s.text(0, 1, "QSO OZ1ABC  Tx3  rpt -10/-03", YELLOW)
    progress(s, 2, frac=0.55, tx=True)
    waterfall(s, 3 * CH, 24, 2, agg=4)
    axis(s, 6, tx=57)
    decode_list(s, 7, sel=-1, n=9)
    txbar(s, 18, "tx")
    chips(s, 19, [("BACK", "Halt TX"), ("#", "Help")])
    return s


def screen_qso():
    s = Screen("4. QSO (sequencer)")
    header(s)
    s.bar(1, YELLOW, DARK, " QSO with OZ1ABC  JO55")
    seq = [("Tx1", "OZ1ABC SP9ABC JO90", GRAY), ("Tx2", "OZ1ABC SP9ABC -03", GRAY), ("Tx3", "OZ1ABC SP9ABC R-03", WHITE),
           ("Tx4", "OZ1ABC SP9ABC RR73", WHITE), ("Tx5", "OZ1ABC SP9ABC 73", WHITE), ("Tx6", "CQ SP9ABC JO90", WHITE)]
    for i, (k, m, c) in enumerate(seq):
        r = 3 + i
        bg = SEL if k == "Tx3" else None
        if bg:
            s.rect(0, r * CH, W, CH, bg)
        s.text(0, r, (">" if k == "Tx3" else " ") + k, YELLOW if bg else GRAY, bg)
        s.text(5, r, m, c, bg)
    rows = [("got", "SP9ABC OZ1ABC -10"), ("report", "sent -03  rcvd -10"), ("TX freq", "1625 Hz (hold)"),
            ("slot", "2nd (odd)"), ("auto seq", "on"), ("power", "Low")]
    for i, (k, v) in enumerate(rows):
        s.text(1, 10 + i, f"{k:<9}", GRAY)
        s.text(10, 10 + i, v)
    txbar(s, 18, "armed")
    chips(s, 19, [("OK", "Send"), ("PTT", "TX on"), ("BACK", "Back")])
    return s


def screen_detail():
    s = Screen("5. Message (OK on a line)")
    header(s)
    s.bar(1, YELLOW, DARK, " Message")
    s.text(1, 3, "SP9ABC OZ1ABC -10", RED)
    s.text(1, 4, "to me: report -10", RED)
    rows = [("time", "12:34:30"), ("SNR", "-3 dB"), ("DT", "+0.08 s"), ("audio", "1625 Hz"),
            ("RF", "28.075625 MHz"), ("call", "OZ1ABC"), ("grid", "JO55 (12:33)"), ("distance", "742 km  az 318"),
            ("score", "13  LDPC ok")]
    for i, (k, v) in enumerate(rows):
        s.text(1, 6 + i, f"{k:<9}", GRAY)
        s.text(10, 6 + i, v)
    txbar(s, 18, "off")
    chips(s, 19, [("OK", "Reply"), ("BACK", "List")])
    return s


def screen_menu():
    s = Screen("6. Menu (MENU)")
    header(s)
    s.bar(1, YELLOW, DARK, " Menu")
    items = [("Band", "10m 28.074"), ("Callsign", "SP9ABC"), ("Grid", "JO90"), ("TX power", "Low"),
             ("TX freq", "auto (free)"), ("CQ type", "CQ"), ("Auto seq", "on"), ("Calibration", "auto"),
             ("  last", "12:30 -84Hz"), ("Time", "from decodes"), ("Brightness", "6"), ("Debug UART", "on"),
             ("Info", ">")]
    for i, (k, v) in enumerate(items):
        r = 3 + i
        bg = SEL if i == 3 else None
        if bg:
            s.rect(0, r * CH, W, CH, bg)
        s.text(1, r, f"{k:<12}", GRAY if k.startswith("  ") else WHITE, bg)
        s.text(14, r, v, CYAN if bg else WHITE, bg)
    txbar(s, 18, "off")
    chips(s, 19, [("OK", "Edit"), ("BACK", "Exit")])
    return s


def screen_info():
    s = Screen("7. Status / debug (V/M)")
    header(s)
    s.bar(1, YELLOW, DARK, " Status")
    rows = [("RX/TX calibration", ""), (" 17m 18.100", "-158Hz 12:01"), (" 15m 21.074", "-231Hz 12:05"),
            (" 12m 24.915", "-290Hz 12:10"), (" 10m 28.074", " -84Hz 12:30"), ("Time", "+0.1s 8 st."),
            ("Slot", "cand30 dec10"), ("  decode", "1.7 s"), ("Audio ADC", "rms 15 clip 0"),
            ("TX last", "12:33:45 9.9s"), ("RAM free", "15.8 KB"), ("Heap min", "3.1 KB"), ("FW", "proto 0.1")]
    for i, (k, v) in enumerate(rows):
        s.text(1, 3 + i, f"{k:<16}", GRAY if k.startswith(" ") else WHITE)
        s.text(17, 3 + i, v)
    txbar(s, 18, "off")
    chips(s, 19, [("OK", "Calibrate"), ("BACK", "Exit")])
    return s


def screen_wf():
    s = Screen("3. Waterfall (LT/RT)")
    header(s)
    s.text(0, 1, "cursor 1625 Hz  free: 1460", GRAY)
    waterfall(s, 2 * CH, 112, 2, agg=1, cursor=57, slot_marks=(19, 113))
    axis(s, 16, rec=50, tx=57)
    s.text(0, 17, "12:34:45 now, 12:34:30 mark", GRAY)
    txbar(s, 18, "off")
    chips(s, 19, [("OK", "Set TX freq"), ("LT", "List")])
    return s


def screen_help():
    s = Screen("8. Help (#)")
    header(s)
    s.bar(1, YELLOW, DARK, " Keys")
    rows = [("OK", "open / reply / send"), ("UP DN", "scroll, knob: cursor"), ("LT RT", "list / waterfall"),
            ("BACK", "back, HALT TX"), ("MENU", "settings"), ("A/B/C", "next band"), ("V/M", "status"),
            ("*", "call CQ"), ("PTT", "TX enable / halt"), ("1-6", "pick Tx1-Tx6"), ("#", "this help")]
    for i, (k, v) in enumerate(rows):
        r = 3 + i
        w = len(k) * CW + 4
        s.d.rounded_rectangle([4, r * CH + 1, 4 + w - 1, r * CH + CH - 2], radius=3, fill=(200, 200, 200))
        s.text(0, 0, k, BLACK, None, px=(6, r * CH))
        s.text(8, r, v)
    s.text(1, 15, "BACK or PTT always", GRAY)
    s.text(1, 16, "halts TX at once.", GRAY)
    txbar(s, 18, "off")
    chips(s, 19, [("BACK", "Close")])
    return s


from PIL import ImageFont
_TTF = pathlib.Path("/usr/share/fonts/TTF/DejaVuSans.ttf")
TITLE = ImageFont.truetype(str(_TTF), 20) if _TTF.exists() else ImageFont.load_default()


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "docs" / "mockup.png"
    screens = [screen_rx(), screen_tx(), screen_wf(), screen_qso(), screen_detail(), screen_menu(), screen_info(), screen_help()]
    sc, pad, top, cols = 2, 24, 40, 4
    rows = (len(screens) + cols - 1) // cols
    cell_w, cell_h = W * sc + pad, H * sc + top
    sheet = Image.new("RGB", (cols * cell_w + pad, rows * cell_h + pad), (60, 60, 60))
    d = ImageDraw.Draw(sheet)
    for i, s in enumerate(screens):
        x, y = pad + (i % cols) * cell_w, (i // cols) * cell_h
        d.text((x, y + 8), s.title, fill=WHITE, font=TITLE)
        sheet.paste(s.img.resize((W * sc, H * sc), Image.NEAREST), (x, y + top))
    out.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out)
    print(out)


if __name__ == "__main__":
    main()
