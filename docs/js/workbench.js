// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Workbench page: settings, FM memories, QSO log, console (the connection bar is in common.js).
// The radio's console does the work (src/services/console/cmd.c, src/apps/fm/fm_cmd.c): `get` and `set`, `fm`,
// `fm mem list|put|del <band>`, `log`, `log add|edit|del`. Older firmware lacks some: what it does not report is
// not shown.
'use strict';

const esc = (t) => String(t).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
let st = {}; // the radio's settings as last read (`get`)
const newConsole = () => 'fmactive' in st; // 1.0.0-rc1 and later: fm mem by band, log edit, every setting in get

// ---- tabs ----
for (const b of document.querySelectorAll('.tabs button')) {
  b.addEventListener('click', () => {
    for (const x of document.querySelectorAll('.tabs button')) x.setAttribute('aria-selected', x === b);
    for (const p of document.querySelectorAll('.panel')) p.classList.toggle('active', p.id === 'p-' + b.dataset.tab);
  });
}

// ---- console view ----
const con = $('console');
function conAdd(text, cls) {
  if ($('hidedec').checked && /^(D|S) \d\d:/.test(text)) return;
  const s = document.createElement('span');
  if (cls) s.className = cls;
  s.textContent = text + '\n';
  con.appendChild(s);
  while (con.childNodes.length > 2000) con.removeChild(con.firstChild);
  con.scrollTop = con.scrollHeight;
}
radio.onLine = (l) => conAdd(l, /^D \d/.test(l) ? 'rx' : '');
$('clearcon').onclick = () => { con.textContent = ''; };

async function sendCmd() {
  const c = $('cmd').value.trim();
  if (!c) return;
  $('cmd').value = '';
  conAdd('> ' + c, 'me');
  try {
    await radio.command(c, 10000);
  } catch (e) {
    conAdd(String(e.message || e), 'tx');
  }
}
$('send').onclick = sendCmd;
$('cmd').addEventListener('keydown', (e) => { if (e.key === 'Enter') sendCmd(); });

PocketFox.page = {
  needRadio: ['save', 'reload', 'adif', 'readlog', 'addqso', 'clearlog', 'cmd', 'send', 'mread', 'mcsv', 'mupl'],
  connected: (s) => { fillSettings(s); readFm(); },
  disconnected: () => { $('mupl-l').classList.add('off'); $('oldfw').hidden = true; },
};

