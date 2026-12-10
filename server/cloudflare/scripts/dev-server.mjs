// Local end-to-end server: the Worker on http://127.0.0.1:8787 with a fresh local D1.
// Keys are generated in memory; connection info goes to .wrangler/dev-info.json (gitignored, no private key).
import { unstable_dev } from 'wrangler';
import { execFileSync } from 'node:child_process';
import { generateKeyPairSync, randomBytes } from 'node:crypto';
import { mkdirSync, mkdtempSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { sha256Hex } from '../src/lease.js';

process.env.WRANGLER_SEND_METRICS = 'false';
process.env.CI = 'true';
const path = (p) => fileURLToPath(new URL(p, import.meta.url));
const port = Number(process.env.DEV_PORT) || 8787;
if (await fetch(`http://127.0.0.1:${port}/`).then(() => true, () => false)) {
  console.error(`port ${port} is already in use (old dev server still running?); stop it or set DEV_PORT`);
  process.exit(1);
}
const base = path('../.wrangler');
mkdirSync(base, { recursive: true });
const { publicKey, privateKey } = generateKeyPairSync('rsa', { modulusLength: 2048 });
const appKeyHex = randomBytes(32).toString('hex');
const licenseId = randomBytes(24).toString('base64url');

// fresh state dir per start; old ones are removed best-effort (a locked one must not block a start)
for (const d of readdirSync(base)) if (d.startsWith('dev-state')) { try { rmSync(`${base}/${d}`, { recursive: true, force: true }); } catch {} }
const stateDir = mkdtempSync(`${base}/dev-state-`);
const d1 = (...a) => execFileSync(process.execPath, [path('../node_modules/wrangler/bin/wrangler.js'), 'd1', 'execute',
  'license-db', '--local', '--persist-to', stateDir, '--yes', ...a], { cwd: path('..'), stdio: 'ignore', timeout: 120000, windowsHide: true });
d1('--file', path('../schema.sql'));
d1('--command', `INSERT INTO licenses (license_hash, name, seats, created_at) VALUES ('${await sha256Hex(licenseId)}', 'Demo', 1, '${new Date().toISOString().slice(0, 19)}')`);

const worker = await unstable_dev(path('../src/index.js'), {
  config: path('../wrangler.toml'), ip: '127.0.0.1', port, persistTo: stateDir, logLevel: 'warn',
  vars: { SIGNING_KEY_PEM: privateKey.export({ type: 'pkcs8', format: 'pem' }), APP_KEY_HEX: appKeyHex },
  experimental: { disableExperimentalWarning: true },
});
const url = `http://127.0.0.1:${worker.port}`;
mkdirSync(path('../.wrangler'), { recursive: true });
writeFileSync(path('../.wrangler/dev-info.json'),
  JSON.stringify({ url, publicKeyPem: publicKey.export({ type: 'spki', format: 'pem' }), licenseId, appKeyHex }, null, 2));
console.log(`dev server on ${url} (info in .wrangler/dev-info.json); Ctrl+C or a line "stop" on stdin to stop`);
// stop workerd cleanly: Ctrl+C / SIGTERM / SIGBREAK, or the line "stop" on stdin
let stopping = false;
const stop = async () => {
  if (stopping) return;
  stopping = true;
  try { await worker.stop(); } catch {}
  process.exit(0);
};
for (const sig of ['SIGINT', 'SIGTERM', 'SIGBREAK']) process.on(sig, stop);
process.stdin.setEncoding('utf8');
process.stdin.on('data', (d) => { if (d.split(/\r?\n/).some((l) => l.trim() === 'stop')) stop(); });
