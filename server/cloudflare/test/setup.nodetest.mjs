// node --test (kept out of vitest on purpose): npm run test:setup
import test from 'node:test';
import assert from 'node:assert/strict';
import { createVerify } from 'node:crypto';
import { setDatabaseId, findDatabaseId, extractWorkerUrl, checkKeysDir, generateKeys } from '../scripts/setup.mjs';
import { fileURLToPath } from 'node:url';
import { existsSync, readFileSync, rmSync } from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { validName, configText, configPath, d1ExecuteArgs, deleteWorkerArgs, deleteDatabaseArgs, writeConfig, normalizeName, askName } from '../scripts/instance.mjs';
import { licenseIdFromInfo } from '../scripts/revoke-test.mjs';
import { importSigningKey } from '../src/lease.js';

const toml = 'name = "x"\n[[d1_databases]]\nbinding = "DB"\ndatabase_id = "00000000-0000-0000-0000-000000000000" # c\n[vars]\nA = "1"\n';

test('toml id replacement', () => {
  const r = setDatabaseId(toml, 'abc-123');
  assert.equal(r.status, 'set');
  assert.equal(r.text, toml.replace('00000000-0000-0000-0000-000000000000', 'abc-123'));
  assert.equal(setDatabaseId(r.text, 'abc-123').status, 'unchanged');
  const o = setDatabaseId(r.text, 'other');
  assert.equal(o.status, 'other');
  assert.equal(o.text, r.text);
  assert.equal(setDatabaseId('name = "x"\n', 'a').status, 'missing');
});

test('database id from d1 list json', () => {
  const j = JSON.stringify([{ uuid: 'u1', name: 'a' }, { uuid: 'u2', name: 'license-db' }]);
  assert.equal(findDatabaseId(j, 'license-db'), 'u2');
  assert.equal(findDatabaseId(j, 'nope'), null);
});

test('worker url extraction', () => {
  const nd = '{"type":"wrangler-session","version":1}\n{"type":"deploy","version":1,"targets":["license-server.me.workers.dev"]}\n';
  assert.equal(extractWorkerUrl(nd), 'https://license-server.me.workers.dev');
  assert.equal(extractWorkerUrl('Deployed license-server triggers\n  https://license-server.me.workers.dev\nVersion ID: x'), 'https://license-server.me.workers.dev');
  assert.equal(extractWorkerUrl('nothing'), null);
});

test('keys dir guard', () => {
  assert.throws(() => checkKeysDir(fileURLToPath(new URL('../keys', import.meta.url))));
  assert.throws(() => checkKeysDir(fileURLToPath(new URL('../../..', import.meta.url))));
  assert.doesNotThrow(() => checkKeysDir(process.env.USERPROFILE ? process.env.USERPROFILE + '\\k' : '/tmp/k'));
});

test('generated keys sign and verify', async () => {
  const k = generateKeys();
  assert.match(k.privatePem, /^-----BEGIN PRIVATE KEY-----/);
  assert.match(k.publicPem, /^-----BEGIN PUBLIC KEY-----/);
  assert.match(k.appKeyHex, /^[0-9a-f]{64}$/);
  const key = await importSigningKey(k.privatePem);
  const msg = new TextEncoder().encode('hello');
  const sig = Buffer.from(await crypto.subtle.sign('RSASSA-PKCS1-v1_5', key, msg));
  assert.ok(createVerify('SHA256').update(msg).verify(k.publicPem, sig));
});

test('instance name validation', () => {
  for (const ok of ['a', 'demo-app', 'licensemanager-test', 'app2', 'x'.repeat(54)]) assert.ok(validName(ok), ok);
  for (const bad of ['', 'Demo', '-a', 'a-', 'a_b', 'a b', 'a/b', '..', 'x'.repeat(55), undefined]) assert.ok(!validName(bad), String(bad));
});

