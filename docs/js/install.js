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
  for (const id of ['bk-cal', 'bk-all']) $(id).disabled = !(radio.connected && running);
  $('memtool').disabled = !radio.connected;
}

PocketFox.page = {
  needRadio: [],
  // s.setup: the memory setup or the memory tool answers (src/platform/memsetup.h): no backup from there
  connected: (s) => { running = !(s && s.setup); canBackup(); canFlash(); },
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

// ---- firmware: a release this site offers (release.json: stable, rc), or a local file ----
let releases = {}; // release.json: { stable, rc }, each { version, date, url, firmware, memtool }
const releaseFw = {}; // their firmware, downloaded and checked once

async function useRelease(which) {
  const rel = releases[which];
  firmware = null;
  canFlash();
  try {
    if (!releaseFw[which]) {
      $('fwcheck').textContent = `Downloading ${rel.version}...`;
      const r = await fetch(rel.firmware.file, { cache: 'no-cache' });
      if (!r.ok) throw new Error(`download failed (${r.status})`);
      const bytes = new Uint8Array(await r.arrayBuffer());
      if (rel.firmware.sha256 && (await sha256hex(bytes)) !== rel.firmware.sha256) {
        throw new Error('the downloaded file does not match its checksum');
      }
      releaseFw[which] = PocketFox.firmwareImage(rel.firmware.file, bytes);
    }
    if (!$(which === 'rc' ? 'src-rc' : 'src-rel').checked) return;
    firmware = releaseFw[which];
    $('fwcheck').textContent = `${rel.version}: ${(firmware.length / 1024).toFixed(0)} KB, checksum OK.`;
    ssbNote();
  } catch (e) {
    $('fwcheck').textContent = `${rel.version}: ${e.message}`;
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

$('src-rel').onchange = () => useRelease('stable');
$('src-rc').onchange = () => useRelease('rc');
$('src-file').onchange = useFile;
$('fwfile').onchange = () => { $('src-file').checked = true; useFile(); };

const RELEASES_URL = 'https://github.com/lycanananas/PocketFox-RT950Pro/releases';
window.PocketFoxRelease.then((rel) => {
  releases = pfReleases(rel);
  const show = (key, row, name, notes) => {
    const r = releases[key];
    if (!r) return false;
    $(name).textContent = r.version + (r.date ? ` (${r.date})` : '');
    $(notes).href = r.url || RELEASES_URL;
    $(row).hidden = false;
    return true;
  };
  const st = show('stable', 'src-rel-row', 'relname', 'relnotes');
  const rc = show('rc', 'src-rc-row', 'rcname', 'rcnotes');
  const mt = memtoolRelease();
  $('mtname').textContent = mt ? mt.version : 'none: choose a memory tool file in step 2';
  if (rc) { // the beta (release candidate) first: the newest, what the manual describes
    $('src-rc').checked = true;
    useRelease('rc');
  } else if (st) {
    $('src-rel').checked = true;
    useRelease('stable');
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
    if (isMemtool(img)) {
      await radio.flash(PocketFox.toBtf(img), log, (x) => { $('bar').style.width = (x * 100).toFixed(1) + '%'; });
      log('Memory tool installed. Waiting for the radio to set 96 KB...');
      await memtoolWatch(log);
      canFlash();
      return;
    }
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

// ---- back to the original firmware: the memory tool sets 96 KB of RAM (src/memtool/memtool.c, src/platform/memsetup.h) ----
const MEMTOOL_MARK = 'PocketFox memory tool';
const isMemtool = (img) => PocketFox.findText(img, MEMTOOL_MARK) >= 0;
// the memory tool from the newest release offered: the beta's (release candidate), else the stable one's
const memtoolRelease = () => [releases.rc, releases.stable].find((r) => r && r.memtool) || null;

// After the memory tool was installed: ask it until it reports 96 KB (it restarts once while switching).
async function memtoolWatch(log) {
  const end = Date.now() + 60000;
  while (Date.now() < end) {
    await new Promise((r) => setTimeout(r, 2000));
    try {
      const l = (await radio.command('ram', 1500)).find((x) => x.startsWith('ram ')) || '';
      if (l.includes('ready for the original firmware')) {
        log('Done: 96 KB of RAM, the factory setting. Now you may install stock firmware back, with its own tool.');
        return true;
      }
    } catch (e) {
      // restarting
    }
  }
  log('No answer that it is ready: check the radio\'s screen.');
  return false;
}

$('memtool').onclick = async () => {
  const log = (t) => { $('mtlog').textContent += t + '\n'; };
  $('mtlog').textContent = '';
  $('mtbar').style.width = '0';
  $('memtool').disabled = true;
  try {
    let img;
    const mt = memtoolRelease();
    if (mt) {
      log(`Downloading the memory tool (${mt.version})...`);
      const r = await fetch(mt.memtool.file, { cache: 'no-cache' });
      if (!r.ok) throw new Error(`download failed (${r.status})`);
      const bytes = new Uint8Array(await r.arrayBuffer());
      if ((await sha256hex(bytes)) !== mt.memtool.sha256) throw new Error('the download does not match its checksum');
      img = PocketFox.firmwareImage(mt.memtool.file, bytes);
    } else if (firmware && isMemtool(firmware)) {
      img = firmware;
    } else {
      throw new Error('no memory tool with this page: choose pocketfox-memtool-<version>.btf as the file in step 2');
    }
    if (!confirm('Install the memory tool? PocketFox is replaced until you install it again.')) throw new Error('cancelled');
    await radio.flash(PocketFox.toBtf(img), log, (x) => { $('mtbar').style.width = (x * 100).toFixed(1) + '%'; });
    log('Installed. Waiting for the radio to set 96 KB...');
    await memtoolWatch(log);
  } catch (e) {
    log('Stopped: ' + e.message);
  }
  canBackup();
};

canBackup();
ssbNote();
