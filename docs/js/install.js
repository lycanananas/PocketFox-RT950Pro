// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Install page: back up the radio's factory data (SPI flash, read only) and install the firmware.
'use strict';

let firmware = null; // the chosen firmware image (checked), maybe with an SSB patch already in it
let running = false; // PocketFox answers on the console

function canFlash() {
  const ssbOk = !firmware || PocketFox.findPatch(firmware) >= 0 || $('ssb-net').checked || ssbFromFile;
  $('flash').disabled = !(radio.connected && firmware && ssbOk);
}
function canBackup() {
  for (const id of ['bk-cal', 'bk-all', 'sram96']) $(id).disabled = !(radio.connected && running);
}

PocketFox.page = {
  needRadio: [],
  connected: () => { running = true; canBackup(); canFlash(); },
  notRunning: () => {
    running = false;
    canBackup();
    canFlash();
    $('fwinfo').textContent = 'Not running PocketFox: you can install it below.';
  },
  disconnected: () => { running = false; canBackup(); canFlash(); },
};

// ---- factory data backup ----
const BACKUPS = {
  'bk-cal': { addr: 0xf000, len: 0x1000, name: 'calibration-0xF000' },
  'bk-all': { addr: 0, len: 0, name: 'spiflash-full' }, // len: the whole chip, from the radio's answer
};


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
      releaseFw = PocketFox.firmwareImage(release.firmware.file, bytes);
    }
    if (!$('src-rel').checked) return;
    firmware = releaseFw;
    $('fwcheck').textContent = `${release.version}: ${(firmware.length / 1024).toFixed(0)} KB, checksum OK.`;
    ssbNote();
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
      firmware = PocketFox.firmwareImage(f.name, new Uint8Array(await f.arrayBuffer()));
      $('fwcheck').textContent = `${f.name}: ${(firmware.length / 1024).toFixed(0)} KB, looks right.`;
      ssbNote();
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
    $('relnotes').href = rel.url || 'https://github.com/lycanananas/PocketFox-RT950Pro/releases';
    $('src-rel-row').hidden = false;
    useRelease();
  } else {
    $('src-file').checked = true;
    $('norel').hidden = false;
  }
});

// ---- the receiver's SSB patch ----
const SSB_KEY = 'pocketfox-ssb-' + PocketFox.SSB.sha256.slice(0, 12);
let ssbFromFile = null; // a patch from a file the user chose

function ssbNote() {
  if (firmware && PocketFox.findPatch(firmware) >= 0) {
    $('ssbmsg').textContent = 'This firmware file already has the SSB patch: it is installed as it is.';
  } else if ($('ssb-file').checked) {
    $('ssbmsg').textContent = ssbFromFile ? `Patch from the file: ${ssbFromFile.length} bytes.` : 'Choose the patch file.';
  } else {
    $('ssbmsg').textContent = localStorage.getItem(SSB_KEY) ? 'Patch from the PU2CLR library: kept in this browser.'
      : 'Patch from the PU2CLR library: downloaded when you press Install.';
  }
  canFlash();
}

// The patch from the PU2CLR library: this browser's copy, or a download checked against its SHA-256.
async function ssbFromNet(log) {
  const kept = localStorage.getItem(SSB_KEY);
  if (kept) {
    const p = Uint8Array.from(atob(kept), (c) => c.charCodeAt(0));
    if ((await sha256hex(p)) === PocketFox.SSB.sha256) return p;
  }
  log('Downloading the SSB patch from the PU2CLR library...');
  const r = await fetch(PocketFox.SSB.url);
  if (!r.ok) throw new Error(`SSB patch download failed (${r.status})`);
  const p = PocketFox.patchFromFile(new Uint8Array(await r.arrayBuffer()));
  if ((await sha256hex(p)) !== PocketFox.SSB.sha256) throw new Error('the downloaded SSB patch does not match its checksum');
  localStorage.setItem(SSB_KEY, btoa(String.fromCharCode(...p)));
  return p;
}

$('ssb-net').onchange = ssbNote;
$('ssb-file').onchange = ssbNote;
$('ssbfile').onchange = async () => {
  $('ssb-file').checked = true;
  ssbFromFile = null;
  const f = $('ssbfile').files[0];
  try {
    if (f) ssbFromFile = PocketFox.patchFromFile(new Uint8Array(await f.arrayBuffer()));
    ssbNote();
    if (ssbFromFile && (await sha256hex(ssbFromFile)) !== PocketFox.SSB.sha256) {
      $('ssbmsg').textContent += ' Not the patch PocketFox is tested with: it may work or not.';
    }
  } catch (e) {
    $('ssbmsg').textContent = `${f.name}: ${e.message}`;
    canFlash();
  }
};

$('flash').onclick = async () => {
  if (!firmware) return;
  const log = (t) => { $('flashlog').textContent += t + '\n'; };
  $('flashlog').textContent = '';
  $('bar').style.width = '0';
  $('flash').disabled = true;
  try {
    let img = firmware;
    if (PocketFox.findPatch(img) < 0) {
      const patch = $('ssb-file').checked ? ssbFromFile : await ssbFromNet(log);
      img = await PocketFox.addPatch(img, patch);
      log(`SSB patch added (${patch.length} bytes).`);
    }
    await radio.flash(PocketFox.toBtf(img), log, (x) => { $('bar').style.width = (x * 100).toFixed(1) + '%'; });
    log('Waiting for the radio to start...');
    await new Promise((r) => setTimeout(r, 4000));
    const s = await afterConnect();
    log(s ? `Done: ${s.fw}` : 'Done. The radio does not answer yet: reconnect in a moment.');
  } catch (e) {
    log('Stopped: ' + e.message);
  }
  canFlash();
};

// ---- back to the original firmware: the factory memory setting (96 KB; src/mem.h) ----
async function sramLine() {
  return (await radio.command('sram')).find((l) => l.startsWith('sram ')) || '';
}

$('sram96').onclick = async () => {
  const msg = $('srammsg');
  let st;
  try {
    st = await sramLine();
  } catch (e) {
    msg.textContent = 'This PocketFox version never changes the memory setting: nothing to set back.';
    return;
  }
  if (!st.startsWith('sram 224 KB')) {
    msg.textContent = 'The radio already runs with 96 KB, the factory setting: you can install the original firmware.';
    return;
  }
  if (!confirm('Set the memory back to 96 KB? The radio restarts.')) return;
  $('sram96').disabled = true;
  try {
    msg.textContent = 'Writing the setting...';
    await radio.command('sram 96 yes', 5000);
    msg.textContent = 'Written; waiting for the radio to restart...';
    await new Promise((r) => setTimeout(r, 5000));
    const s = await afterConnect();
    st = s ? await sramLine() : '';
    msg.textContent = st.startsWith('sram 96 KB')
      ? 'Done: 96 KB, the factory setting. You can install the original firmware now.'
      : 'The radio does not answer yet: reconnect, then press the button again to check.';
  } catch (e) {
    msg.textContent = 'Stopped: ' + e.message.replace(/^.*ERR\s*/, '');
  }
  canBackup();
};

canBackup();
ssbNote();