// ---- settings: the radio's Settings menu, group by group (src/ui/ui.c menu_names) ----
// k: the `get` / `set` name; l: label; o: choices [value, text] (the values `get` reports); n: [min, max, step, unit]
// for a number; c: a check box (0 / 1); h: hint; cmd: the command when not `set k v`; only: shown only for the
// radio's settings when it says true (a setting whose values changed: one item per version, alt names its id).
const TOT = [[30, '30 s'], [60, '1 min'], [120, '2 min'], [180, '3 min'], [300, '5 min'], [600, '10 min']];
// after 1.0.0-rc1: the brightness in percent, sidetone levels 0-5, Ultimatic and Bug (`get` has cwswap from then)
const newer = (s) => 'cwswap' in s;
const older = (s) => !newer(s);
const SETTINGS = {
  'g-main': [
    { k: 'region', l: 'Region', o: [[1, 'IARU Region 1 (Europe, Africa, Middle East)'], [2, 'Region 2 (the Americas)'], [3, 'Region 3 (Asia, Pacific)']],
      h: 'The band plan: where the radio may transmit, and the repeater shifts.' },
    { k: 'power', l: 'TX power', o: [[0, 'Low'], [1, 'Medium'], [2, 'High (full)']],
      h: 'All modes. Levels come from the radio\'s own factory power table.' },
  ],
  'g-ft8': [
    { k: 'txhz', l: 'TX freq', n: [0, 2400, 25, 'Hz'], h: 'How far above the dial frequency you transmit (200-2400 Hz). 0 = pick a free spot automatically.' },
    { k: 'cq', l: 'CQ type', o: [[0, 'CQ'], [1, 'CQ DX'], [2, 'CQ POTA'], [3, 'CQ TEST']] },
    { k: 'cqslot', l: 'CQ slot', o: [[0, 'the next one'], [1, '1st (even)'], [2, '2nd (odd)']], h: 'Side key 2 switches it.' },
    { k: 'pick', l: 'Pick caller', o: [[0, 'best (distance and signal)'], [1, 'farthest'], [2, 'strongest'], [3, 'first decoded']],
      h: 'Who to answer when several stations answer your CQ at once.' },
    { k: 'autocq', l: 'After QSO', o: [[0, 'stop'], [1, 'call CQ again']], h: 'Applies to QSOs that answered your CQ.' },
    { k: 'autoseq', l: 'Auto reply', c: 'send the next message by itself' },
    { k: 'tot', l: 'Idle stop', o: [[0, 'off'], [2, '2 min'], [4, '4 min'], [6, '6 min'], [10, '10 min'], [15, '15 min'], [30, '30 min']],
      h: 'TX turns off after this long with no key press and no progress in a QSO.' },
  ],
  'g-cw': [
    { k: 'cwwpm', l: 'Speed', n: [5, 40, 1, 'WPM'], h: 'The keyer\'s speed, words a minute.' },
    { k: 'cwkeyer', l: 'Keyer', only: newer,
      o: [[1, 'Iambic B'], [2, 'Iambic A'], [4, 'Ultimatic'], [5, 'Bug (semi-automatic)'], [3, 'Straight key'], [0, 'off (the cable console stays on)']],
      h: 'A paddle on the radio\'s cable socket takes it over from the console. Ultimatic: when both paddles are held, ' +
        'the one pressed last repeats. Bug: the dit paddle sends dits, the dah paddle keys by hand.' },
    { k: 'cwkeyer', alt: '-old', l: 'Paddle', only: older,
      o: [[1, 'Iambic B'], [2, 'Iambic A'], [3, 'Straight key'], [0, 'off (the cable console stays on)']],
      h: 'A paddle on the radio\'s cable socket takes it over from the console.' },
    { k: 'cwswap', l: 'Paddle swap', c: 'dit and dah contacts swapped (a left-handed paddle)' },
    { k: 'sidetone', l: 'Sidetone', only: newer, o: [[0, 'off'], [1, '1 (quiet)'], [2, '2'], [3, '3'], [4, '4'], [5, '5 (loudest)']],
      h: 'Your key heard while sending.' },
    { k: 'sidetone', alt: '-old', l: 'Sidetone', only: older, o: [[1, 'off'], [2, 'low'], [0, 'medium'], [3, 'high']],
      h: 'Your key heard while sending.' },
    { k: 'cwfilter', l: 'Filter', o: [[500, '500 Hz'], [1000, '1000 Hz'], [1200, '1200 Hz'], [2200, '2200 Hz'], [3000, '3000 Hz']],
      h: 'The receive filter on HF; the waterfall shows it too. 2 m and 70 cm have none.' },
    { k: 'cwpitch', l: 'Pitch', n: [400, 800, 10, 'Hz'], h: 'The tone a station is heard at.' },
    { k: 'cwweight', l: 'Weight', n: [30, 70, 1, '%'], h: 'Dit length: 50 % is the standard.' },
    { k: 'cwtot', l: 'TOT', o: TOT, h: 'The longest single transmission.' },
  ],
  'g-fm': [
    { k: 'fmmic', l: 'Mic gain', n: [1, 9, 1, ''], h: 'Microphone level 1-9.', cmd: (v) => 'fm mic ' + v },
    { k: 'fmtot', l: 'TOT', o: TOT, h: 'The longest single transmission.' },
  ],
  'g-hf': [
    { k: 'hfssb', l: 'SSB filter', o: [[500, '500 Hz'], [1000, '1000 Hz'], [1200, '1200 Hz'], [2200, '2200 Hz'], [3000, '3000 Hz'], [4000, '4000 Hz']],
      h: 'USB and LSB. On the radio: UP / DOWN on the HF receiver\'s screen.' },
    { k: 'hfam', l: 'AM filter', o: [[1000, '1000 Hz'], [1800, '1800 Hz'], [2000, '2000 Hz'], [2500, '2500 Hz'], [3000, '3000 Hz'], [4000, '4000 Hz'], [6000, '6000 Hz']] },
  ],
  'g-gen': [
    { k: 'start', l: 'Start app', o: [[0, 'Home'], [1, 'the last app used'], [2, 'FT8'], [3, 'FT4'], [4, 'CW'], [5, 'FM'], [6, 'HF receiver']],
      h: 'The app the radio opens at power-on.' },
    { k: 'gps', l: 'GPS', o: [[0, 'off'], [1, 'time'], [2, 'time and locator']], h: 'The clock (and locator) from the radio\'s GPS.' },
    { k: 'timeauto', l: 'Follow signals', c: 'keep the clock in step from received FT8 signals',
      h: 'At most 1 s from a time set by the PC, GPS or hand.' },
    { k: 'signal', l: 'Signal', o: [[0, 'dBm'], [1, 'S units']], h: 'The signal level on the receive screens.' },
    { k: 'bat', l: 'Battery', o: [[0, 'percent'], [1, 'voltage']], h: 'In the top line.' },
    { k: 'light', l: 'Brightness', only: newer, o: [[10, '10 %'], [25, '25 %'], [50, '50 %'], [75, '75 %'], [100, '100 %']],
      h: 'The display backlight.' },
    { k: 'light', alt: '-old', l: 'Backlight', only: older, c: 'on' },
    { k: 'uart', l: 'Console log', c: 'print FT8 / FT4 decodes on the cable' },
  ],
  'g-ftrx': [
    { k: 'rx', l: 'Chip pref.', o: [[0, 'Si4732 (SSB)'], [1, 'BK4829 (DSB)']],
      h: 'The chip that receives FT8 / FT4 at 18-30 MHz (below: the Si4732; 2 m and 70 cm: the BK4829). Si4732: more sensitive, but its clock drifts after each of our transmissions. BK4829: about 2-3 dB more noise, steady.' },
    { k: 'drift', l: 'Drift fix', o: [[0, 'Costas'], [1, 'line'], [2, 'piecewise'], [3, 'off']],
      h: 'The Si4732\'s drift in each slot, taken out before decoding. Costas: from the sync patterns of all stations in the slot.' },
    { k: 'calauto', l: 'Calibration', o: [[0, 'off'], [2, 'start'], [3, '15 min'], [1, '30 min'], [4, '60 min']],
      h: 'Automatic: at start-up, 10 s after a band change, then every 15/30/60 min. Side key 1 held: now.' },
    { k: 'agc', l: 'RX gain', o: [[0, 'chip\'s AGC'], [1, 'per slot (test)']],
      h: 'The Si4732\'s gain for FT8 / FT4. Per slot: fixed through each slot, set between slots.' },
  ],
};
const ITEMS = Object.values(SETTINGS).flat();

