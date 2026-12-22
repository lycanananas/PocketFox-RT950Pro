// SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
// SPDX-License-Identifier: GPL-3.0-only
// Every page: the releases this site offers. The release workflow (tools/site.sh) writes release.json next to the
// pages, {stable, rc}, and puts the firmware files under fw/; a site built from a plain checkout has neither and
// calls itself a development version.
'use strict';

window.PocketFoxRelease = fetch('release.json', { cache: 'no-cache' })
  .then((r) => (r.ok ? r.json() : null))
  .catch(() => null);

// release.json as {stable, rc}; a page from before release candidates had one release at the top level
function pfReleases(rel) {
  if (!rel) return {};
  if (rel.stable || rel.rc) return { stable: rel.stable || null, rc: rel.rc || null };
  return rel.version ? { stable: rel, rc: null } : {};
}

window.addEventListener('DOMContentLoaded', async () => {
  const el = document.getElementById('site-version');
  if (!el) return;
  const { stable, rc } = pfReleases(await window.PocketFoxRelease);
  if (!stable && !rc) {
    el.textContent = 'Development version (not a release).';
    return;
  }
  el.textContent = '';
  const link = (r, what) => {
    const a = document.createElement('a');
    a.href = r.url || 'https://github.com/lycanananas/PocketFox-RT950Pro/releases';
    a.textContent = what + ' ' + r.version + (r.date ? ' (' + r.date + ')' : '');
    return a;
  };
  if (rc) el.append(link(rc, 'Beta')); // a release candidate, shown as the beta: the newest, offered first
  if (stable && rc) el.append(', ');
  if (stable) el.append(link(stable, 'stable'));
  el.append(rc ? '. The manual describes the beta.' : '. The pages and the firmware come from the same release.');
});
