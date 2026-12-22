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
#include "fmvfo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a band by name: "10m", "2m", "70cm"; -1 none */
static int band_arg(const char *s)
{
    for (int b = 0; b < FM_BANDS; b++) {
        if (!strcasecmp(s, fm_bands[b].name)) {
            return b;
        }
    }
    return -1;
}

static void mem_line(int b, int j, const fm_mem_t *m)
{
    char t1[12], t2[12];
    OUT("m %d %lu shift %ld txtone %s rxtone %s %s step %lu %.8s\r\n", j + 1, (unsigned long)m->hz,
        (long)m->shift_hz, fm_tone_name(m->tone_tx, t1, sizeof t1), fm_tone_name(m->tone_rx, t2, sizeof t2),
        m->wide ? "wide" : "narrow", (unsigned long)fm_steps[m->step % FM_STEPS], m->name);
    (void)b;
}

/* fm mem put <band> <1-16> <hz> <shift> <txtone> <rxtone> wide|narrow <step Hz> [name ...] */
static const char *mem_put(const args_t *a)
{
    int b = band_arg(cmd_arg(a, 3)), i = atoi(cmd_arg(a, 4)) - 1;
    fm_mem_t m = {0};
    m.hz = (uint32_t)strtoul(cmd_arg(a, 5), NULL, 10);
    m.shift_hz = (int32_t)strtol(cmd_arg(a, 6), NULL, 10);
    const char *w = cmd_arg(a, 9);
    unsigned long st = strtoul(cmd_arg(a, 10), NULL, 10);
    m.step = FM_STEPS;
    for (int k = 0; k < FM_STEPS; k++) {
        m.step = fm_steps[k] == st ? (uint8_t)k : m.step;
    }
    if (a->argc < 11 || b < 0 || !fm_tone_parse(cmd_arg(a, 7), &m.tone_tx) || !fm_tone_parse(cmd_arg(a, 8), &m.tone_rx) ||
        (strcmp(w, "wide") && strcmp(w, "narrow"))) {
        return "fm mem put <10m|2m|70cm> <1-16> <hz> <shift> <txtone> <rxtone> wide|narrow <step Hz> [name]";
    }
    m.wide = w[0] == 'w';
    char name[FMMEM_NAME * 2 + 2] = "";
    for (int k = 11; k < a->argc; k++) { /* the name may have spaces */
        size_t n = strlen(name);
        snprintf(name + n, sizeof name - n, "%s%s", n ? " " : "", a->argv[k]);
    }
    return fmvfo_put(b, i, &m, name);
}

static int vfo_arg(const char *s)
{
    return !strcasecmp(s, "a") ? 0 : !strcasecmp(s, "b") ? 1 : -1;
}

static void show(void)
{
    fm_stat_t s = fm_stat();
    OUT("fm %s active %c squelch %u mic %u heard %c tx %s %lu Hz %lu ms%s%s\r\n", apps_running() == APP_FM ? "on" : "off",
        'a' + (cfg.fm.active & 1), cfg.fm.vfo[cfg.fm.active & 1].squelch, fmvfo_mic(), s.heard < 0 ? '-' : 'a' + s.heard,
        s.tx ? "on" : "off", (unsigned long)s.tx_hz, (unsigned long)s.tx_ms, s.err ? " err " : "", s.err ? s.err : "");
    static const char *const stn[FMV_STATES] = {"active", "mute", "off"};
    for (int v = 0; v < 2; v++) {
        const fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
        char t1[12], t2[12];
        OUT("fm %c %lu shift %ld txtone %s rxtone %s %s power %u step %lu squelch %u %s mem %d dbm %d noise %u open %u ant %u weak %u\r\n",
            'a' + v, (unsigned long)c->hz, (long)c->shift_hz, fm_tone_name(c->tone_tx, t1, sizeof t1),
            fm_tone_name(c->tone_rx, t2, sizeof t2), c->wide ? "wide" : "narrow", cfg.power,
            (unsigned long)fm_steps[c->step % FM_STEPS], c->squelch, stn[c->state % FMV_STATES], fmvfo_mem(v) + 1, s.dbm[v], s.noise[v], s.open[v],
            s.ant[v], s.weak[v]);
    }
}