function buildSettings() {
  for (const [g, items] of Object.entries(SETTINGS)) {
    const box = $(g);
    for (const it of items) {
      const id = 's-' + it.k + (it.alt || '');
      const lab = document.createElement('label');
      lab.htmlFor = id;
      lab.textContent = it.l;
      let ctl;
      if (it.o) {
        ctl = document.createElement('select');
        for (const [v, t] of it.o) ctl.add(new Option(t, String(v)));
      } else if (it.n) {
        ctl = document.createElement('span');
        const [min, max, step, unit] = it.n;
        ctl.innerHTML = `<input type="number" min="${min}" max="${max}" step="${step}"> ${esc(unit)}`;
      } else {
        ctl = document.createElement('span');
        ctl.innerHTML = `<input type="checkbox"> ${esc(it.c)}`;
      }
      const input = ctl.tagName === 'SELECT' ? ctl : ctl.querySelector('input');
      input.id = id;
      const hint = document.createElement('span');
      hint.className = 'hint';
      hint.textContent = it.h || '';
      it.rows = [lab, ctl, hint];
      it.input = input;
      box.append(lab, ctl, hint);
    }
  }
  for (const s of document.querySelectorAll('select.steps')) {
    for (const hz of STEPS) s.add(new Option(stepText(hz), String(hz)));
  }
}
const STEPS = [1000, 2500, 5000, 6250, 10000, 12500, 20000, 25000];
const stepText = (hz) => (hz / 1000) + 'k';

// ---- sub-tones: a kind (Off, CTCSS, DCS, DCS inverted) and its tone; the radio writes "Off", "88.5", "D023N",
// "D023I" (src/apps/fm/fmtone.c, the same lists) ----
const CTCSS = [67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8, 97.4, 100.0, 103.5, 107.2, 110.9,
  114.8, 118.8, 123.0, 127.3, 131.8, 136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9, 171.3, 173.8,
  177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5, 206.5, 210.7, 218.1, 225.7, 229.1, 233.6, 241.8,
  250.3, 254.1].map((t) => t.toFixed(1));
const DCS = ('023 025 026 031 032 036 043 047 051 053 054 065 071 072 073 074 114 115 116 122 125 131 132 134 143 ' +
  '145 152 155 156 162 165 172 174 205 212 223 225 226 243 244 245 246 251 252 255 261 263 265 266 271 274 306 ' +
  '311 315 325 331 332 343 346 351 356 364 365 371 411 412 413 423 431 432 445 446 452 454 455 462 464 465 466 ' +
  '503 506 516 523 526 532 546 565 606 612 624 627 631 632 654 662 664 703 712 723 731 732 734 743 754').split(' ');
const TONE_KINDS = [['off', 'Off'], ['ctcss', 'CTCSS'], ['dcsn', 'DCS'], ['dcsi', 'DCS inv.']];

function toneSplit(t) {
  const m = /^D(\d{3})([NI]?)$/i.exec(t || '');
  if (m) return [m[2].toUpperCase() === 'I' ? 'dcsi' : 'dcsn', m[1]];
  return CTCSS.includes(Number(t).toFixed(1)) ? ['ctcss', Number(t).toFixed(1)] : ['off', ''];
}
function toneOptions(kind, v) {
  if (kind === 'off') return '';
  const list = kind === 'ctcss' ? CTCSS : DCS;
  return list.map((x) => `<option value="${x}"${x === v ? ' selected' : ''}>${kind === 'ctcss' ? x + ' Hz' : x}</option>`).join('');
}
// the two selects of a sub-tone, in a <span class="tone ...">
function toneHtml(cls, t, id) {
  const [kind, v] = toneSplit(t);
  return `<span class="tone ${cls}"${id ? ` id="${id}"` : ''}><select class="tk" aria-label="Kind">` +
    TONE_KINDS.map(([k, l]) => `<option value="${k}"${k === kind ? ' selected' : ''}>${l}</option>`).join('') +
    `</select><select class="tv" aria-label="Tone"${kind === 'off' ? ' hidden' : ''}>${toneOptions(kind, v)}</select></span>`;
}
function toneGet(el) {
  const k = el.querySelector('.tk').value;
  const v = el.querySelector('.tv').value;
  return k === 'off' ? 'Off' : k === 'ctcss' ? v : `D${v}${k === 'dcsi' ? 'I' : 'N'}`;
}
function toneSet(el, t) { el.outerHTML = toneHtml(el.className.replace(/^tone ?/, ''), t, el.id); }
for (const el of document.querySelectorAll('span.tone[id]')) toneSet(el, 'Off');
document.addEventListener('change', (e) => {
  if (!e.target.matches('.tone .tk')) return;
  const tv = e.target.parentNode.querySelector('.tv');
  tv.innerHTML = toneOptions(e.target.value, e.target.value === 'ctcss' ? '88.5' : '023');
  tv.hidden = e.target.value === 'off';
});

const valueOf = (it) => (it.input.type === 'checkbox' ? (it.input.checked ? '1' : '0') : String(it.input.value));

const BAND_NAMES = ['17m', '15m', '12m', '10m', '160m', '80m', '60m', '40m', '30m', '20m'];

