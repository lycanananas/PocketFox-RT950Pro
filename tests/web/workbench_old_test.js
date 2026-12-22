// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// The Workbench page against a radio with an older PocketFox (0.9.x, before 1.0.0-rc1), as workbench_test.js:
// what that version has works, what it lacks is hidden or explained, nothing sends a command it does not know.
// It changes one setting (CQ slot) and sets it back, and reads the log; it adds or deletes nothing.
//   node tests/web/workbench_old_test.js /dev/ttyUSB0
'use strict';
const { JSDOM } = require('jsdom');
const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');
const repo = path.join(__dirname, '../../docs/');
const port = process.argv[2] || '/dev/ttyUSB0';
const html = fs.readFileSync(repo + 'workbench.html', 'utf8').replace(/<script[^>]*><\/script>/g, '');
const dom = new JSDOM(html, { runScripts: 'outside-only', url: 'http://localhost/workbench.html' });
const w = dom.window;
w.fetch = async () => ({ ok: false });
w.TextDecoder = TextDecoder; w.TextEncoder = TextEncoder;
w.alert = (m) => { console.log('ALERT', m); };
w.confirm = () => true;
w.URL.createObjectURL = () => 'blob:x';
w.HTMLAnchorElement.prototype.click = function () { console.log('DOWNLOAD', this.download); };
const sent = [];
w.eval(['site.js', 'radio.js', 'common.js', 'workbench.js'].map((f) => fs.readFileSync(repo + 'js/' + f, 'utf8').replace("'use strict';", '')).join('\n;\n'));
const R = w.PocketFox.Radio;
R.supported = () => true;
let br;
R.prototype.connect = async function () {
  br = spawn('python3', [path.join(__dirname, 'bridge.py'), port]);
  br.stdout.on('data', (b) => this.feed(new Uint8Array(b)));
  this.port = {};
  await new Promise((r) => setTimeout(r, 500));
};
R.prototype.write = async function (d) { sent.push(String(d).trim()); br.stdin.write(d); };
R.prototype.disconnect = async function () { br.kill(); this.port = null; };
w.document.dispatchEvent(new w.Event('DOMContentLoaded'));
const $ = (id) => w.document.getElementById(id);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const until = async (f, ms = 15000) => { const e = Date.now() + ms; while (!f()) { if (Date.now() > e) throw new Error('timeout'); await sleep(100); } };
const set = (el, v) => { if (el.type === 'checkbox') el.checked = v; else el.value = v; };
// a sub-tone (two selects: kind, tone): set as the radio writes it ("Off", "88.5", "D023I"), read the same way
const tone = (el) => w.toneGet(el);
const setTone = (el, t) => w.toneSet(el, t);
let fails = 0;
const check = (ok, what) => { console.log((ok ? 'ok   ' : 'FAIL ') + what); if (!ok) fails++; };
const cmdsSince = (n) => sent.slice(n).filter((c) => c !== 'get' && c !== 'fm');

(async () => {
  $('autoclock').checked = false;
  $('connect').onclick();
  await until(() => $('state').textContent === 'Connected');
  await sleep(1500);
  check(!/1\.0\.0/.test($('fwinfo').textContent), 'older fw ' + $('fwinfo').textContent);
  const shown = [...w.document.querySelectorAll('#settings .fields > label')].filter((l) => !l.hidden).map((l) => l.textContent);
  const hidden = [...w.document.querySelectorAll('#settings .fields > label')].filter((l) => l.hidden).map((l) => l.textContent);
  console.log('  shown:', shown.join(', '));
  console.log('  hidden:', hidden.join(', '));
  check(shown.length > 5 && hidden.length > 0, 'settings: the older ones shown, the new ones hidden');
  check($('d-cw').hidden && $('d-fm').hidden && $('d-hf').hidden, 'CW, FM, HF receiver groups hidden');
  check($('fmvfo').hidden, 'FM VFO table hidden');
  check(!$('oldfw').hidden && /older version/.test($('oldfw').textContent), 'note: ' + $('oldfw').textContent.slice(0, 60));
  console.log('  call', $('s-call').value, 'band', $('s-band').value, 'freq', $('s-freq').value);

  // a setting both versions have: CQ slot, changed and set back
  $('save').onclick(); await until(() => /Nothing|Saved|Not/.test($('savemsg').textContent), 20000);
  check(/Nothing changed/.test($('savemsg').textContent), 'save unchanged: ' + $('savemsg').textContent);
  const slot = $('s-cqslot').value;
  const other = slot === '1' ? '2' : '1';
  let n = sent.length;
  set($('s-cqslot'), other); $('savemsg').textContent = '';
  $('save').onclick(); await until(() => /Saved|Not/.test($('savemsg').textContent), 20000);
  console.log('  sent:', cmdsSince(n).join(' | '));
  check(/Saved/.test($('savemsg').textContent) && $('s-cqslot').value === other, 'changed: ' + $('savemsg').textContent);
  set($('s-cqslot'), slot); $('savemsg').textContent = '';
  $('save').onclick(); await until(() => /Saved|Not/.test($('savemsg').textContent), 20000);
  check($('s-cqslot').value === slot, 'set back');

  // FM memories: explained, nothing sent
  n = sent.length;
  $('mread').onclick(); await sleep(300);
  check(/needs PocketFox 1\.0\.0-rc1/.test($('mmsg').textContent) && cmdsSince(n).length === 0, 'memories: ' + $('mmsg').textContent);

  // log: read, no add, no edit; ADIF
  check($('addqso').hidden, 'Add a QSO hidden');
  $('readlog').onclick(); await until(() => /QSO|empty/.test($('logmsg').textContent + $('logtable').textContent));
  check(!$('logtable').querySelector('button[data-act="edit"]'), 'no Edit buttons; ' + $('logmsg').textContent);
  check(!/My call/.test($('logtable').textContent), 'no my call columns');
  $('adif').onclick(); await until(() => /downloaded/.test($('logmsg').textContent));
  check(true, 'adif: ' + $('logmsg').textContent);

  $('disconnect').onclick();
  console.log(fails ? `${fails} FAILED` : 'all ok');
  process.exit(fails ? 1 : 0);
})().catch((e) => { console.log('ERROR', e); process.exit(2); });
