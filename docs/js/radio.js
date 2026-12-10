// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// PocketFoxFT8 radio link over Web Serial (desktop: Firefox 151+, Chromium-based 89+).
// Two jobs on one cable: the firmware's text console (commands end with "OK" or "ERR ..."), and the radio's stock
// bootloader for flashing (binary frames, see flash()).
'use strict';

const BLOCK = 0x400;
const MODEL_TAG = 'RT-950      ';
const IMAGE_LIMIT = 948 * 1024; // the program stays below 0x080F0000 (settings and QSO log live above it)
const FW_MARK = 'PocketFoxFT8';

// Lines the firmware prints by itself (decodes, slot summaries, calibration, keys): not part of a command's reply.
const ASYNC_LINE = /^(D \d\d:|S \d\d:|C \S+ |K |# )/;

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function crc16(bytes) {
  let c = 0;
  for (const x of bytes) {
    c ^= x << 8;
    for (let i = 0; i < 8; i++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xffff : (c << 1) & 0xffff;
  }
  return c;
}

// Bootloader frame: AA cmd seq(2) len(2) data crc16(cmd..data) 55, all big-endian.
function frame(cmd, seq = 0, data = new Uint8Array(0)) {
  const body = new Uint8Array(5 + data.length);
  body[0] = cmd;
  body[1] = seq >> 8; body[2] = seq & 0xff;
  body[3] = data.length >> 8; body[4] = data.length & 0xff;
  body.set(data, 5);
  const c = crc16(body);
  const out = new Uint8Array(body.length + 4);
  out[0] = 0xaa;
  out.set(body, 1);
  out[body.length + 1] = c >> 8;
  out[body.length + 2] = c & 0xff;
  out[body.length + 3] = 0x55;
  return out;
}

const BL = { PROBE: 0x42, HELLO: 0x0a, MODEL: 0x02, COUNT: 0x04, DATA: 0x03, END: 0x45, OK: 0x06 };
const BL_ERRORS = { 0xe1: 'bad frame', 0xe2: 'block out of order', 0xe3: 'flash write failed', 0xe5: 'not valid now',
  0xe6: 'model tag rejected' };

function ascii(bytes, from, n) {
  return String.fromCharCode(...bytes.slice(from, from + n));
}

function findText(bytes, text) {
  const t = new TextEncoder().encode(text);
  outer: for (let i = 0; i + t.length <= bytes.length; i++) {
    for (let k = 0; k < t.length; k++) if (bytes[i + k] !== t[k]) continue outer;
    return i;
  }
  return -1;
}

// A firmware file (.bin image or .btf) -> the .btf bytes to send. Throws with a readable reason.
function crc32(bytes) {
  let c = 0xffffffff;
  for (const b of bytes) {
    c ^= b;
    for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xedb88320 & -(c & 1));
  }
  return (c ^ 0xffffffff) >>> 0;
}

function prepareFirmware(name, bytes) {
  let btf;
  if (/\.btf$/i.test(name)) {
    btf = bytes;
    if (btf.length % BLOCK || btf.length < 3 * BLOCK) throw new Error('not a .btf file (size)');
    if (btf.slice(BLOCK, 2 * BLOCK).some((x) => x !== 0)) {
      throw new Error('this .btf is scrambled (not PocketFox firmware): refused');
    }
    const img = new Uint8Array(btf.length - BLOCK);
    img.set(btf.slice(0, BLOCK), 0);
    img.set(btf.slice(2 * BLOCK), BLOCK);
    checkImage(img);
  } else {
    checkImage(bytes);
    const pad = (BLOCK - ((bytes.length + BLOCK) % BLOCK)) % BLOCK;
    btf = new Uint8Array(bytes.length + BLOCK + pad).fill(0xff);
    btf.set(bytes.slice(0, BLOCK), 0);
    btf.fill(0, BLOCK, 2 * BLOCK);
    btf.set(bytes.slice(BLOCK), 2 * BLOCK);
  }
  return btf;
}

function checkImage(img) {
  if (ascii(img, 0x3e0, 12) !== MODEL_TAG || ascii(img, 0x7e0, 12) !== MODEL_TAG) {
    throw new Error('no RT-950 model tag: not an RT-950 Pro image');
  }
  if (img.length > IMAGE_LIMIT) throw new Error(`image too big (${img.length} bytes)`);
  if (findText(img, FW_MARK) < 0) throw new Error('not PocketFoxFT8 firmware: refused');
}

class Radio {
  constructor() {
    this.port = null;
    this.reader = null;
    this.bin = [];          // raw bytes (bootloader replies)
    this.text = '';         // partial console line
    this.lines = [];        // console lines waiting for a command
    this.onLine = () => {}; // every console line (for the console view)
    this.busy = Promise.resolve();
    this.binaryMode = false;
  }

  static supported() { return 'serial' in navigator; }

  get connected() { return !!this.port; }

  async connect() {
    this.port = await navigator.serial.requestPort();
    await this.port.open({ baudRate: 115200 });
    this.readLoop();
  }

  async disconnect() {
    const p = this.port;
    this.port = null;
    try { if (this.reader) await this.reader.cancel(); } catch (e) { /* closing anyway */ }
    try { await p.close(); } catch (e) { /* already gone */ }
  }

  async readLoop() {
    while (this.port && this.port.readable) {
      this.reader = this.port.readable.getReader();
      try {
        for (;;) {
          const { value, done } = await this.reader.read();
          if (done) break;
          if (value) this.feed(value);
        }
      } catch (e) {
        // cable pulled or port closed
      } finally {
        this.reader.releaseLock();
      }
      if (!this.port) break;
    }
  }

  feed(bytes) {
    for (const b of bytes) this.bin.push(b);
    if (this.bin.length > 65536) this.bin.splice(0, this.bin.length - 65536);
    if (this.binaryMode) return;
    this.text += new TextDecoder().decode(bytes);
    let i;
    while ((i = this.text.indexOf('\n')) >= 0) {
      const line = this.text.slice(0, i).replace(/\r$/, '');
      this.text = this.text.slice(i + 1);
      this.onLine(line);
      this.lines.push(line);
      if (this.lines.length > 5000) this.lines.shift();
    }
  }

  async write(data) {
    const w = this.port.writable.getWriter();
    try {
      await w.write(typeof data === 'string' ? new TextEncoder().encode(data) : data);
    } finally {
      w.releaseLock();
    }
  }

  // One console command; resolves to its reply lines (without "OK"), rejects on "ERR ..." or a timeout.
  command(cmd, timeout = 3000) {
    const run = async () => {
      if (!this.port) throw new Error('not connected');
      this.lines = [];
      await this.write(cmd + '\r\n');
      const out = [];
      const end = Date.now() + timeout;
      while (Date.now() < end) {
        while (this.lines.length) {
          const l = this.lines.shift();
          if (l === 'OK') return out;
          if (l.startsWith('ERR')) throw new Error(`${cmd}: ${l}`);
          if (!ASYNC_LINE.test(l)) out.push(l);
        }
        await sleep(10);
      }
      throw new Error(`${cmd}: no answer from the radio (is it running PocketFoxFT8?)`);
    };
    const p = this.busy.then(run, run);
    this.busy = p.catch(() => {});
    return p;
  }

  // Read the radio's SPI flash with the firmware's read-only "sfread" command. Resolves to the bytes; checks the
  // address of every line and the CRC-32 the radio sends at the end. progress(fraction).
  sfRead(addr, len, progress = () => {}) {
    const run = async () => {
      if (!this.port) throw new Error('not connected');
      this.lines = [];
      await this.write(`sfread ${addr} ${len}\r\n`);
      const out = new Uint8Array(len);
      let got = 0;
      let crcLine = null;
      let last = Date.now();
      for (;;) {
        while (this.lines.length) {
          const l = this.lines.shift();
          last = Date.now();
          if (l.startsWith('F ')) {
            const [, a, b64] = l.split(' ');
            const off = parseInt(a, 16) - addr;
            const bytes = Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));
            if (off !== got) throw new Error(`data out of order at 0x${a}`);
            out.set(bytes, off);
            got += bytes.length;
            progress(got / len);
          } else if (l.startsWith('crc32 ')) {
            crcLine = l;
          } else if (l === 'OK') {
            if (got !== len || !crcLine) throw new Error('incomplete read');
            const want = parseInt(crcLine.split(' ')[1], 16) >>> 0;
            if (crc32(out) !== want) throw new Error('CRC mismatch: the cable dropped data, try again');
            return out;
          } else if (l.startsWith('ERR')) {
            throw new Error(l);
          }
        }
        if (Date.now() - last > 5000) throw new Error('the radio stopped answering (is it running PocketFoxFT8?)');
        await sleep(5);
      }
    };
    const p = this.busy.then(run, run);
    this.busy = p.catch(() => {});
    return p;
  }

  async settings() {
    const out = {};
    for (const l of await this.command('get')) {
      const i = l.indexOf('=');
      if (i > 0) out[l.slice(0, i)] = l.slice(i + 1);
    }
    return out;
  }

  // ---- bootloader ----
  async reply(timeout) {
    const end = Date.now() + timeout;
    for (;;) {
      while (this.bin.length >= 9) {
        const i = this.bin.indexOf(0xaa);
        if (i < 0) { this.bin = []; break; }
        if (i > 0) this.bin.splice(0, i);
        if (this.bin.length < 9) break;
        const f = this.bin.slice(0, 9);
        if (f[8] === 0x55 && crc16(f.slice(1, 6)) === ((f[6] << 8) | f[7])) {
          this.bin.splice(0, 9);
          return { cmd: f[1], result: f[3] };
        }
        this.bin.splice(0, 1);
      }
      if (Date.now() >= end) return null;
      await sleep(2);
    }
  }

  async blCommand(cmd, seq = 0, data, timeout = 2000) {
    for (let t = 0; t < 3; t++) {
      this.bin = [];
      await this.write(frame(cmd, seq, data));
      const r = await this.reply(timeout);
      if (r && r.result !== 0xe1) return r.result;
    }
    return null;
  }

  // Flash a prepared .btf. log(text) reports steps, progress(0..1) the blocks.
  flash(btf, log, progress) {
    const run = async () => {
      if (!this.port) throw new Error('not connected');
      log('Asking the radio to restart into its bootloader...');
      await this.write('\r\nreboot\r\n');
      this.binaryMode = true;
      try {
        const t0 = Date.now();
        let found = false;
        let hinted = false;
        while (Date.now() - t0 < 60000) {
          if (!hinted && Date.now() - t0 > 4000) {
            hinted = true;
            log('No answer yet: if the radio did not restart, turn it off and on again now.');
          }
          this.bin = [];
          await this.write(frame(BL.PROBE));
          const r = await this.reply(50);
          if (r && r.cmd === BL.PROBE) { found = true; break; }
        }
        if (!found) throw new Error('no answer from the bootloader');
        await sleep(100);
        log('Bootloader answered. Writing...');
        const blocks = btf.length / BLOCK;
        const count = Math.max(blocks - 1, 1);
        const steps = [[BL.HELLO, new Uint8Array(0)], [BL.MODEL, btf.slice(0x3e0, 0x400)],
          [BL.COUNT, new Uint8Array([count >> 8, count & 0xff])]];
        for (const [cmd, data] of steps) {
          const r = await this.blCommand(cmd, 0, data);
          if (r !== BL.OK) throw new Error(`bootloader step ${cmd.toString(16)}: ${BL_ERRORS[r] || 'no reply'}`);
        }
        for (let i = 0; i < blocks; i++) {
          const r = await this.blCommand(BL.DATA, i, btf.slice(i * BLOCK, (i + 1) * BLOCK), 3000);
          if (r !== BL.OK) {
            throw new Error(`block ${i}: ${BL_ERRORS[r] || 'no reply'}. The radio waits in its bootloader: flash again.`);
          }
          progress((i + 1) / blocks);
        }
        await this.blCommand(BL.END);
        log(`Done in ${Math.round((Date.now() - t0) / 1000)} s. The radio restarts with the new firmware.`);
      } finally {
        this.bin = [];
        this.text = '';
        this.binaryMode = false;
      }
    };
    const p = this.busy.then(run, run);
    this.busy = p.catch(() => {});
    return p;
  }
}

window.PocketFox = { Radio, prepareFirmware, crc32 };
