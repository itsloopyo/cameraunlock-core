#!/usr/bin/env node
// sync-discord-announce.mjs over throwaway repos holding core's own two reusable workflows with
// their synced steps gone stale. Run: pixi run test-sync-discord-announce. Needs python with PyYAML.

import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const scripts = dirname(fileURLToPath(import.meta.url));
const workflows = join(scripts, '..', '.github', 'workflows');
const work = mkdtempSync(join(tmpdir(), 'sync-discord-announce-'));
const original = (file) => readFileSync(join(workflows, file), 'utf8').replace(/\r\n/g, '\n');

function sync(file, text) {
  const repo = join(work, file);
  const path = join(repo, '.github', 'workflows', file);
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(path, text);
  const said = execFileSync('node', [join(scripts, 'sync-discord-announce.mjs'), '--apply', repo], { encoding: 'utf8' });
  return { said, text: readFileSync(path, 'utf8') };
}

const stale = (text) => {
  const old = text.replace("username = 'Mod Releases'", "username = 'Old Name'").replace('Catalog already pins', 'Already pins');
  assert.notEqual(old, text);
  return old;
};

try {
  for (const file of ['release-mod.yml', 'promote-mod.yml']) {
    const text = original(file);
    assert.match(sync(file, text).said, /CURRENT/, `${file} differs from the templates: run sync-discord-announce.mjs --apply`);
    // Step order, each step's own `if:` and the comments between steps all come back as they were.
    assert.equal(sync(file, stale(text)).text, text, `${file}: updating the synced steps changed something else`);
  }
  const promote = original('promote-mod.yml');
  const at = (name) => promote.indexOf(`- name: ${name}`);
  assert.ok(at('List it as stable') > 0 && at('List it as stable') < at('Sync Lopari') && at('Sync Lopari') < at('Announce release'),
    'promote-mod.yml announces last, so a run that failed can be run again without a second announcement');
  console.log('sync-discord-announce: all checks passed');
} finally {
  rmSync(work, { recursive: true, force: true });
}