function fillSettings(s) {
  st = s;
  for (const it of ITEMS) {
    const have = it.k in s && (!it.only || it.only(s));
    it.shown = have;
    for (const el of it.rows) el.hidden = !have;
    if (!have) continue;
    if (it.input.type === 'checkbox') it.input.checked = s[it.k] === '1';
    else it.input.value = s[it.k];
    it.loaded = valueOf(it);
  }
  for (const id of ['d-cw', 'd-fm', 'd-hf']) {
    $(id).hidden = ![...$(id).querySelectorAll('.fields > label')].some((l) => !l.hidden);
  }
  // before 1.0.0-rc1: no `log add` / `log edit`, no `fm mem` by band; say so, send nothing it does not know
  const nw = newConsole();
  $('addqso').hidden = !nw;
  const ver = ((s.fw || '').match(/\d+\.\d+\.\d+\S*/) || ['an older version'])[0];
  $('oldfw').hidden = nw;
  $('oldfw').innerHTML = nw ? '' : `<b>This radio runs PocketFox ${esc(ver)}, an older version.</b> The Workbench shows ` +
    'only what that version has. Editing the FM memories and QSOs, adding a QSO, and the CW, FM and HF receiver ' +
    'settings need PocketFox 1.0.0-rc1 or newer: update it on the <a href="install.html">Install</a> page.';
  for (const el of document.querySelectorAll('.newfw')) el.hidden = !nw;
  for (const id of ['mread', 'mcsv', 'mupl']) $(id).disabled = !nw;
  $('mupl-l').classList.toggle('off', !nw);
  $('mmsg').textContent = nw ? '' : 'Editing the FM memories needs PocketFox 1.0.0-rc1 or newer on the radio.';
  $('s-call').value = s.call || '';
  $('s-grid').value = s.grid || '';
  // the band by name: 1.0.0-rc1 on says it (bandname); before, by number: 17-10 m 0-3, then (0.9.1 on, with GPS)
  // 160-20 m 4-9 and Custom 10; before 0.9.1, Custom was 4
  if (s.bandname) {
    $('s-band').value = s.bandname;
  } else {
    const n = Number(s.band);
    const c = n - ('gps' in s ? 10 : 4);
    $('s-band').value = c >= 0 && c < 4 ? 'custom' + (c + 1) : BAND_NAMES[n] || '10m';
  }
  $('s-freq').value = s.freq;
  for (const i of [2, 3, 4]) $('s-custom' + i).value = s['custom' + i] || 0;
  // Custom 2-4, 2 m and 70 cm only on firmware that has them
  for (const el of document.querySelectorAll('.c4')) el.hidden = !('custom2' in s);
  freqHint();
  st.loadedBand = bandState();
}

const bandState = () => [$('s-band').value, $('s-freq').value, $('s-custom2').value, $('s-custom3').value,
  $('s-custom4').value].join(',');

const HAM = [[18068, 18168], [21000, 21450], [24890, 24990], [28000, 29700]];
function freqHint() {
  const f = Number($('s-freq').value);
  if (!f) {
    $('freqhint').textContent = '0: not used.';
    return;
  }
  const inHam = HAM.some(([a, b]) => f + 0.2 >= a && f + 3 <= b);
  let t = '1 800 - 30 000 kHz. ';
  if (f < 18000) {
    $('freqhint').textContent = t + 'Below 18 MHz: receive only.';
    return;
  }
  t += inHam ? 'Inside an amateur band: receive and transmit.' : 'Outside the amateur bands: receive only.';
  $('freqhint').textContent = t;
}
$('s-freq').addEventListener('input', freqHint);
for (const el of document.querySelectorAll('.c4')) el.hidden = true;

// ---- FM VFOs (`fm`: "fm a <hz> shift <hz> txtone <t> rxtone <t> wide|narrow power <p> step <hz> squelch <n> ...") ----
const FMF = ['hz', 'squelch', 'shift', 'txtone', 'rxtone', 'wide', 'step'];
let fmLoaded = null;

function fmParse(lines) {
  const out = {};
  for (const l of lines) {
    const w = l.split(/\s+/);
    if (w[0] !== 'fm' || (w[1] !== 'a' && w[1] !== 'b')) continue;
    const at = (k) => (w.includes(k) ? w[w.indexOf(k) + 1] : '');
    out[w[1]] = { hz: Number(w[2]), shift: Number(at('shift')), txtone: at('txtone'), rxtone: at('rxtone'),
      wide: w.includes('wide') ? 'wide' : 'narrow', step: at('step'), squelch: at('squelch') };
  }
  return out;
}

const fmShown = (v, f, x) => (f === 'hz' ? (x / 1e6).toFixed(4) : f === 'shift' ? (x / 1e6).toFixed(4) : String(x));
const fmInput = (v, f) => $(`f${v}-${f}`);
const fmGet = (v, f) => (f.endsWith('tone') ? toneGet(fmInput(v, f)) : fmInput(v, f).value.trim());
const fmSet = (v, f, x) => (f.endsWith('tone') ? toneSet(fmInput(v, f), x) : (fmInput(v, f).value = x));

async function readFm() {
  $('fmvfo').hidden = true;
  fmLoaded = null;
  if (!newConsole()) return;
  try {
    const p = fmParse(await radio.command('fm'));
    if (!p.a || !p.b) return;
    fmLoaded = {};
    for (const v of ['a', 'b']) {
      for (const f of FMF) {
        fmSet(v, f, fmShown(v, f, p[v][f]));
        fmLoaded[v + f] = fmGet(v, f);
      }
    }
    $('fmvfo').hidden = false;
  } catch (e) {
    // an older FM command: the table stays hidden
  }
}

