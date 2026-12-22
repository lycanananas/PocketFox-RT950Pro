// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// The Workbench page (docs/workbench.html and its scripts, as they are) in jsdom, against a radio running PocketFox:
// only the serial port is replaced, by bridge.py. It reads every setting, changes four (CW weight, the SSB filter,
// VFO B's squelch, VFO A's sub-tone as kind + tone) and sets them back, checks a refused value is reported, writes and deletes
// 10 m FM memory 16 (only when it is empty), downloads the CSV, and adds, edits and deletes a QSO. The radio ends as
// it was. Usage (tests/web/README.md):
//   npm install --prefix tests/web && node tests/web/workbench_test.js /dev/ttyUSB0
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
  await until(() => !$('fmvfo').hidden);
  check(/1\.0\.0-rc1/.test($('fwinfo').textContent), 'fw ' + $('fwinfo').textContent);
  // every setting shown, except the older firmware's versions of those whose values changed (ids ending -old)
  const hiddenRows = [...w.document.querySelectorAll('#settings .fields > label')]
    .filter((l) => l.hidden && !l.htmlFor.endsWith('-old')).map((l) => l.textContent);
  check($('oldfw').hidden, 'no older-version note');
  check(hiddenRows.length === 0, 'every setting shown, hidden: ' + hiddenRows.join(', '));
  const vals = {};
  for (const id of ['s-region', 's-power', 's-cwwpm', 's-cwkeyer', 's-sidetone', 's-cwfilter', 's-cwpitch', 's-cwweight', 's-cwtot', 's-fmmic', 's-fmtot', 's-hfssb', 's-hfam', 's-gps', 's-rx', 's-calauto', 's-light', 's-start', 's-cwswap']) vals[id] = $(id).value;
  console.log(JSON.stringify(vals));
  check(Object.values(vals).every((v) => v !== ''), 'every value filled');
  check($('fa-hz').value !== '' && $('fb-step').value !== '', `VFO A ${$('fa-hz').value} MHz, B step ${$('fb-step').value}`);

  // settings: change four, save, read back, change back
  const orig = { cw: $('s-cwweight').value, ssb: $('s-hfssb').value, sq: $('fb-squelch').value, tone: tone($('fa-txtone')) };
  let n = sent.length;
  $('save').onclick(); await until(() => /Nothing|Saved|Not/.test($('savemsg').textContent));
  check($('savemsg').textContent === 'Nothing changed.', 'save unchanged: ' + $('savemsg').textContent);
  set($('s-cwweight'), orig.cw === '55' ? '56' : '55');
  set($('s-hfssb'), orig.ssb === '2200' ? '3000' : '2200');
  set($('fb-squelch'), orig.sq === '5' ? '6' : '5');
  setTone($('fa-txtone'), '88.5');
  n = sent.length; $('savemsg').textContent = '';
  $('save').onclick(); await until(() => /Saved|Not/.test($('savemsg').textContent), 20000);
  console.log('  sent:', cmdsSince(n).join(' | '));
  check(/Saved/.test($('savemsg').textContent), 'save: ' + $('savemsg').textContent);
  await sleep(1500);
  check($('s-cwweight').value !== orig.cw && $('fb-squelch').value !== orig.sq && tone($('fa-txtone')) === '88.5', 'read back changed');
  set($('s-cwweight'), orig.cw); set($('s-hfssb'), orig.ssb); set($('fb-squelch'), orig.sq); setTone($('fa-txtone'), orig.tone);
  n = sent.length; $('savemsg').textContent = '';
  $('save').onclick(); await until(() => /Saved|Not/.test($('savemsg').textContent), 20000);
  await sleep(1500);
  console.log('  sent:', cmdsSince(n).join(' | '));
  check($('s-cwweight').value === orig.cw && $('s-hfssb').value === orig.ssb && $('fb-squelch').value === orig.sq && tone($('fa-txtone')) === orig.tone, 'restored');
  // a wrong value: the radio's error shown
  set($('fb-hz'), '145.5');
  $('savemsg').textContent = '';
  $('save').onclick(); await until(() => /Saved|Not/.test($('savemsg').textContent), 20000);
  check(/VFO B: 10m and 70cm only/.test($('savemsg').textContent), 'wrong VFO: ' + $('savemsg').textContent);
  await sleep(1500);

  // FM memories: 10 m memory 16
  $('mb').value = '10m';
  $('mread').onclick(); await until(() => /memories on/.test($('mmsg').textContent));
  const row = $('mtable').querySelector('tr[data-i="15"]');
  const was = row.querySelector('.m-hz').value;
  console.log('  10m mem 16 was', was || 'empty');
  if (!was) {
    set(row.querySelector('.m-hz'), '29.61'); set(row.querySelector('.m-shift'), '-0.1'); setTone(row.querySelector('.m-tx'), '67.0'); setTone(row.querySelector('.m-rx'), 'D023I');
    set(row.querySelector('.m-name'), 'wb test!'); row.querySelector('.m-step').value = '10000';
    n = sent.length;
    row.querySelector('button[data-act="save"]').click(); await until(() => /saved|Memory 16/.test($('mmsg').textContent));
    console.log('  sent:', cmdsSince(n).join(' | '));
    const r2 = $('mtable').querySelector('tr[data-i="15"]');
    check(r2.querySelector('.m-hz').value === '29.6100' && r2.querySelector('.m-name').value === 'WB TEST' && tone(r2.querySelector('.m-tx')) === '67.0' &&
      tone(r2.querySelector('.m-rx')) === 'D023I', 'memory saved: ' + $('mmsg').textContent);
    r2.querySelector('button[data-act="del"]').click(); await until(() => /deleted/.test($('mmsg').textContent));
    check($('mtable').querySelector('tr[data-i="15"] .m-hz').value === '', 'memory deleted');
  }
  $('mcsv').onclick(); await until(() => /downloaded/.test($('mmsg').textContent));
  check(true, 'csv: ' + $('mmsg').textContent);

  // log: add, edit, delete
  $('readlog').onclick(); await until(() => /QSO/.test($('logmsg').textContent));
  const before = $('logtable').querySelectorAll('tr[data-no]').length;
  $('addqso').onclick(); await sleep(300);
  const f = $('logtable').querySelector('tr:not([data-no]) .q-call').closest('tr');
  set(f.querySelector('.q-call'), 'g4abc'); set(f.querySelector('.q-mhz'), '28.074'); set(f.querySelector('.q-sent'), '-07');
  set(f.querySelector('.q-date'), '2026-12-20'); set(f.querySelector('.q-time'), '10:15:30');
  n = sent.length;
  f.querySelector('button[data-act="add"]').click(); await until(() => /added|Not/.test($('logmsg').textContent));
  await until(() => $('logtable').querySelectorAll('tr[data-no]').length === before + 1 || /Not/.test($('logmsg').textContent));
  console.log('  sent:', cmdsSince(n).join(' | '));
  let rows = [...$('logtable').querySelectorAll('tr[data-no]')];
  const added = rows.find((r) => r.textContent.includes('G4ABC') && r.textContent.includes('2026-12-20'));
  check(rows.length === before + 1 && added, 'added: ' + (added ? added.textContent : $('logmsg').textContent));
  added.querySelector('button[data-act="edit"]').click(); await sleep(200);
  const e = $('logtable').querySelector('tr[data-no="' + added.dataset.no + '"]');
  e.querySelector('.q-mode').value = 'CW'; set(e.querySelector('.q-sent'), '579'); set(e.querySelector('.q-got'), '559');
  set(e.querySelector('.q-grid'), 'io91'); set(e.querySelector('.q-mhz'), '28.0405');
  set(e.querySelector('.q-my'), 'sp5test/p'); set(e.querySelector('.q-myg'), 'ko02');
  n = sent.length; $('logmsg').textContent = '';
  e.querySelector('button[data-act="store"]').click(); await until(() => /edited|Not/.test($('logmsg').textContent));
  await until(() => $('logtable').textContent.includes('IO91') || /Not/.test($('logmsg').textContent));
  console.log('  sent:', cmdsSince(n).join(' | '), '->', $('logmsg').textContent);
  rows = [...$('logtable').querySelectorAll('tr[data-no]')];
  const ed = rows.find((r) => r.textContent.includes('G4ABC') && r.textContent.includes('IO91'));
  check(ed && /579/.test(ed.textContent) && /CW/.test(ed.textContent) && /28\.040500/.test(ed.textContent) && /10:15/.test(ed.textContent) &&
    /SP5TEST\/P/.test(ed.textContent) && /KO02/.test(ed.textContent), 'edited: ' + (ed ? ed.textContent : ''));
  ed.querySelector('button[data-act="del"]').click(); await until(() => /deleted/.test($('logmsg').textContent));
  await until(() => $('logtable').querySelectorAll('tr[data-no]').length === before);
  check($('logtable').querySelectorAll('tr[data-no]').length === before, 'deleted, log as before');

  $('disconnect').onclick();
  console.log(fails ? `${fails} FAILED` : 'all ok');
  process.exit(fails ? 1 : 0);
})().catch((e) => { console.log('ERROR', e.stack); br && br.kill(); process.exit(2); });
