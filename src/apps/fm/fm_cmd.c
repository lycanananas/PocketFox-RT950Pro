/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Console commands of the FM app (src/services/console/cmd.h). They change cfg.fm as the FM screen does (saved
 * with the settings by `save` or the screen's own save). */
#include "cmd.h"
#include "app.h"
#include "apps.h"
#include "fmmem.h"
#include "fmradio.h"
#include "fmtone.h"
#include "radio.h"
#include "ui.h"

#include <stdlib.h>
#include <string.h>

static int vfo_arg(const char *s)
{
    return !strcasecmp(s, "a") ? 0 : !strcasecmp(s, "b") ? 1 : -1;
}

static void show(void)
{
    fm_stat_t s = fm_stat();
    OUT("fm %s active %c squelch %u mic %u heard %c tx %s %lu Hz %lu ms%s%s\r\n", apps_running() == APP_FM ? "on" : "off",
        'a' + (cfg.fm.active & 1), cfg.fm.vfo[cfg.fm.active & 1].squelch, cfg.fm.mic ? cfg.fm.mic : 8u, s.heard < 0 ? '-' : 'a' + s.heard,
        s.tx ? "on" : "off", (unsigned long)s.tx_hz, (unsigned long)s.tx_ms, s.err ? " err " : "", s.err ? s.err : "");
    static const char *const stn[FMV_STATES] = {"active", "mute", "off"};
    for (int v = 0; v < 2; v++) {
        const fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
        char t1[12], t2[12];
        OUT("fm %c %lu shift %ld txtone %s rxtone %s %s power %u step %lu squelch %u %s mem %d dbm %d noise %u open %u ant %u\r\n",
            'a' + v, (unsigned long)c->hz, (long)c->shift_hz, fm_tone_name(c->tone_tx, t1, sizeof t1),
            fm_tone_name(c->tone_rx, t2, sizeof t2), c->wide ? "wide" : "narrow", cfg.power,
            (unsigned long)fm_steps[c->step % FM_STEPS], c->squelch, stn[c->state % FMV_STATES], ui_fm_mem(v), s.dbm[v], s.noise[v], s.open[v],
            s.ant[v]);
    }
}

/* fm                         the state
 * fm a|b [hz]                select the VFO, and tune it
 * fm a|b active|mute|off     its state
 * fm a|b shift <hz>          repeater offset (signed, 0 simplex)
 * fm a|b txtone|rxtone <t>   88.5 | D023N | D023I | off
 * fm a|b wide|narrow, fm a|b squelch 0-9, fm a|b power 0-2, fm squelch 0-9 (both), fm mic 1-9
 * fm ptt on|off, fm monitor on|off
 * fm mem [list] | mem store <1-16> | mem load <1-16> | mem del <1-16>  (the selected VFO's band) */
static void cmd_fm(const args_t *a)
{
    const char *w = cmd_arg(a, 1);
    int v = vfo_arg(w);
    if (!*w) {
        show();
        cmd_ok();
        return;
    }
    if (v >= 0) {
        fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
        const char *k = cmd_arg(a, 2), *x = cmd_arg(a, 3);
        cfg.fm.active = (uint8_t)v;
        if (!*k) {
        } else if (k[0] >= '0' && k[0] <= '9') {
            uint32_t hz = (uint32_t)strtoul(k, NULL, 10) / 10u * 10u;
            int b = fm_band_of(hz);
            if (b < 0 || (v == 0) != (b == FMB_2M)) {
                cmd_err("fm: a 136-174 MHz, b 400-480 or 28-29.7 MHz");
                return;
            }
            c->hz = hz;
            c->shift_hz = fm_shift_dflt(hz, settings_region());
            ui_fm_mem_set(v, 0); /* VFO mode: the screen shows the frequency, not a memory's name */
        } else if (!strcmp(k, "active") || !strcmp(k, "mute") || !strcmp(k, "off")) {
            c->state = (uint8_t)(k[0] == 'a' ? FMV_ACTIVE : k[0] == 'm' ? FMV_MUTE : FMV_OFF);
        } else if (!strcmp(k, "shift")) {
            long sh = strtol(x, NULL, 10);
            if (labs(sh) > 10000000L || fm_band_of((uint32_t)((long)c->hz + sh)) != fm_band_of(c->hz)) {
                cmd_err("fm: shift leaves the band");
                return;
            }
            c->shift_hz = (int32_t)sh;
        } else if (!strcmp(k, "txtone") || !strcmp(k, "rxtone")) {
            uint16_t t;
            if (!fm_tone_parse(x, &t)) {
                cmd_err("fm: tone 88.5 | D023N | D023I | off");
                return;
            }
            *(k[0] == 't' ? &c->tone_tx : &c->tone_rx) = t;
        } else if (!strcmp(k, "wide") || !strcmp(k, "narrow")) {
            c->wide = k[0] == 'w';
        } else if (!strcmp(k, "squelch") && x[0] >= '0' && x[0] <= '9' && !x[1]) {
            c->squelch = (uint8_t)(x[0] - '0');
        } else if (!strcmp(k, "power") && x[0] >= '0' && x[0] <= '2') {
            cfg.power = (uint8_t)(x[0] - '0'); /* one TX power for the whole radio (Settings > TX power) */
        } else {
            cmd_err("fm a|b <hz> | active|mute|off | shift <hz> | txtone|rxtone <t> | wide|narrow | squelch 0-9 | power 0-2");
            return;
        }
        fm_changed();
    } else if (!strcmp(w, "squelch") || !strcmp(w, "mic")) {
        int n = atoi(cmd_arg(a, 2));
        if (n < (w[0] == 'm' ? 1 : 0) || n > 9) {
            cmd_err("fm: squelch 0-9, mic 1-9");
            return;
        }
        if (w[0] == 's') {
            cfg.fm.vfo[0].squelch = cfg.fm.vfo[1].squelch = (uint8_t)n; /* both VFOs (fm a|b squelch: one) */
        } else {
            cfg.fm.mic = (uint8_t)n;
        }
        fm_changed();
    } else if (!strcmp(w, "ptt") || !strcmp(w, "monitor")) {
        bool on = !strcmp(cmd_arg(a, 2), "on");
        if (apps_running() != APP_FM) {
            cmd_err("fm: the FM app does not run (app fm)");
            return;
        }
        if (w[0] == 'p') {
            fm_ptt(on);
        } else {
            fm_monitor(on);
        }
    } else if (!strcmp(w, "mem")) {
        const char *k = cmd_arg(a, 2);
        int i = atoi(cmd_arg(a, 3)) - 1, b = fm_band_of(cfg.fm.vfo[cfg.fm.active & 1].hz);
        fm_vfo_cfg_t *c = &cfg.fm.vfo[cfg.fm.active & 1];
        fm_mem_t m;
        if (!*k || !strcmp(k, "list")) {
            for (int j = 0; j < FMMEM_PER_BAND; j++) {
                if (fmmem_get(b, j, &m)) {
                    char t1[12], t2[12];
                    OUT("m %d %lu shift %ld txtone %s rxtone %s %s %.8s\r\n", j + 1, (unsigned long)m.hz,
                        (long)m.shift_hz, fm_tone_name(m.tone_tx, t1, sizeof t1),
                        fm_tone_name(m.tone_rx, t2, sizeof t2), m.wide ? "wide" : "narrow", m.name);
                }
            }
        } else if (i < 0 || i >= FMMEM_PER_BAND) {
            cmd_err("fm mem store|load|del <1-16>");
            return;
        } else if ((!strcmp(k, "store") || !strcmp(k, "del")) && radio_busy()) {
            cmd_err("fm mem: not while transmitting");
            return;
        } else if (!strcmp(k, "store") || !strcmp(k, "del")) {
            fm_mem_t n = {c->hz, c->shift_hz, c->tone_rx, c->tone_tx, c->wide, 0, c->step, 0, {0}};
            strncpy(n.name, cmd_arg(a, 4), sizeof n.name);
            if (!fmmem_put(b, i, k[0] == 's' ? &n : NULL)) {
                cmd_err("fm mem: flash write failed");
                return;
            }
            if (k[0] == 'd' && ui_fm_mem(cfg.fm.active & 1) == i + 1) {
                ui_fm_mem_set(cfg.fm.active & 1, 0);
            }
        } else if (!strcmp(k, "load")) {
            if (!fmmem_get(b, i, &m)) {
                cmd_err("fm mem: empty");
                return;
            }
            c->hz = m.hz;
            c->shift_hz = m.shift_hz;
            c->tone_rx = m.tone_rx;
            c->tone_tx = m.tone_tx;
            c->wide = m.wide;
            c->step = m.step % FM_STEPS;
            ui_fm_mem_set(cfg.fm.active & 1, i + 1);
            fm_changed();
        } else {
            cmd_err("fm mem list|store|load|del <1-16> [name]");
            return;
        }
    } else {
        cmd_err("fm [a|b ...] | squelch | mic | ptt | monitor | mem");
        return;
    }
    cmd_ok();
}

static const cmd_t cmds[] = {
    {"fm", cmd_fm, "[a|b <hz>|active|mute|off|shift <hz>|txtone|rxtone <t>|wide|narrow|squelch <0-9>|power <0-2>] | squelch <0-9> | "
                   "mic <1-9> | ptt on|off | monitor on|off | mem list|store|load|del <n> [name]  the FM app"},
};
CMD_GROUP(cmd_group_fm, "FM", cmds);
