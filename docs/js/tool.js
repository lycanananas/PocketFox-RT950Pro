// Radio tool page: connect, clock, settings, QSO log, firmware, console.
'use strict';

const $ = (id) => document.getElementById(id);
const radio = new PocketFox.Radio();
let firmware = null; // prepared .btf bytes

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

// ---- connection ----
const needRadio = ['save', 'reload', 'adif', 'readlog', 'clearlog', 'cmd', 'send'];
function setConnected(on, text) {
  $('dot').classList.toggle('on', on);
  $('state').textContent = text || (on ? 'Connected' : 'Not connected');
  $('connect').hidden = on;
  $('disconnect').hidden = !on;
  for (const id of needRadio) $(id).disabled = !on;
  $('flash').disabled = !(on && firmware);
}

async function setClock() {
  await radio.command('time ' + Date.now());
  $('clockline').textContent = 'Clock set from this computer at ' + new Date().toISOString().slice(11, 19) + ' UTC.';
}

async function afterConnect() {
  try {
    const s = await radio.settings();
    $('fwinfo').textContent = s.fw || '';
    if ($('autoclock').checked) await setClock();
    else $('clockline').textContent = 'Radio clock: ' + (s.clock || '?');
    fillSettings(s);
    setConnected(true, 'Connected');
  } catch (e) {
    setConnected(true, 'Connected, but the radio does not answer');
    $('fwinfo').textContent = 'Not running PocketFoxFT8? You can still install it on the Firmware tab.';
    $('flash').disabled = !firmware;
  }
}

$('connect').onclick = async () => {
  try {
    await radio.connect();
    setConnected(true, 'Connecting...');
    await afterConnect();
  } catch (e) {
    if (e.name !== 'NotFoundError') alert('Could not open the port: ' + e.message);
    setConnected(false);
  }
};
$('disconnect').onclick = async () => {
  await radio.disconnect();
  setConnected(false);
  $('fwinfo').textContent = '';
};

// ---- settings ----
const fields = {
  call: 's-call', grid: 's-grid', band: 's-band', freq: 's-freq', power: 's-power', txhz: 's-txhz', cq: 's-cq',
  pick: 's-pick', autocq: 's-autocq', tot: 's-tot', autoseq: 's-autoseq', calauto: 's-calauto',
  timeauto: 's-timeauto', light: 's-light', uart: 's-uart',
};

function fillSettings(s) {
  for (const [k, id] of Object.entries(fields)) {
    const el = $(id);
    if (!(k in s)) continue;
    if (el.type === 'checkbox') el.checked = s[k] === '1';
    else el.value = s[k];
  }
  freqHint();
  bandView();
}

const HAM = [[18068, 18168], [21000, 21450], [24890, 24990], [28000, 29700]];
function freqHint() {
  const f = Number($('s-freq').value);
  const inHam = HAM.some(([a, b]) => f + 0.2 >= a && f + 3 <= b);
  let t = '18 000 - 30 000 kHz. ';
  if (f < 24000) t += 'Below 24 MHz is untested (the radio\'s HF path is built for 12 m and 10 m). ';
  t += inHam ? 'Inside an amateur band: receive and transmit.' : 'Outside the amateur bands: receive only.';
  $('freqhint').textContent = t;
}
$('s-freq').addEventListener('input', freqHint);
function bandView() {
  for (const el of document.querySelectorAll('.qrg')) el.hidden = $('s-band').value !== '4';
}
$('s-band').addEventListener('change', bandView);
bandView();

$('reload').onclick = async () => {
  try { fillSettings(await radio.settings()); $('savemsg').textContent = ''; } catch (e) { alert(e.message); }
};

$('save').onclick = async () => {
  const call = $('s-call').value.trim().toUpperCase();
  const grid = $('s-grid').value.trim().toUpperCase();
  if (call && !/^[A-Z0-9/]{3,11}$/.test(call)) return alert('Callsign: letters, digits and /, 3-11 characters.');
  if (grid && !/^[A-R]{2}[0-9]{2}$/.test(grid)) return alert('Locator: 4 characters like JO90.');
  const freq = Number($('s-freq').value);
  if (!(freq >= 18000 && freq <= 30000)) return alert('Custom frequency: 18000 to 30000 kHz.');
  const txhz = Number($('s-txhz').value);
  if (txhz !== 0 && !(txhz >= 200 && txhz <= 2400)) return alert('TX audio: 0 (auto) or 200 to 2400 Hz.');
  const b = (id) => ($(id).checked ? 1 : 0);
  const cmds = [];
  if (call) cmds.push('set call ' + call);
  if (grid) cmds.push('set grid ' + grid);
  cmds.push('set freq ' + freq, 'set power ' + $('s-power').value, 'set txhz ' + txhz, 'set cq ' + $('s-cq').value,
    'set pick ' + $('s-pick').value, 'set autocq ' + $('s-autocq').value, 'set tot ' + $('s-tot').value,
    'set autoseq ' + b('s-autoseq'), 'set calauto ' + b('s-calauto'), 'set timeauto ' + b('s-timeauto'),
    'set light ' + b('s-light'), 'set uart ' + b('s-uart'), 'band ' + $('s-band').value, 'save');
  $('savemsg').textContent = 'Saving...';
  try {
    for (const c of cmds) await radio.command(c);
    $('savemsg').textContent = 'Saved.';
    fillSettings(await radio.settings());
  } catch (e) {
    $('savemsg').textContent = 'Failed: ' + e.message;
  }
};