// the commands for what changed in the VFO table: the frequency first (it sets the band's usual shift)
function fmCommands() {
  const cmds = [];
  if (!fmLoaded) return cmds;
  for (const v of ['a', 'b']) {
    for (const f of FMF) {
      const x = fmGet(v, f);
      if (x === fmLoaded[v + f]) continue;
      if (f === 'hz') cmds.push(`fm ${v} ${Math.round(Number(x) * 1e6)}`);
      else if (f === 'shift') cmds.push(`fm ${v} shift ${Math.round(Number(x) * 1e6)}`);
      else if (f === 'wide') cmds.push(`fm ${v} ${x}`);
      else cmds.push(`fm ${v} ${f} ${x || 'off'}`);
    }
  }
  if (cmds.length) cmds.push('fm ' + (st.fmactive || 'a')); // `fm a ...` selects that VFO: the one selected back
  return cmds;
}

$('reload').onclick = async () => {
  try {
    fillSettings(await radio.settings());
    await readFm();
    $('savemsg').textContent = '';
  } catch (e) { alert(e.message); }
};

$('save').onclick = async () => {
  const call = $('s-call').value.trim().toUpperCase();
  const grid = $('s-grid').value.trim().toUpperCase();
  if (call && !/^[A-Z0-9/]{3,10}$/.test(call)) return alert('Callsign: letters, digits and /, 3-10 characters.');
  if (grid && !/^[A-R]{2}[0-9]{2}([A-X]{2})?$/.test(grid)) return alert('Locator: 4 or 6 characters like JO90 or JO90AB.');
  const cmds = [];
  if (call !== (st.call || '')) cmds.push('set call ' + (call || '-'));
  if (grid !== (st.grid || '')) cmds.push('set grid ' + (grid || '-'));
  for (const it of ITEMS) {
    if (!it.shown || valueOf(it) === it.loaded) continue;
    cmds.push(it.cmd ? it.cmd(valueOf(it)) : `set ${it.k} ${valueOf(it)}`);
  }
  if (bandState() !== st.loadedBand) {
    const freq = Number($('s-freq').value);
    const free1 = newer(st); // Custom 1 may be cleared too (0: not used)
    if (!((free1 && freq === 0) || (freq >= 1800 && freq <= 30000))) {
      return alert(free1 ? 'Custom 1: 0 (not used) or 1800 to 30000 kHz.' : 'Custom 1: 1800 to 30000 kHz (TX from 18000).');
    }
    const many = 'custom2' in st; // firmware with Custom 2-4
    const custom = [2, 3, 4].map((i) => Number($('s-custom' + i).value));
    if (many && custom.some((f) => f !== 0 && !(f >= 1800 && f <= 30000))) {
      return alert('Custom 2-4: 0 (not used) or 1800 to 30000 kHz.');
    }
    const band = $('s-band').value;
    const used = band.startsWith('custom') ? Number(band.slice(6)) : 0;
    if ((used > 1 && (!many || custom[used - 2] === 0)) || (used === 1 && !freq)) {
      return alert(`Custom ${used} is not set: give it a frequency.`);
    }
    // Custom 1-4 first, then the band, then those cleared (the one in use is never cleared)
    if (freq) cmds.push('set freq ' + freq);
    if (many) custom.forEach((f, i) => f && cmds.push(`set custom${i + 2} ${f}`));
    cmds.push('band ' + (many || !used ? band : 'custom'));
    if (many) custom.forEach((f, i) => f || cmds.push(`set custom${i + 2} 0`));
    if (!freq) cmds.push('set freq 0');
  }
  cmds.push(...fmCommands());
  if (!cmds.length) {
    $('savemsg').textContent = 'Nothing changed.';
    return;
  }
  cmds.push('save');
  $('savemsg').textContent = 'Saving...';
  try {
    for (const c of cmds) {
      // clearing the Custom the radio is just leaving: refused until the band change is done, so try again
      for (let k = 0; ; k++) {
        try {
          await radio.command(c);
          break;
        } catch (e) {
          if (!/^set (custom\d|freq) 0$/.test(c) || k >= 10) throw e;
          await new Promise((r) => setTimeout(r, 300));
        }
      }
    }
    $('savemsg').textContent = `Saved (${cmds.length - 1} change${cmds.length === 2 ? '' : 's'}).`;
  } catch (e) {
    $('savemsg').textContent = 'Not saved: ' + e.message.replace(/^.*?: ERR ?/, '');
  }
  fillSettings(await radio.settings());
  await readFm();
};

// ---- FM memories (`fm mem list <band>`: "m <n> <hz> shift <hz> txtone <t> rxtone <t> wide|narrow step <hz> <name>") ----
const DEF_STEP = { '2m': 12500, '70cm': 12500, '10m': 10000 };
let mem = []; // the rows as read: { n, hz, shift, tx, rx, width, step, name } or null (empty)

function memParse(lines) {
  const out = Array(16).fill(null);
  for (const l of lines) {
    const w = l.split(/\s+/);
    if (w[0] !== 'm' || w.length < 12) continue;
    const n = Number(w[1]);
    if (n >= 1 && n <= 16) {
      out[n - 1] = { hz: Number(w[2]), shift: Number(w[4]), tx: w[6], rx: w[8], width: w[9], step: Number(w[11]),
        name: w.slice(12).join(' ') };
    }
  }
  return out;
}

async function memRead(band) {
  return memParse(await radio.command('fm mem list ' + band, 10000));
}

