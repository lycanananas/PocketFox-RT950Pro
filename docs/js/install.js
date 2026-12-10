// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Install page: back up the radio's factory data (SPI flash, read only) and install the firmware.
'use strict';

let firmware = null; // prepared .btf bytes
let running = false; // PocketFoxFT8 answers on the console

function canFlash() {
  $('flash').disabled = !(radio.connected && firmware);
}
function canBackup() {
  for (const id of ['bk-cal', 'bk-all']) $(id).disabled = !(radio.connected && running);
}

PocketFox.page = {
  needRadio: [],
  connected: () => { running = true; canBackup(); canFlash(); },
  notRunning: () => {
    running = false;
    canBackup();
    canFlash();
    $('fwinfo').textContent = 'Not running PocketFoxFT8: you can install it below.';
  },
  disconnected: () => { running = false; canBackup(); canFlash(); },
};

// ---- factory data backup ----
const BACKUPS = {
  'bk-cal': { addr: 0xf000, len: 0x1000, name: 'calibration-0xF000' },
  'bk-all': { addr: 0, len: 0, name: 'spiflash-full' }, // len: the whole chip, from the radio's answer
};

async function sha256hex(bytes) {
  const h = new Uint8Array(await crypto.subtle.digest('SHA-256', bytes));
  return Array.from(h, (b) => b.toString(16).padStart(2, '0')).join('');
}

async function backup(id) {
  const b = BACKUPS[id];
  const bar = $('bkbar');
  const msg = $('bkmsg');
  let len = b.len;
  if (!len) {
    len = 4 * 1024 * 1024;
    if (!confirm('Read the whole 4 MB SPI flash? Over the programming cable this takes about 9 minutes.')) return;
  }
  for (const k of Object.keys(BACKUPS)) $(k).disabled = true;
  bar.style.width = '0';
  const t0 = Date.now();
  msg.textContent = 'Reading...';
  try {
    const data = await radio.sfRead(b.addr, len, (x) => {
      bar.style.width = (x * 100).toFixed(1) + '%';
      const s = (Date.now() - t0) / 1000;
      if (x > 0.01) msg.textContent = `Reading... ${(x * 100).toFixed(0)} %, about ${Math.round(s / x - s)} s left`;
    });
    const sha = await sha256hex(data);
    const crc = PocketFox.crc32(data).toString(16).padStart(8, '0');
    const name = `rt950pro-${b.name}-${stamp()}`;
    download(name + '.bin', data, 'application/octet-stream');
    download(name + '.txt', `${name}.bin\nSPI flash 0x${b.addr.toString(16)}, ${len} bytes\ncrc32 ${crc}\nsha256 ${sha}\n` +
      `firmware ${$('fwinfo').textContent}\nread ${new Date().toISOString()}\n`);
    msg.textContent = `Saved ${name}.bin (${len} bytes, CRC-32 ${crc}). Keep it somewhere safe.`;
  } catch (e) {
    msg.textContent = 'Stopped: ' + e.message;
  }
  canBackup();
}
$('bk-cal').onclick = () => backup('bk-cal');
$('bk-all').onclick = () => backup('bk-all');

// ---- firmware: the release this site belongs to, or a local file ----
let release = null; // release.json, when this site is a release
let releaseFw = null; // its firmware, downloaded and checked once

async function useRelease() {
  firmware = null;
  canFlash();
  try {
    if (!releaseFw) {
      $('fwcheck').textContent = `Downloading ${release.version}...`;
      const r = await fetch(release.firmware.file, { cache: 'no-cache' });
      if (!r.ok) throw new Error(`download failed (${r.status})`);
      const bytes = new Uint8Array(await r.arrayBuffer());
      if (release.firmware.sha256 && (await sha256hex(bytes)) !== release.firmware.sha256) {
        throw new Error('the downloaded file does not match its checksum');
      }
      releaseFw = PocketFox.prepareFirmware(release.firmware.file, bytes);
    }
    if (!$('src-rel').checked) return;
    firmware = releaseFw;
    $('fwcheck').textContent = `${release.version}: ${(firmware.length / 1024).toFixed(0)} KB, checksum OK.`;
  } catch (e) {
    $('fwcheck').textContent = `${release.version}: ${e.message}`;
  }
  canFlash();
}

async function useFile() {
  firmware = null;
  $('fwcheck').textContent = '';
  const f = $('fwfile').files[0];
  if (f) {
    try {
      firmware = PocketFox.prepareFirmware(f.name, new Uint8Array(await f.arrayBuffer()));
      $('fwcheck').textContent = `${f.name}: ${(firmware.length / 1024).toFixed(0)} KB, looks right.`;
    } catch (e) {
      $('fwcheck').textContent = `${f.name}: ${e.message}`;
    }
  }
  canFlash();
}

$('src-rel').onchange = useRelease;
$('src-file').onchange = useFile;
$('fwfile').onchange = () => { $('src-file').checked = true; useFile(); };

window.PocketFoxRelease.then((rel) => {
  if (rel && rel.firmware && rel.firmware.file) {
    release = rel;
    $('relname').textContent = rel.version + (rel.date ? ` (${rel.date})` : '');
    $('relnotes').href = rel.url || 'https://github.com/lycanananas/PocketFoxFT8-RT950Pro/releases';
    $('src-rel-row').hidden = false;
    useRelease();
  } else {
    $('src-file').checked = true;
  }
});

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
    const s = await afterConnect();
    log(s ? `Done: ${s.fw}` : 'Done. The radio does not answer yet: reconnect in a moment.');
  } catch (e) {
    log('Stopped: ' + e.message);
  }
  canFlash();
};

canBackup();
canFlash();
