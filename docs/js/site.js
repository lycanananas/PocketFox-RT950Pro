// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Every page: the release this site belongs to. The release workflow writes release.json next to the pages and puts
// the firmware file under fw/; a site built from a plain checkout has neither and calls itself a development version.
'use strict';

window.PocketFoxRelease = fetch('release.json', { cache: 'no-cache' })
  .then((r) => (r.ok ? r.json() : null))
  .catch(() => null);

window.addEventListener('DOMContentLoaded', async () => {
  const el = document.getElementById('site-version');
  if (!el) return;
  const rel = await window.PocketFoxRelease;
  if (rel && rel.version) {
    el.textContent = '';
    const a = document.createElement('a');
    a.href = rel.url || 'https://github.com/lycanananas/PocketFoxFT8-RT950Pro/releases';
    a.textContent = 'Version ' + rel.version + (rel.date ? ' (' + rel.date + ')' : '');
    el.append(a, '. The pages and the firmware come from the same release.');
  } else {
    el.textContent = 'Development version (not a release).';
  }
});