test('per-instance config content', () => {
  const t = configText({ name: 'demo-app', dbId: 'id-123', compatibilityDate: '2026-12-01' });
  assert.match(t, /^name = "demo-app"$/m);
  assert.match(t, /^binding = "DB"$/m);
  assert.match(t, /^database_name = "demo-app-db"$/m);
  assert.match(t, /^database_id = "id-123"$/m);
  assert.match(t, /^LEASE_DAYS = "14"$/m);
  assert.match(t, /^MAX_RELEASES_PER_30_DAYS = "3"$/m);
  const main = /^main = "([^"]+)"$/m.exec(t)[1];
  assert.ok(existsSync(path.resolve(path.dirname(configPath('demo-app')), main)), 'main resolves to an existing file');
  assert.ok(readFileSync(path.resolve(path.dirname(configPath('demo-app')), main), 'utf8').includes('export default'));
});

test('license.mjs wrangler arguments', () => {
  const a = d1ExecuteArgs({ instance: 'demo-app' }, 'SELECT 1');
  assert.deepEqual(a, ['d1', 'execute', 'demo-app-db', '--remote', '--config', configPath('demo-app'), '--command', 'SELECT 1', '--yes']);
  assert.deepEqual(d1ExecuteArgs({ db: 'license-db', remote: false }, 'X'), ['d1', 'execute', 'license-db', '--local', '--command', 'X', '--yes']);
  assert.throws(() => d1ExecuteArgs({ instance: '../x' }, 'X'));
  const out = execFileSync(process.execPath, [fileURLToPath(new URL('../scripts/license.mjs', import.meta.url)), 'revoke', '--instance', 'demo-app', '--id', 'abc', '--dry-run'], { encoding: 'utf8' });
  assert.match(out, /^\[dry-run\].*demo-app-db --remote --config/);
});

test('delete arguments name the worker explicitly, with and without instance config', () => {
  const check = () => {
    const a = deleteWorkerArgs('demo-app');
    assert.deepEqual(a, ['delete', '--name', 'demo-app', '--force']);
    assert.equal(a.indexOf('demo-app'), a.indexOf('--name') + 1);
    assert.equal(a.filter((x) => x === 'demo-app').length, 1);
    assert.ok(!a.includes('--config') && !a.includes('license-server'));
    assert.deepEqual(deleteDatabaseArgs('demo-app'), ['d1', 'delete', 'demo-app-db', '--skip-confirmation']);
  };
  check(); // no config
  writeConfig('demo-app', 'id-1');
  try { assert.ok(existsSync(configPath('demo-app'))); check(); } finally { rmSync(path.dirname(configPath('demo-app')), { recursive: true, force: true }); }
  assert.throws(() => deleteWorkerArgs('Bad/Name'));
});

test('name normalization', () => {
  assert.equal(normalizeName('My App'), 'my-app');
  assert.equal(normalizeName('  Foo__Bar 2 '), 'foo-bar-2');
  assert.equal(normalizeName('---'), '');
  assert.equal(normalizeName('Ünï'), 'n');
  const long = normalizeName('a'.repeat(40) + ' ' + 'b'.repeat(40));
  assert.ok(validName(long) && long.length <= 54);
});

test('name prompt logic with scripted answers', async () => {
  const run = async (answers, opts) => {
    const said = [];
    const n = await askName(async () => answers.shift(), (t) => said.push(t), opts);
    return { n, said, left: answers.length };
  };
  const d = { prompt: 'p', defaultName: 'licensemanager-test' };
  assert.equal((await run([''], d)).n, 'licensemanager-test');
  assert.equal((await run(['My App'], d)).n, 'my-app');
  const r = await run(['---', '???', ' Foo '], d);
  assert.equal(r.n, 'foo');
  assert.equal(r.said.length, 3); // two rejections + one "Using the name"
  assert.equal((await run([''], { prompt: 'p' })).n, null); // delete: empty cancels
  assert.equal((await run(['x', 'unused'], { prompt: 'p' })).left, 1);
});

test('license id from info text', () => {
  assert.equal(licenseIdFromInfo('{"url":"u","licenseId":"abc123"}'), 'abc123');
  assert.equal(licenseIdFromInfo('{"url":"u"}'), null);
  assert.equal(licenseIdFromInfo('{"licenseId":""}'), null);
  assert.equal(licenseIdFromInfo('not json'), null);
});