/* fm                         the state
 * fm a|b [hz]                select the VFO, and tune it
 * fm a|b active|mute|off     its state
 * fm a|b shift <hz>          repeater offset (signed, 0 simplex)
 * fm a|b txtone|rxtone <t>   88.5 | D023N | D023I | off
 * fm a|b wide|narrow, fm a|b squelch 0-9, fm a|b step <Hz>, fm a|b power 0-2, fm squelch 0-9 (both), fm mic 1-9
 * fm ptt on|off, fm monitor on|off
 * fm mem [list] | mem store <1-16> | mem load <1-16> | mem del <1-16>  (the selected VFO's band)
 * fm mem list <band> | mem put <band> <1-16> <hz> <shift> <txtone> <rxtone> wide|narrow <step Hz> [name]
 *   | mem del <band> <1-16>  (any band: 10m, 2m, 70cm; the Workbench) */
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
            const char *why = fmvfo_set_hz(v, (uint32_t)strtoul(k, NULL, 10));
            if (why) {
                cmd_err(why);
                return;
            }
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
        } else if (!strcmp(k, "step")) {
            unsigned long st = strtoul(x, NULL, 10);
            int j = 0;
            while (j < FM_STEPS && fm_steps[j] != st) {
                j++;
            }
            if (j == FM_STEPS) {
                cmd_err("fm: step 1000|2500|5000|6250|10000|12500|20000|25000 (Hz)");
                return;
            }
            c->step = (uint8_t)j;
        } else if (!strcmp(k, "power") && x[0] >= '0' && x[0] <= '2') {
            cfg.power = (uint8_t)(x[0] - '0'); /* one TX power for the whole radio (Settings > TX power) */
        } else {
            cmd_err("fm a|b <hz> | active|mute|off | shift <hz> | txtone|rxtone <t> | wide|narrow | squelch 0-9 | step <Hz> | power 0-2");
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
        int sel = cfg.fm.active & 1, i = atoi(cmd_arg(a, 3)) - 1, b = fm_band_of(cfg.fm.vfo[sel].hz);
        int ab = band_arg(cmd_arg(a, 3)); /* list / del with a band: that band, not the selected VFO's */
        fm_mem_t m;
        if (!*k || !strcmp(k, "list")) {
            b = ab >= 0 ? ab : b;
            for (int j = 0; j < FMMEM_PER_BAND; j++) {
                if (fmmem_get(b, j, &m)) {
                    mem_line(b, j, &m);
                }
            }
        } else if (!strcmp(k, "put") || (!strcmp(k, "del") && ab >= 0)) {
            const char *why = k[0] == 'p' ? mem_put(a) : fmvfo_del(ab, atoi(cmd_arg(a, 4)) - 1);
            if (why) {
                cmd_err(why);
                return;
            }
        } else if (i < 0 || i >= FMMEM_PER_BAND) {
            cmd_err("fm mem store|load|del <1-16>");
            return;
        } else if (!strcmp(k, "store") || !strcmp(k, "del")) {
            const char *why = k[0] == 's' ? fmvfo_store(sel, i, cmd_arg(a, 4)) : fmvfo_delete(sel, i);
            if (why) {
                cmd_err(why);
                return;
            }
        } else if (!strcmp(k, "load")) {
            if (!fmvfo_load(sel, i)) {
                cmd_err("fm mem: empty");
                return;
            }
            fm_changed();
        } else {
            cmd_err("fm mem list [band] | store|load|del <1-16> [name] | put <band> <1-16> ... | del <band> <1-16>");
            return;
        }
    } else {
        cmd_err("fm [a|b ...] | squelch | mic | ptt | monitor | mem");
        return;
    }
    cmd_ok();
}

static const cmd_t cmds[] = {
    {"fm", cmd_fm, "[a|b <hz>|active|mute|off|shift <hz>|txtone|rxtone <t>|wide|narrow|squelch <0-9>|step <Hz>|power <0-2>] | squelch <0-9> | "
                   "mic <1-9> | ptt on|off | monitor on|off | mem list|store|load|del <n> [name] | mem list <band> | mem put <band> <n> <hz> <shift> <txtone> <rxtone> wide|narrow <step> [name] | mem del <band> <n>  the FM app"},
};
CMD_GROUP(cmd_group_fm, "FM", cmds);
