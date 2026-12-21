// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Workbench page: settings, QSO log, console (the connection bar is in common.js).
'use strict';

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
  needRadio: ['save', 'reload', 'adif', 'readlog', 'clearlog', 'cmd', 'send'],
  connected: (st) => fillSettings(st),
};

// ---- settings ----
const fields = {
  call: 's-call', grid: 's-grid', band: 's-band', freq: 's-freq', power: 's-power', txhz: 's-txhz', cq: 's-cq',
  pick: 's-pick', autocq: 's-autocq', tot: 's-tot', autoseq: 's-autoseq', calauto: 's-calauto',
  timeauto: 's-timeauto', light: 's-light', speaker: 's-speaker', signal: 's-signal', bat: 's-bat', uart: 's-uart',
  gps: 's-gps', cqslot: 's-cqslot', agc: 's-agc', rx: 's-rx', drift: 's-drift', custom2: 's-custom2',
  custom3: 's-custom3', custom4: 's-custom4',
};

const BAND_NAMES = ['17m', '15m', '12m', '10m', '160m', '80m', '60m', '40m', '30m', '20m'];

function fillSettings(s) {
  $('s-bat').disabled = !('bat' in s); // firmware before 0.9.1 has no battery setting
  $('s-speaker').disabled = !('speaker' in s); // nor a speaker setting
  $('s-signal').disabled = !('signal' in s); // nor a signal scale
  $('s-gps').disabled = !('gps' in s); // nor GPS
  $('s-cqslot').disabled = !('cqslot' in s); // firmware before 0.9.4 has no CQ slot
  $('s-agc').disabled = !('agc' in s); // nor an RX gain setting
  $('s-rx').disabled = !('rx' in s); // nor a receiver choice
  $('s-drift').disabled = !('drift' in s); // nor a drift fix
  for (const [k, id] of Object.entries(fields)) {
    const el = $(id);
    if (!(k in s)) continue;
    if (el.type === 'checkbox') el.checked = s[k] === '1';
    else el.value = s[k];
  }
  // the band by name: 0.9.6 on says it (bandname); before, by number: 17-10 m 0-3, then (0.9.1 on, with GPS)
  // 160-20 m 4-9 and Custom 10; before 0.9.1, Custom was 4
  if (s.bandname) {
    $('s-band').value = s.bandname;
  } else {
    const n = Number(s.band);
    const c = n - ('gps' in s ? 10 : 4);
    $('s-band').value = c >= 0 && c < 4 ? 'custom' + (c + 1) : BAND_NAMES[n] || '10m';
  }
  // Custom 2-4 only on firmware that has them
  for (const el of document.querySelectorAll('.c4')) el.hidden = !('custom2' in s);
  freqHint();
}

const HAM = [[18068, 18168], [21000, 21450], [24890, 24990], [28000, 29700]];
function freqHint() {
  const f = Number($('s-freq').value);
  const inHam = HAM.some(([a, b]) => f + 0.2 >= a && f + 3 <= b);
  let t = '1 800 - 30 000 kHz. ';
  if (f < 18000) {
    $('freqhint').textContent = t + 'Below 18 MHz: receive only, and untested.';
    return;
  }
  if (f < 24000) t += 'Below 24 MHz is untested (the radio\'s HF path is built for 12 m and 10 m). ';
  t += inHam ? 'Inside an amateur band: receive and transmit.' : 'Outside the amateur bands: receive only.';
  $('freqhint').textContent = t;
}
$('s-freq').addEventListener('input', freqHint);
for (const el of document.querySelectorAll('.c4')) el.hidden = true;

$('reload').onclick = async () => {
  try { fillSettings(await radio.settings()); $('savemsg').textContent = ''; } catch (e) { alert(e.message); }
};

