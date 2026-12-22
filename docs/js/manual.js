// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Manual pages: the list of pages (one place), the side menu and the previous / next links. A link to an anchor of
// the one-page manual of before (manual.html#fm) goes on to the page that has it now.
'use strict';

const MANUAL = [
  ['manual.html', 'Start'],
  ['manual-install.html', 'Installing and going back'],
  ['manual-basics.html', 'Screens and keys'],
  ['manual-ft8.html', 'FT8 and FT4'],
  ['manual-cw.html', 'CW'],
  ['manual-paddle.html', 'Paddle cable'],
  ['manual-fm.html', 'FM'],
  ['manual-hfrx.html', 'HF receiver'],
  ['manual-log.html', 'QSO log'],
  ['manual-settings.html', 'Settings'],
  ['manual-workbench.html', 'Workbench'],
  ['manual-help.html', 'Safety and troubleshooting'],
];
const MOVED = { need: 'manual', first: 'manual', install: 'manual-install', screens: 'manual-basics',
  typing: 'manual-basics', signal: 'manual-basics', qso: 'manual-ft8', freq: 'manual-ft8', ft4: 'manual-ft8',
  menu: 'manual-settings', clock: 'manual-settings', cal: 'manual-settings', tune: 'manual-settings',
  log: 'manual-log', hfrx: 'manual-hfrx', cw: 'manual-cw', fm: 'manual-fm', safety: 'manual-help',
  trouble: 'manual-help', console: 'developer' };

(function () {
  const here = location.pathname.split('/').pop() || 'manual.html';
  const a = location.hash.slice(1);
  if (here === 'manual.html' && MOVED[a] && MOVED[a] !== 'manual' && !document.getElementById(a)) {
    location.replace(MOVED[a] + '.html#' + a);
    return;
  }
  const i = MANUAL.findIndex(([f]) => f === here);
  const nav = document.getElementById('mnav');
  if (nav) {
    nav.innerHTML = '<b>Manual</b>' + MANUAL.map(([f, t]) =>
      `<a href="${f}"${f === here ? ' aria-current="page"' : ''}>${t}</a>`).join('') +
      '<a href="index.html#faq">FAQ</a>';
  }
  const pager = document.getElementById('mpager');
  if (pager && i >= 0) {
    const prev = MANUAL[i - 1];
    const next = MANUAL[i + 1];
    pager.innerHTML = (prev ? `<a href="${prev[0]}">&larr; ${prev[1]}</a>` : '<span></span>') +
      (next ? `<a href="${next[0]}">${next[1]} &rarr;</a>` : '');
  }
})();
