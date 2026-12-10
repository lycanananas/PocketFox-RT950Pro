// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Shared by the Install and Workbench pages: the connection bar (connect, disconnect, clock) and small helpers.
// A page sets PocketFox.page = { needRadio: [ids], connected(settings), notRunning(), disconnected() } first.
'use strict';

const $ = (id) => document.getElementById(id);
const radio = new PocketFox.Radio();

function download(name, data, type = 'text/plain') {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([data], { type }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

function stamp() {
  return new Date().toISOString().replace(/[-:]/g, '').slice(0, 15);
}

function page() {
  return PocketFox.page || {};
}

function setConnected(on, text) {
  $('dot').classList.toggle('on', on);
  $('state').textContent = text || (on ? 'Connected' : 'Not connected');
  $('connect').hidden = on;
  $('disconnect').hidden = !on;
  for (const id of page().needRadio || []) $(id).disabled = !on;
}

async function setClock() {
  await radio.command('time ' + Date.now());
  $('clockline').textContent = 'Clock set from this computer at ' + new Date().toISOString().slice(11, 19) + ' UTC.';
}

// After connecting or after the radio restarted: read the settings; null if PocketFoxFT8 is not answering.
async function afterConnect() {
  try {
    const s = await radio.settings();
    $('fwinfo').textContent = s.fw || '';
    if ($('autoclock').checked) await setClock();
    else $('clockline').textContent = 'Radio clock: ' + (s.clock || '?');
    setConnected(true, 'Connected');
    if (page().connected) page().connected(s);
    return s;
  } catch (e) {
    setConnected(true, 'Connected, but PocketFoxFT8 does not answer');
    $('fwinfo').textContent = '';
    if (page().notRunning) page().notRunning();
    return null;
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
  if (page().disconnected) page().disconnected();
};

window.addEventListener('DOMContentLoaded', () => {
  if (!PocketFox.Radio.supported()) {
    $('unsupported').hidden = false;
    $('connect').disabled = true;
  }
  setConnected(false);
});