function memRow(i, m) {
  const b = $('mb').value;
  const v = m || { hz: 0, shift: 0, tx: 'Off', rx: 'Off', width: 'narrow', step: DEF_STEP[b], name: '' };
  const steps = STEPS.map((hz) => `<option value="${hz}"${hz === v.step ? ' selected' : ''}>${stepText(hz)}</option>`).join('');
  return `<tr data-i="${i}"><td>${i + 1}</td>` +
    `<td><input type="number" step="0.0001" class="m-hz" value="${m ? (v.hz / 1e6).toFixed(4) : ''}"></td>` +
    `<td><input type="number" step="0.0125" class="m-shift" value="${(v.shift / 1e6).toFixed(4)}"></td>` +
    `<td>${toneHtml('m-tx', v.tx)}</td><td>${toneHtml('m-rx', v.rx)}</td>` +
    `<td><select class="m-width"><option value="narrow">12.5k</option><option value="wide"${v.width === 'wide' ? ' selected' : ''}>25k</option></select></td>` +
    `<td><select class="m-step">${steps}</select></td>` +
    `<td><input type="text" maxlength="8" class="m-name" value="${esc(v.name)}"></td>` +
    `<td class="nowrap"><button class="btn small" data-act="save">Save</button> ` +
    `<button class="btn danger small" data-act="del"${m ? '' : ' disabled'}>Delete</button></td></tr>`;
}

function memShow() {
  $('mtable').innerHTML = '<table class="edit mem"><tr><th>No.</th><th>Frequency, MHz</th><th>Shift, MHz</th><th>Sub-tone TX</th>' +
    '<th>Sub-tone RX</th><th>Width</th><th>Step</th><th>Name</th><th></th></tr>' +
    mem.map((m, i) => memRow(i, m)).join('') + '</table>';
}

function memNeedNew() {
  if (newConsole()) return false;
  $('mmsg').textContent = 'Editing the FM memories needs PocketFox 1.0.0-rc1 or newer on the radio.';
  return true;
}

$('mread').onclick = async () => {
  if (memNeedNew()) return;
  try {
    mem = await memRead($('mb').value);
    memShow();
    $('mmsg').textContent = `${mem.filter(Boolean).length} memories on ${$('mb').value}.`;
  } catch (e) { $('mmsg').textContent = e.message; }
};
$('mb').onchange = () => { $('mtable').innerHTML = ''; $('mmsg').textContent = ''; if (radio.connected && newConsole()) $('mread').onclick(); };

const memName = (s) => s.toUpperCase().replace(/[^ A-Z0-9\-/.]/g, '').slice(0, 8).trimEnd();

async function memPut(band, n, m) {
  const cmd = `fm mem put ${band} ${n} ${Math.round(m.mhz * 1e6)} ${Math.round(m.shiftMhz * 1e6)} ${m.tx || 'Off'} ` +
    `${m.rx || 'Off'} ${m.width} ${m.step}${m.name ? ' ' + m.name : ''}`;
  await radio.command(cmd, 10000);
}

$('mtable').onclick = async (ev) => {
  const b = ev.target.closest('button[data-act]');
  if (!b) return;
  const tr = b.closest('tr');
  const i = Number(tr.dataset.i);
  const band = $('mb').value;
  const q = (c) => tr.querySelector(c).value.trim();
  try {
    if (b.dataset.act === 'del') {
      if (!confirm(`Delete memory ${i + 1} on ${band}?`)) return;
      await radio.command(`fm mem del ${band} ${i + 1}`, 10000);
    } else {
      if (!q('.m-hz')) return alert('Give the memory a frequency.');
      await memPut(band, i + 1, { mhz: Number(q('.m-hz')), shiftMhz: Number(q('.m-shift') || 0), tx: toneGet(tr.querySelector('.m-tx')),
        rx: toneGet(tr.querySelector('.m-rx')), width: q('.m-width'), step: q('.m-step'), name: memName(q('.m-name')) });
    }
    mem = await memRead(band);
    memShow();
    $('mmsg').textContent = b.dataset.act === 'del' ? `Memory ${i + 1} deleted.` : `Memory ${i + 1} saved.`;
  } catch (e) {
    $('mmsg').textContent = `Memory ${i + 1}: ` + e.message.replace(/^.*?: ERR ?/, '');
  }
};

const CSV_HEAD = 'band,no,mhz,shift_mhz,tx_tone,rx_tone,width,step_hz,name';
$('mcsv').onclick = async () => {
  if (memNeedNew()) return;
  try {
    const rows = [CSV_HEAD];
    for (const band of ['2m', '70cm', '10m']) {
      (await memRead(band)).forEach((m, i) => {
        if (m) rows.push([band, i + 1, (m.hz / 1e6).toFixed(5), (m.shift / 1e6).toFixed(5), m.tx, m.rx, m.width, m.step, `"${m.name}"`].join(','));
      });
    }
    download(`pocketfox-fm-memories-${stamp()}.csv`, rows.join('\n') + '\n', 'text/csv');
    $('mmsg').textContent = `${rows.length - 1} memories downloaded.`;
  } catch (e) { $('mmsg').textContent = e.message; }
};