$('save').onclick = async () => {
  const call = $('s-call').value.trim().toUpperCase();
  const grid = $('s-grid').value.trim().toUpperCase();
  if (call && !/^[A-Z0-9/]{3,11}$/.test(call)) return alert('Callsign: letters, digits and /, 3-11 characters.');
  if (grid && !/^[A-R]{2}[0-9]{2}$/.test(grid)) return alert('Locator: 4 characters like JO90.');
  const freq = Number($('s-freq').value);
  if (!(freq >= 1800 && freq <= 30000)) return alert('Custom frequency: 1800 to 30000 kHz (TX from 18000).');
  const many = !$('s-custom2').closest('span').hidden; // firmware with Custom 2-4
  const custom = [2, 3, 4].map((i) => Number($('s-custom' + i).value));
  if (many && custom.some((f) => f !== 0 && !(f >= 1800 && f <= 30000))) {
    return alert('Custom 2-4: 0 (not used) or 1800 to 30000 kHz.');
  }
  const band = $('s-band').value;
  const used = band.startsWith('custom') ? Number(band.slice(6)) : 0;
  if (used > 1 && (!many || custom[used - 2] === 0)) return alert(`Custom ${used} is not set: give it a frequency.`);
  const txhz = Number($('s-txhz').value);
  if (txhz !== 0 && !(txhz >= 200 && txhz <= 2400)) return alert('TX freq: 0 (auto) or 200 to 2400 Hz above the dial.');
  const b = (id) => ($(id).checked ? 1 : 0);
  const cmds = [];
  if (call) cmds.push('set call ' + call);
  if (grid) cmds.push('set grid ' + grid);
  cmds.push('set freq ' + freq, 'set power ' + $('s-power').value, 'set txhz ' + txhz, 'set cq ' + $('s-cq').value,
    'set pick ' + $('s-pick').value, 'set autocq ' + $('s-autocq').value, 'set tot ' + $('s-tot').value,
    'set autoseq ' + b('s-autoseq'), 'set calauto ' + $('s-calauto').value, 'set timeauto ' + b('s-timeauto'),
    'set light ' + b('s-light'), 'set uart ' + b('s-uart'));
  // firmware before 0.9.1 has no battery setting: send it only when the radio reported one
  if (!$('s-bat').disabled) cmds.push('set bat ' + $('s-bat').value);
  if (!$('s-speaker').disabled) cmds.push('set speaker ' + b('s-speaker'));
  if (!$('s-signal').disabled) cmds.push('set signal ' + $('s-signal').value);
  if (!$('s-gps').disabled) cmds.push('set gps ' + $('s-gps').value);
  if (!$('s-cqslot').disabled) cmds.push('set cqslot ' + $('s-cqslot').value);
  if (!$('s-agc').disabled) cmds.push('set agc ' + $('s-agc').value);
  if (!$('s-rx').disabled) cmds.push('set rx ' + $('s-rx').value);
  if (!$('s-drift').disabled) cmds.push('set drift ' + $('s-drift').value);
  // set Custom 2-4 first, then the band, then clear those not used (the one in use is never cleared)
  if (many) custom.forEach((f, i) => f && cmds.push(`set custom${i + 2} ${f}`));
  cmds.push('band ' + (many || !used ? band : 'custom'));
  if (many) custom.forEach((f, i) => f || cmds.push(`set custom${i + 2} 0`));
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
          if (!/^set custom\d 0$/.test(c) || k >= 10) throw e;
          await new Promise((r) => setTimeout(r, 300));
        }
      }
    }
    $('savemsg').textContent = 'Saved.';
    fillSettings(await radio.settings());
  } catch (e) {
    $('savemsg').textContent = 'Failed: ' + e.message;
  }
};

// ---- QSO log ----
$('adif').onclick = async () => {
  try {
    const lines = await radio.command('log adif', 30000);
    const keep = lines.filter((l) => l.startsWith('ADIF export') || l.includes('<EOH>') || l.includes('<EOR>'));
    const n = keep.filter((l) => l.includes('<EOR>')).length;
    download(`pocketfox-${stamp()}.adi`, keep.join('\n') + '\n');
    $('logtable').innerHTML = `<p>${n} QSO${n === 1 ? '' : 's'} downloaded.</p>`;
  } catch (e) { alert(e.message); }
};

async function showLog() {
  const rows = (await radio.command('log', 30000)).filter((l) => l.startsWith('Q '));
  if (!rows.length) { $('logtable').innerHTML = '<p>The log is empty.</p>'; return []; }
  const esc = (t) => t.replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  let h = '<table><tr><th>No.</th><th>Date</th><th>Time UTC</th><th>Call</th><th>Locator</th><th>Sent</th><th>Got</th><th>MHz</th><th>Mode</th><th></th></tr>';
  const nos = [];
  for (const r of rows) {
    const [, no, d, t, call, grid, sent, got, f, mode] = r.split(/\s+/); // mode: 0.9.6 and later
    nos.push(no);
    const date = d === 'unknown' ? 'unknown' : `${d.slice(0, 4)}-${d.slice(4, 6)}-${d.slice(6, 8)}`;
    const time = /^\d{6}$/.test(t) ? `${t.slice(0, 2)}:${t.slice(2, 4)}` : '';
    h += `<tr><td>${esc(no)}</td><td>${date}</td><td>${time}</td><td><b>${esc(call)}</b></td><td>${esc(grid)}</td>` +
      `<td>${esc(sent)}</td><td>${esc(got)}</td><td>${esc(f || '')}</td><td>${esc(mode || 'FT8')}</td>` +
      `<td><button class="btn danger small" data-del="${esc(no)}" data-call="${esc(call)}">Delete</button></td></tr>`;
  }
  $('logtable').innerHTML = h + '</table>';
  return nos;
}

$('readlog').onclick = async () => {
  try { await showLog(); } catch (e) { alert(e.message); }
};

// one QSO: the radio deletes it by its number (firmware 0.9.3 and later; older firmware just lists the log)
$('logtable').onclick = async (ev) => {
  const b = ev.target.closest('button[data-del]');
  if (!b) return;
  const no = b.dataset.del;
  if (!/^\d+$/.test(no)) return;
  if (!confirm(`Delete the QSO with ${b.dataset.call} (no. ${no}) from the radio's log? It cannot be brought back.`)) return;
  try {
    await radio.command('log del ' + no, 10000);
    const nos = await showLog();
    if (nos.includes(no)) alert('The radio did not delete it: deleting single QSOs needs PocketFox 0.9.3 or newer.');
  } catch (e) { alert(e.message); }
};

$('clearlog').onclick = async () => {
  if (!confirm('Erase every QSO in the radio\'s log? Download the ADIF first if you need it.')) return;
  try { await radio.command('log clear yes', 10000); $('logtable').innerHTML = '<p>The log is erased.</p>'; } catch (e) { alert(e.message); }
};