// ---- QSO log ----
function download(name, text) {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([text], { type: 'text/plain' }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

$('adif').onclick = async () => {
  try {
    const lines = await radio.command('log adif', 30000);
    const keep = lines.filter((l) => l.startsWith('ADIF export') || l.includes('<EOH>') || l.includes('<EOR>'));
    const n = keep.filter((l) => l.includes('<EOR>')).length;
    const stamp = new Date().toISOString().replace(/[-:]/g, '').slice(0, 15);
    download(`pocketfox-${stamp}.adi`, keep.join('\n') + '\n');
    $('logtable').innerHTML = `<p>${n} QSO${n === 1 ? '' : 's'} downloaded.</p>`;
  } catch (e) { alert(e.message); }
};

$('readlog').onclick = async () => {
  try {
    const rows = (await radio.command('log', 30000)).filter((l) => l.startsWith('Q '));
    if (!rows.length) { $('logtable').innerHTML = '<p>The log is empty.</p>'; return; }
    const esc = (t) => t.replace(/[&<>]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' }[c]));
    let h = '<table><tr><th>No.</th><th>Date</th><th>Time UTC</th><th>Call</th><th>Locator</th><th>Sent</th><th>Got</th><th>MHz</th></tr>';
    for (const r of rows) {
      const [, no, d, t, call, grid, sent, got, f] = r.split(/\s+/);
      const date = d === 'unknown' ? 'unknown' : `${d.slice(0, 4)}-${d.slice(4, 6)}-${d.slice(6, 8)}`;
      const time = /^\d{6}$/.test(t) ? `${t.slice(0, 2)}:${t.slice(2, 4)}` : '';
      h += `<tr><td>${esc(no)}</td><td>${date}</td><td>${time}</td><td><b>${esc(call)}</b></td><td>${esc(grid)}</td>` +
        `<td>${esc(sent)}</td><td>${esc(got)}</td><td>${esc(f || '')}</td></tr>`;
    }
    $('logtable').innerHTML = h + '</table>';
  } catch (e) { alert(e.message); }
};

$('clearlog').onclick = async () => {
  if (!confirm('Erase every QSO in the radio\'s log? Download the ADIF first if you need it.')) return;
  try { await radio.command('log clear yes', 10000); $('logtable').innerHTML = '<p>The log is erased.</p>'; } catch (e) { alert(e.message); }
};

// ---- firmware ----
$('fwfile').onchange = async () => {
  firmware = null;
  const f = $('fwfile').files[0];
  if (!f) return;
  try {
    firmware = PocketFox.prepareFirmware(f.name, new Uint8Array(await f.arrayBuffer()));
    $('fwcheck').textContent = `${f.name}: ${(firmware.length / 1024).toFixed(0)} KB, looks right.`;
  } catch (e) {
    $('fwcheck').textContent = `${f.name}: ${e.message}`;
  }
  $('flash').disabled = !(radio.connected && firmware);
};

$('flash').onclick = async () => {
  if (!firmware) return;
  const log = (t) => { $('flashlog').textContent += t + '\n'; };
  $('flashlog').textContent = '';
  $('bar').style.width = '0';
  $('flash').disabled = true;
  try {
    await radio.flash(firmware, log, (x) => { $('bar').style.width = (x * 100).toFixed(1) + '%'; });
    log('Waiting for the radio to start...');
    await new Promise((r) => setTimeout(r, 4000));
    await afterConnect();
  } catch (e) {
    log('Stopped: ' + e.message);
  }
  $('flash').disabled = !(radio.connected && firmware);
};

// ---- start ----
if (!PocketFox.Radio.supported()) {
  $('unsupported').hidden = false;
  $('connect').disabled = true;
}
setConnected(false);