$('mupl').onchange = async () => {
  const f = $('mupl').files[0];
  $('mupl').value = '';
  if (!f || memNeedNew()) return;
  const lines = (await f.text()).split(/\r?\n/).filter((l) => l.trim() && !l.startsWith('band,'));
  if (!confirm(`Write ${lines.length} memories from ${f.name} to the radio? Memories with the same band and number are replaced.`)) return;
  let ok = 0;
  const bad = [];
  for (const l of lines) {
    const c = l.match(/("[^"]*"|[^,]*)(,|$)/g).map((x) => x.replace(/,$/, '').replace(/^"|"$/g, ''));
    try {
      if (!['2m', '70cm', '10m'].includes(c[0])) throw new Error('band');
      await memPut(c[0], Number(c[1]), { mhz: Number(c[2]), shiftMhz: Number(c[3] || 0), tx: c[4], rx: c[5],
        width: c[6] === 'wide' ? 'wide' : 'narrow', step: c[7], name: memName(c[8] || '') });
      ok++;
    } catch (e) {
      bad.push(`${c[0]} ${c[1]}: ${e.message.replace(/^.*?: ERR ?/, '')}`);
    }
  }
  $('mmsg').textContent = `${ok} memories written.` + (bad.length ? ' Not written: ' + bad.join('; ') : '');
  if (newConsole()) $('mread').onclick();
};
$('mupl-l').onclick = (e) => { if ($('mupl').disabled) e.preventDefault(); };

// ---- QSO log ("Q <no> <YYYYMMDD|unknown> <HHMMSS|------> <call> <loc|-> <sent|--> <rcvd|--> <MHz> <mode>
// <my call|-> <my loc|->"; the mode from 1.0.0-rc1, my call and locator later in 1.0.0-rc1) ----
const MODES = ['FT8', 'FT4', 'CW', 'SSB', 'FM', 'AM', 'RTTY', 'PSK31', 'JT65', 'SSTV'];
let qsos = [];

function logParse(lines) {
  return lines.filter((l) => l.startsWith('Q ')).map((r) => {
    const [, no, d, t, call, grid, sent, got, f, mode, my, myg] = r.split(/\s+/);
    return { no, date: d === 'unknown' ? '' : `${d.slice(0, 4)}-${d.slice(4, 6)}-${d.slice(6, 8)}`,
      time: /^\d{6}$/.test(t) ? `${t.slice(0, 2)}:${t.slice(2, 4)}:${t.slice(4, 6)}` : '', call, grid: grid === '-' ? '' : grid,
      sent: sent === '--' ? '' : sent, got: got === '--' ? '' : got, mhz: f || '', mode: mode || 'FT8',
      my: my === '-' ? '' : my || '', myg: myg === '-' ? '' : myg || '', hasMy: my !== undefined };
  });
}

const myCols = () => (qsos.length ? qsos.some((q) => q.hasMy) : newConsole());
const logHead = () => '<table class="edit log"><tr><th>No.</th><th>Date</th><th>Time UTC</th><th>Call</th><th>Locator</th>' +
  '<th>Sent</th><th>Rcvd</th><th>MHz</th><th>Mode</th>' + (myCols() ? '<th>My call</th><th>My loc.</th>' : '') + '<th></th></tr>';

function logShow() {
  if (!qsos.length) { $('logtable').innerHTML = '<p>The log is empty.</p>'; return; }
  const edit = newConsole();
  let h = logHead();
  for (const q of qsos) {
    h += `<tr data-no="${esc(q.no)}"><td>${esc(q.no)}</td><td>${q.date || 'unknown'}</td><td>${q.time.slice(0, 5)}</td>` +
      `<td><b>${esc(q.call)}</b></td><td>${esc(q.grid)}</td><td>${esc(q.sent)}</td><td>${esc(q.got)}</td>` +
      `<td>${esc(q.mhz)}</td><td>${esc(q.mode)}</td>` +
      (myCols() ? `<td>${esc(q.my)}</td><td>${esc(q.myg)}</td>` : '') + '<td class="nowrap">' +
      (edit ? '<button class="btn small secondary" data-act="edit">Edit</button> ' : '') +
      '<button class="btn danger small" data-act="del">Delete</button></td></tr>';
  }
  $('logtable').innerHTML = h + '</table>';
}

async function logRead() {
  qsos = logParse(await radio.command('log', 30000));
  logShow();
}

// the form row for a QSO: an edit (q) or a new one (null)
function qsoForm(q) {
  const now = new Date().toISOString();
  const v = q || { call: '', grid: '', mode: 'FT8', mhz: '', sent: '', got: '', date: now.slice(0, 10), time: now.slice(11, 19),
    my: st.call || '', myg: (st.grid || '').slice(0, 4) };
  const modes = MODES.map((m) => `<option${m === v.mode ? ' selected' : ''}>${m}</option>`).join('');
  return `<td>${q ? esc(q.no) : 'new'}</td>` +
    `<td><input type="date" class="q-date" value="${v.date}"></td><td><input type="time" step="1" class="q-time" value="${v.time}"></td>` +
    `<td><input type="text" class="q-call" maxlength="11" value="${esc(v.call)}"></td>` +
    `<td><input type="text" class="q-grid" maxlength="6" value="${esc(v.grid)}"></td>` +
    `<td><input type="text" class="q-sent" maxlength="3" value="${esc(v.sent)}"></td>` +
    `<td><input type="text" class="q-got" maxlength="3" value="${esc(v.got)}"></td>` +
    `<td><input type="number" step="0.000001" class="q-mhz" value="${esc(v.mhz)}"></td>` +
    `<td><select class="q-mode">${modes}</select></td>` +
    (myCols() ? `<td><input type="text" class="q-my" maxlength="11" value="${esc(v.my)}"></td>` +
      `<td><input type="text" class="q-myg" maxlength="4" value="${esc(v.myg)}"></td>` : '') +
    `<td class="nowrap"><button class="btn small" data-act="${q ? 'store' : 'add'}">Save</button> ` +
    '<button class="btn small secondary" data-act="cancel">Cancel</button></td>';
}

// `log edit` fields for what changed (the mode first: the reports are read in its terms)
function qsoEdits(tr, q) {
  const g = (c) => tr.querySelector(c).value.trim();
  const ed = [];
  const mode = g('.q-mode');
  if (mode !== q.mode) ed.push('mode ' + mode.toLowerCase());
  if (g('.q-call').toUpperCase() !== q.call) ed.push('call ' + g('.q-call').toUpperCase());
  if (g('.q-grid').toUpperCase() !== q.grid) ed.push('loc ' + (g('.q-grid') || '-'));
  if (g('.q-mhz') !== q.mhz && Number(g('.q-mhz')) !== Number(q.mhz)) ed.push('khz ' + (Number(g('.q-mhz')) * 1000).toFixed(3));
  if (g('.q-sent') !== q.sent || mode !== q.mode) ed.push('sent ' + (g('.q-sent') || '-'));
  if (g('.q-got') !== q.got || mode !== q.mode) ed.push('rcvd ' + (g('.q-got') || '-'));
  if (tr.querySelector('.q-my')) {
    if (g('.q-my').toUpperCase() !== q.my && g('.q-my')) ed.push('mycall ' + g('.q-my').toUpperCase());
    if (g('.q-myg').toUpperCase() !== q.myg) ed.push('myloc ' + (g('.q-myg') || '-'));
  }
  const date = g('.q-date');
  const time = g('.q-time').length === 5 ? g('.q-time') + ':00' : g('.q-time');
  if (date !== q.date || time !== q.time) {
    ed.push(date && time ? `time ${date.replace(/-/g, '')} ${time.replace(/:/g, '')}` : 'time -');
  }
  return ed;
}

$('logtable').onclick = async (ev) => {
  const b = ev.target.closest('button[data-act]');
  if (!b) return;
  const tr = b.closest('tr');
  const act = b.dataset.act;
  const q = qsos.find((x) => x.no === tr.dataset.no);
  try {
    if (act === 'cancel') { logShow(); return; }
    if (act === 'edit') { tr.innerHTML = qsoForm(q); return; }
    if (act === 'del') {
      if (!confirm(`Delete the QSO with ${q.call} (no. ${q.no}) from the radio's log? It cannot be brought back.`)) return;
      await radio.command('log del ' + q.no, 10000);
      $('logmsg').textContent = `QSO no. ${q.no} deleted.`;
    } else if (act === 'store') {
      const ed = qsoEdits(tr, q);
      if (!ed.length) { logShow(); return; }
      const out = await radio.command(`log edit ${q.no} ${ed.join(' ')}`, 10000);
      $('logmsg').textContent = out.find((l) => l.startsWith('log edited')) || 'Saved.';
    } else if (act === 'add') {
      const g = (c) => tr.querySelector(c).value.trim();
      if (!g('.q-call') || !g('.q-mhz')) return alert('A QSO needs at least the call and the frequency.');
      const out = await radio.command(`log add ${g('.q-call').toUpperCase()} ${g('.q-mode').toLowerCase()} ${(Number(g('.q-mhz')) * 1000).toFixed(3)} ` +
        `${g('.q-sent') || '-'} ${g('.q-got') || '-'} ${g('.q-grid')}`.trim(), 10000);
      const no = ((out.find((l) => l.startsWith('log added')) || '').match(/no\. (\d+)/) || [])[1];
      const date = g('.q-date');
      const time = g('.q-time').length === 5 ? g('.q-time') + ':00' : g('.q-time');
      // the date and time, and my call and locator when not the radio's own: an edit of the new QSO
      const ed = date && time ? [`time ${date.replace(/-/g, '')} ${time.replace(/:/g, '')}`] : [];
      if (tr.querySelector('.q-my')) {
        if (g('.q-my') && g('.q-my').toUpperCase() !== (st.call || '')) ed.push('mycall ' + g('.q-my').toUpperCase());
        if (g('.q-myg').toUpperCase() !== (st.grid || '').slice(0, 4)) ed.push('myloc ' + (g('.q-myg') || '-'));
      }
      if (no && ed.length) await radio.command(`log edit ${no} ${ed.join(' ')}`, 10000);
      $('logmsg').textContent = 'QSO added.';
    }
    await logRead();
  } catch (e) {
    $('logmsg').textContent = e.message.replace(/^.*?: ERR ?/, 'Not saved: ');
  }
};

$('readlog').onclick = async () => {
  try { await logRead(); $('logmsg').textContent = `${qsos.length} QSO${qsos.length === 1 ? '' : 's'}.`; } catch (e) { alert(e.message); }
};

$('addqso').onclick = async () => {
  try {
    if (!qsos.length) await logRead();
    if (!$('logtable').querySelector('table')) $('logtable').innerHTML = logHead() + '</table>';
    const tr = document.createElement('tr');
    tr.innerHTML = qsoForm(null);
    $('logtable').querySelector('tr').after(tr);
  } catch (e) { alert(e.message); }
};

$('adif').onclick = async () => {
  try {
    const lines = await radio.command('log adif', 30000);
    const keep = lines.filter((l) => l.startsWith('ADIF export') || l.includes('<EOH>') || l.includes('<EOR>'));
    const n = keep.filter((l) => l.includes('<EOR>')).length;
    download(`pocketfox-${stamp()}.adi`, keep.join('\n') + '\n');
    $('logmsg').textContent = `${n} QSO${n === 1 ? '' : 's'} downloaded.`;
  } catch (e) { alert(e.message); }
};

$('clearlog').onclick = async () => {
  if (!confirm('Erase every QSO in the radio\'s log? Download the ADIF first if you need it.')) return;
  try {
    await radio.command('log clear yes', 10000);
    qsos = [];
    $('logtable').innerHTML = '<p>The log is erased.</p>';
  } catch (e) { alert(e.message); }
};

buildSettings();
