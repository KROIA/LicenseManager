#!/usr/bin/env node
// Lists an instance's licenses and revokes its test license (id read from <keys-dir>/online-example-info.json).
import { spawnSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { homedir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { createInterface } from 'node:readline/promises';
import { DEFAULT_NAME, askName, root, validName } from './instance.mjs';

// licenseId from the info file text, or null (broken JSON, field missing or not a string).
export function licenseIdFromInfo(text) {
  try {
    const id = JSON.parse(text).licenseId;
    return typeof id === 'string' && id !== '' ? id : null;
  } catch { return null; }
}

async function main() {
  const { values: o } = parseArgs({ options: { name: { type: 'string' }, 'keys-dir': { type: 'string' }, 'dry-run': { type: 'boolean' } } });
  let name = o.name;
  if (!name) {
    const rl = createInterface({ input: process.stdin, output: process.stdout });
    name = await askName((q) => rl.question(q), console.log, { prompt: `Application name [${DEFAULT_NAME}]: `, defaultName: DEFAULT_NAME });
    rl.close();
  }
  if (!validName(name)) throw new Error(`bad name "${name}"`);
  const keysDir = o['keys-dir'] ?? path.join(process.env.USERPROFILE || homedir(), 'LicenseManagerKeys', name);
  const infoPath = path.join(keysDir, 'online-example-info.json');
  let id = null;
  try { id = licenseIdFromInfo(readFileSync(infoPath, 'utf8')); } catch { /* handled below */ }
  if (!id) {
    console.error(`No test license id found in ${infoPath}.\nRun setup-cloudflare.bat and answer y to the test license question.`);
    process.exit(1);
  }
  const lic = (...a) => spawnSync(process.execPath, [path.join(root, 'scripts', 'license.mjs'), ...a, '--instance', name, ...(o['dry-run'] ? ['--dry-run'] : [])],
    { cwd: root, stdio: 'inherit', timeout: 300000, windowsHide: true });
  if (lic('list').status !== 0) { console.error('list failed'); process.exit(1); }
  if (lic('revoke', '--id', id).status !== 0) { console.error('revoke failed'); process.exit(1); }
  console.log(`
Test license of "${name}" is revoked.
Next: from the repository root run
  build\\Debug\\OnlineExample.exe "${infoPath}"
Step 1 must now show "check=revoked, server=revoked" (printed as FAIL, because the example expects a valid license).
Undo: node scripts/license.mjs unrevoke --instance ${name} --id <licenseId field of ${infoPath}>`);
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((e) => { console.error('error: ' + e.message); process.exit(1); });
}
