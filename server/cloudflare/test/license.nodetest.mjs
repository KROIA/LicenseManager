// node --test: license.mjs admin commands (npm run test:setup)
import test from 'node:test';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parse, plan, toFailure, execute, ArgError, normalizeLicenseId, generateLicenseId, groupLicenseId } from '../scripts/license.mjs';
import { classifyWranglerError } from '../scripts/instance.mjs';

const H = 'a'.repeat(64), HW = 'b'.repeat(64);
const P = (argv) => { const p = parse(argv); return plan(p.positionals[0], p.values); };
const bad = (argv, re) => assert.throws(() => P(argv), (e) => e instanceof ArgError && e.code === 'bad_argument' && (!re || re.test(e.message)), argv.join(' '));
const rowsOf = (...rs) => [{ results: rs }];

test('plan: SQL per command', () => {
  assert.match(P(['revoke', '--hash', H]).sql, new RegExp(`^UPDATE licenses SET revoked = 1 WHERE license_hash = '${H}' RETURNING`));
  assert.match(P(['unrevoke', '--hash', H]).sql, /revoked = 0/);
  const id = 'MyLicense_01';
  assert.match(P(['revoke', '--id', id]).sql, new RegExp(createHash('sha256').update(id).digest('hex')));
  assert.match(P(['seats', '--hash', H, '--seats', '5']).sql, /SET seats = 5 WHERE/);
  assert.match(P(['validity', '--hash', H, '--from', '2026-01-01', '--until', '']).sql, /SET valid_from = '2026-01-01', valid_until = '' WHERE/);
  assert.match(P(['validity', '--hash', H, '--until', '2027-01-01 10:00:00']).sql, /SET valid_until = '2027-01-01 10:00:00'/);
  const d = P(['data', '--hash', H, '--merge', '{"a":"1","b.c":"it\'s"}', '--remove', 'x,y.z']).sql;
  assert.match(d, /SET data = json_remove\(json_patch\(data, '\{"a":"1","b\.c":"it''s"\}'\), '\$\."x"', '\$\."y\.z"'\) WHERE/);
  assert.match(P(['data', '--all', '--remove', 'x']).sql, /^UPDATE licenses SET data = json_remove\(data, '\$\."x"'\) RETURNING/);
  assert.match(P(['free', '--hash', H, '--hardware', HW]).sql, new RegExp(`; DELETE FROM activations WHERE license_hash = '${H}' AND hardware_id = '${HW}' RETURNING`));
  assert.doesNotMatch(P(['free', '--hash', H, '--all']).sql, /hardware_id =/);
  const del = P(['delete', '--hash', H]).sql;
  assert.match(del, /DELETE FROM activations .*; DELETE FROM releases .*; DELETE FROM licenses .* RETURNING/);
  assert.match(P(['list']).sql, /releases30d/);
  assert.match(P(['snapshot']).sql, /AS licenses, .* AS activations, .* AS releases/);
  assert.match(P(['activations', '--hash', H]).sql, new RegExp(`WHERE license_hash = '${H}'`));
});

test('plan: add', () => {
  const a = P(['add', '--seats', '2', '--until', '2027-01-01', '--data', '{"edition":"pro"}']);
  assert.match(a.sql, /^INSERT INTO licenses .* VALUES \('[0-9a-f]{64}', '', '\{"edition":"pro"\}', 2, '', '2027-01-01', /);
  assert.match(a.id, /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$/);
  assert.deepEqual(Object.keys(a.shape()), ['id', 'hash']);
  assert.match(a.sql, new RegExp(createHash('sha256').update(a.id).digest('hex')));
  const r = P(['add', '--hash', H, '--name', 'x']);
  assert.equal(r.id, null);
  assert.deepEqual(r.shape(), { hash: H });
  assert.match(r.sql, new RegExp(`VALUES \\('${H}', 'x', '\\{\\}', 1`));
});

test('validation errors are bad_argument', () => {
  bad(['revoke'], /--hash/);
  bad(['revoke', '--hash', 'xyz'], /64/);
  bad(['revoke', '--hash', H.toUpperCase()]);
  bad(['revoke', '--hash', H, '--id', 'a']);
  bad(['revoke', '--id', "a'b"]);
  bad(['seats', '--hash', H, '--seats', '0']);
  bad(['seats', '--hash', H, '--seats', '1; DROP TABLE licenses']);
  bad(['seats', '--hash', H]);
  bad(['validity', '--hash', H]);
  bad(['validity', '--hash', H, '--until', '2027/01/01']);
  bad(['add', '--seats', 'x']);
  bad(['add', '--data', '{"A":"1"}'], /key/);
  bad(['add', '--data', '{"a":1}'], /strings/);
  bad(['add', '--data', '[1]']);
  bad(['add', '--data', '{"a":"' + 'x'.repeat(257) + '"}'], /256/);
  bad(['add', '--name', 'a\tb'], /control/);
  bad(['add', '--id', 'x']);
  bad(['data', '--hash', H]);
  bad(['data', '--hash', H, '--merge', '{"bad key":"1"}']);
  bad(['data', '--hash', H, '--remove', "a'b"]);
  bad(['data', '--all', '--hash', H, '--remove', 'a']);
  bad(['data', '--hash', H, '--merge', 'nope']);
  bad(['free', '--hash', H]);
  bad(['free', '--hash', H, '--all', '--hardware', HW]);
  bad(['free', '--hash', H, '--hardware', 'zz']);
  bad(['nope']);
  bad([]);
  assert.throws(() => parse(['revoke', '--bogus']), (e) => e instanceof ArgError);
});

test('result shapes from wrangler results', () => {
  assert.deepEqual(P(['revoke', '--hash', H]).shape(rowsOf({ x: 1 })), { changed: 1 });
  assert.throws(() => P(['revoke', '--hash', H]).shape(rowsOf()), (e) => e.code === 'not_found');
  assert.throws(() => P(['delete', '--hash', H]).shape([{ results: [] }, { results: [] }, { results: [] }]), (e) => e.code === 'not_found');
  assert.deepEqual(P(['delete', '--hash', H]).shape([{ results: [] }, { results: [] }, { results: [{ x: 1 }] }]), { deleted: 1 });
  assert.deepEqual(P(['free', '--hash', H, '--all']).shape(rowsOf()), { freed: 0 });
  assert.deepEqual(P(['data', '--all', '--remove', 'x']).shape(rowsOf()), { changed: 0 });
  assert.deepEqual(P(['data', '--all', '--remove', 'x']).shape(rowsOf({ x: 1 }, { x: 1 })), { changed: 2 });
  const l = P(['list']).shape(rowsOf({ hash: H, seats: 1, inUse: 0, validFrom: '', validUntil: '', revoked: 1, data: '{"a":"1"}', createdAt: 'c', releases30d: 0 }));
  assert.deepEqual(l.licenses[0].data, { a: '1' });
  assert.equal(l.licenses[0].revoked, true);
  const s = P(['snapshot']).shape(rowsOf({ licenses: '[]', activations: '[{"hash":"h","hardwareId":"x","firstSeen":"a","lastSeen":"b"}]', releases: null }));
  assert.deepEqual(s, { licenses: [], activations: [{ hash: 'h', hardwareId: 'x', firstSeen: 'a', lastSeen: 'b' }], releases: [], allowed: [] });
});

test('error mapping', () => {
  assert.deepEqual(toFailure(new ArgError('m')), { ok: false, error: 'bad_argument', message: 'm' });
  assert.equal(toFailure(Object.assign(new Error('m'), { code: 'not_found' })).error, 'not_found');
  assert.equal(toFailure(new Error('boom')).error, 'wrangler_failed');
  assert.equal(classifyWranglerError('You are not authenticated. Please run `wrangler login`'), 'not_logged_in');
  assert.equal(classifyWranglerError('X [code: 10000]'), 'not_logged_in');
  assert.equal(classifyWranglerError('D1 database not found [code: 7404]'), 'unknown_instance');
  assert.equal(classifyWranglerError('whatever'), 'wrangler_failed');
});

const script = fileURLToPath(new URL('../scripts/license.mjs', import.meta.url));
const run = (args) => spawnSync(process.execPath, [script, ...args], { encoding: 'utf8', cwd: tmpdir(), maxBuffer: 256 * 1024 * 1024, env: { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' } });

test('--json dry run and bad argument output (no wrangler call)', () => {
  const ok = run(['revoke', '--instance', 'demo-app', '--hash', H, '--json', '--dry-run']);
  assert.equal(ok.status, 0);
  assert.deepEqual(JSON.parse(ok.stdout), { ok: true, dryRun: true });
  assert.match(ok.stderr, /^\[dry-run\].*demo-app-db --remote --config .*--json/m);
  const e = run(['revoke', '--hash', 'bad', '--json']);
  assert.equal(e.status, 1);
  assert.equal(JSON.parse(e.stdout).error, 'bad_argument');
  const e2 = run(['revoke', '--hash', 'bad']);
  assert.equal(e2.status, 1);
  assert.match(e2.stderr, /usage: license\.mjs/);
});

test('every command against a local D1', () => {
  const dir = mkdtempSync(path.join(tmpdir(), 'lic-d1-'));
  try {
    const wr = fileURLToPath(new URL('../node_modules/wrangler/bin/wrangler.js', import.meta.url));
    const schema = fileURLToPath(new URL('../schema.sql', import.meta.url));
    const env = { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' };
    const sql = (q) => execFileSync(process.execPath, [wr, 'd1', 'execute', 'license-db', '--local', '--persist-to', dir, '--command', q, '--yes'], { encoding: 'utf8', env, stdio: 'pipe' });
    execFileSync(process.execPath, [wr, 'd1', 'execute', 'license-db', '--local', '--persist-to', dir, '--file', schema, '--yes'], { env, stdio: 'pipe' });
    const j = (...a) => { const r = run([...a, '--json', '--persist-to', dir]); return { status: r.status, out: JSON.parse(r.stdout) }; };
    const okj = (...a) => { const r = j(...a); assert.equal(r.status, 0, JSON.stringify(r.out)); assert.equal(r.out.ok, true); return r.out; };

    const added = okj('add', '--seats', '2', '--until', '2027-01-01', '--data', '{"edition":"pro","a.b":"1"}');
    assert.match(added.id, /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$/);
    const grouped = groupLicenseId(added.id).toLowerCase().replace('-', ' - ');
    assert.deepEqual(okj('revoke', '--id', grouped), { ok: true, changed: 1 });
    okj('unrevoke', '--id', added.id);
    const h = added.hash;
    assert.equal(h, createHash('sha256').update(added.id).digest('hex'));
    assert.equal(okj('add', '--hash', 'c'.repeat(64)).id, undefined);
    assert.equal(j('add', '--hash', 'c'.repeat(64)).out.error, 'bad_argument'); // exists

    let l = okj('list').licenses.find((x) => x.hash === h);
    assert.deepEqual(l, { hash: h, seats: 2, inUse: 0, validFrom: '', validUntil: '2027-01-01', revoked: false, data: { edition: 'pro', 'a.b': '1' }, createdAt: l.createdAt, releases30d: 0 });

    assert.deepEqual(okj('revoke', '--hash', h), { ok: true, changed: 1 });
    assert.equal(okj('list').licenses.find((x) => x.hash === h).revoked, true);
    okj('unrevoke', '--id', added.id);
    okj('seats', '--hash', h, '--seats', '3');
    okj('validity', '--hash', h, '--from', '2026-01-01', '--until', '');
    okj('data', '--hash', h, '--merge', '{"x":"1","edition":"basic"}', '--remove', 'a.b');
    okj('data', '--all', '--merge', '{"y":"2"}');
    l = okj('list').licenses.find((x) => x.hash === h);
    assert.deepEqual([l.seats, l.validFrom, l.validUntil, l.revoked, l.data], [3, '2026-01-01', '', false, { edition: 'basic', x: '1', y: '2' }]);
    assert.deepEqual(okj('data', '--all', '--remove', 'x,y').changed, 2);

    sql(`INSERT INTO activations VALUES ('${h}', '${HW}', '2026-01-01T00:00:00', '2026-01-02T00:00:00'), ('${h}', '${'d'.repeat(64)}', 'a', 'b'); INSERT INTO releases VALUES ('${h}', '${new Date().toISOString().slice(0, 19)}')`);
    const act = okj('activations', '--hash', h);
    assert.equal(act.activations.length, 2);
    assert.equal(act.releases.length, 1);
    const snap = okj('snapshot');
    assert.equal(snap.activations.length, 2);
    assert.equal(snap.releases.length, 1);
    assert.deepEqual([snap.licenses.find((x) => x.hash === h).inUse, snap.licenses.find((x) => x.hash === h).releases30d], [2, 1]);
    assert.deepEqual(okj('free', '--hash', h, '--hardware', HW), { ok: true, freed: 1 });
    assert.deepEqual(okj('free', '--hash', h, '--all'), { ok: true, freed: 1 });
    assert.equal(okj('free', '--hash', h, '--all').freed, 0);
    assert.equal(okj('activations', '--hash', h).releases.length, 1); // freeing does not touch releases

    for (const c of [['free', '--all'], ['activations'], ['revoke'], ['unrevoke'], ['seats', '--seats', '1'], ['validity', '--until', ''], ['data', '--remove', 'x'], ['delete']]) {
      const r = j(c[0], '--hash', 'e'.repeat(64), ...c.slice(1));
      assert.equal(r.status, 1, c[0]);
      assert.equal(r.out.error, 'not_found', c[0]);
    }
    assert.deepEqual(okj('delete', '--hash', h), { ok: true, deleted: 1 });
    assert.equal(sql(`SELECT COUNT(*) AS n FROM releases WHERE license_hash = '${h}'`).includes('"n": 0'), true);
    assert.equal(j('delete', '--hash', h).out.error, 'not_found');

    // human mode (as used by the batch files): no --json, exit code only
    assert.equal(run(['list', '--persist-to', dir]).status, 0);
    const hr = run(['revoke', '--persist-to', dir, '--id', 'whatever']);
    assert.equal(hr.status, 1);
    assert.match(hr.stderr, /license not found/);
    const sid = run(['add', '--persist-to', dir, '--data', '{"a":"1"}']);
    assert.equal(sid.status, 0);
    const id = /License id: (\S+)/.exec(sid.stdout)[1];
    assert.match(sid.stdout, /Product key \(the same id, grouped for typing\): ([A-Z2-9]{5}-){4}[A-Z2-9]{5}/);
    assert.match(run(['revoke', '--persist-to', dir, '--id', id]).stdout, /changed: 1/);

    // awkward characters round-trip through the real DB
    const odd = 'it\'s "q"; -- x\\ y';
    const a2 = okj('add', '--data', JSON.stringify({ odd }), '--name', odd);
    assert.equal(okj('list').licenses.find((x) => x.hash === a2.hash).data.odd, odd);
    okj('data', '--hash', a2.hash, '--merge', JSON.stringify({ odd2: odd }));
    assert.equal(okj('list').licenses.find((x) => x.hash === a2.hash).data.odd2, odd);
    assert.ok(sql(`SELECT name FROM licenses WHERE license_hash = '${a2.hash}'`).includes('\\"q\\"'));

    // restore removes orphan rows of a missing license, but never touches an existing one
    const orphan = 'f'.repeat(64);
    sql(`INSERT INTO activations VALUES ('${orphan}', '${HW}', 'a', 'b')`);
    okj('add', '--hash', orphan);
    assert.equal(okj('activations', '--hash', orphan).activations.length, 0);
    sql(`INSERT INTO activations VALUES ('${orphan}', '${HW}', 'a', 'b')`);
    assert.equal(j('add', '--hash', orphan).out.error, 'bad_argument');
    assert.equal(okj('activations', '--hash', orphan).activations.length, 1);
  } finally { rmSync(dir, { recursive: true, force: true }); }
});

test('dates: calendar, range, order', () => {
  for (const d of ['2026-02-30', '2026-13-01', '1969-12-31', '2026-01-01T99:99:99', '2026-01-01T24:00:00', '2026-01-01T00:60:00', '2026-1-1'])
    bad(['add', '--until', d]);
  assert.doesNotThrow(() => P(['add', '--from', '2024-02-29', '--until', '9999-12-31T23:59:59']));
  bad(['add', '--from', '2027-01-01', '--until', '2026-01-01'], /after/);
  bad(['validity', '--hash', H, '--from', '2027-01-02 10:00:00', '--until', '2027-01-01'], /after/);
  assert.doesNotThrow(() => P(['validity', '--hash', H, '--from', '2027-01-01 10:00:00', '--until', '2027-01-01'])); // date-only end is inclusive
  assert.doesNotThrow(() => P(['validity', '--hash', H, '--from', '2027-01-01', '--until', '2027-01-01T00:00:00']));
  assert.doesNotThrow(() => P(['validity', '--hash', H, '--from', '2030-01-01'])); // single side: not comparable here
});

test('property count limit', () => {
  const many = (n) => JSON.stringify(Object.fromEntries(Array.from({ length: n }, (_, i) => ['k' + i, 'v'])));
  assert.doesNotThrow(() => P(['add', '--data', many(64)]));
  bad(['add', '--data', many(65)], /64/);
  bad(['data', '--hash', H, '--merge', many(65)], /64/);
});

test('failure documents: injected wrangler failures', () => {
  const o = parse(['add', '--seats', '1', '--json']).values;
  const boom = (res) => { try { execute('add', o, { spawn: () => res }); } catch (e) { return e; } assert.fail('no throw'); };
  const e1 = boom({ status: 1, stdout: '', stderr: 'crash' });
  const f1 = toFailure(e1);
  assert.equal(f1.error, 'wrangler_failed');
  assert.match(f1.id, /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$/);
  assert.equal(f1.hash, createHash('sha256').update(f1.id).digest('hex'));
  const f2 = toFailure(boom({ error: Object.assign(new Error('x'), { code: 'ETIMEDOUT' }) }));
  assert.match(f2.message, /timed out/);
  assert.ok(f2.id);
  assert.match(toFailure(boom({ error: Object.assign(new Error('x'), { code: 'ENOBUFS' }) })).message, /too large/);
  assert.ok(toFailure(boom({ status: 0, stdout: 'garbage' })).id);
  assert.equal(toFailure(boom({ status: 1, stdout: JSON.stringify({ error: { text: 'UNIQUE constraint failed: licenses.license_hash' } }), stderr: '' })).error, 'bad_argument');
  // wrangler's real error comes from stdout; a dump is never used as the message
  const f3 = toFailure(boom({ status: 127, stdout: JSON.stringify({ error: { text: 'no such table: licenses', notes: [{ text: 'hint' }] } }), stderr: 'Assertion failed: libuv' }));
  assert.match(f3.message, /no such table: licenses\nhint/);
  const f4 = toFailure(boom({ status: 1, stdout: 'x'.repeat(5000), stderr: 'a'.repeat(5000) }));
  assert.ok(f4.message.length <= 2000);
  assert.doesNotMatch(f4.message, /^x+$/);
  // nothing was sent on bad_argument: no id
  assert.equal(toFailure(new ArgError('m')).id, undefined);
  const nf = (() => { try { execute('revoke', parse(['revoke', '--hash', H, '--json']).values, { spawn: () => ({ status: 0, stdout: JSON.stringify([{ results: [] }]) }) }); } catch (e) { return e; } })();
  assert.equal(nf.code, 'not_found');
});

test('real wrangler failure (database without schema); other working directory', () => {
  const dir = mkdtempSync(path.join(tmpdir(), 'lic-empty-'));
  try {
    const r = run(['list', '--json', '--persist-to', dir]);
    assert.equal(r.status, 1);
    const d = JSON.parse(r.stdout);
    assert.equal(d.error, 'wrangler_failed');
    assert.match(d.message, /no such table/i);
    assert.ok(d.message.length <= 2000);
  } finally { rmSync(dir, { recursive: true, force: true }); }
});

test('snapshot of 3000 licenses + 3000 activations on a local D1', { timeout: 240000 }, () => {
  const dir = mkdtempSync(path.join(tmpdir(), 'lic-big-'));
  try {
    const wr = fileURLToPath(new URL('../node_modules/wrangler/bin/wrangler.js', import.meta.url));
    const env = { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' };
    const exec = (file) => execFileSync(process.execPath, [wr, 'd1', 'execute', 'license-db', '--local', '--persist-to', dir, '--file', file, '--yes'], { env, stdio: 'pipe', maxBuffer: 256 * 1024 * 1024 });
    exec(fileURLToPath(new URL('../schema.sql', import.meta.url)));
    const lines = [];
    for (let i = 0; i < 3000; i++) {
      const h = createHash('sha256').update('big' + i).digest('hex');
      lines.push(`INSERT INTO licenses (license_hash, name, data, seats, created_at) VALUES ('${h}', 'n', '{"edition":"pro","note":"${'x'.repeat(100)}"}', 2, '2026-01-01T00:00:00');`);
      lines.push(`INSERT INTO activations VALUES ('${h}', '${createHash('sha256').update('hw' + i).digest('hex')}', '2026-01-01T00:00:00', '2026-01-02T00:00:00');`);
    }
    const f = path.join(dir, 'big.sql');
    writeFileSync(f, lines.join('\n'));
    exec(f);
    const r = run(['snapshot', '--json', '--persist-to', dir]);
    assert.equal(r.status, 0, r.stdout.slice(0, 300));
    const d = JSON.parse(r.stdout);
    assert.equal(d.licenses.length, 3000);
    assert.equal(d.activations.length, 3000);
  } finally { rmSync(dir, { recursive: true, force: true }); }
});

test('product key: generation and normalization', () => {
  const a = generateLicenseId(), b = generateLicenseId();
  assert.match(a, /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$/);
  assert.notEqual(a, b);
  assert.match(groupLicenseId(a), /^([A-Z2-9]{5}-){4}[A-Z2-9]{5}$/);
  const id = 'K7QMD4TXRB9HWPN2CFGV6JYAE';
  assert.equal(normalizeLicenseId('K7QMD-4TXRB-9HWPN-2CFGV-6JYAE'), id);
  assert.equal(normalizeLicenseId('k7qmd-4txrb-9hwpn-2cfgv-6jyae'), id);
  assert.equal(normalizeLicenseId(' K7QMD 4TXRB\t9HWPN  2CFGV - 6JYAE '), id);
  assert.equal(normalizeLicenseId(id), id);
  for (const same of ['aBc-DeF_ghi-JKL_mno-pqr-stu-vwx', 'K7QMD4TXRB9HWPN2CFGV6JYA', 'K7QMD4TXRB9HWPN2CFGV6JYAEE', 'K7QMD-4TXRB-9HWPN-2CFGV-6JYA0', 'K7QMD-4TXRB-9HWPN-2CFGV-6JYAI'])
    assert.equal(normalizeLicenseId(same), same);
  assert.equal(createHash('sha256').update(id).digest('hex'), P(['revoke', '--id', 'K7QMD-4TXRB-9HWPN-2CFGV-6JYAE']).sql.match(/[0-9a-f]{64}/)[0]);
  assert.equal(P(['revoke', '--id', 'k7qmd 4txrb 9hwpn 2cfgv 6jyae']).sql, P(['revoke', '--id', id]).sql);
  assert.match(P(['revoke', '--id', 'old_Id-with-dash']).sql, new RegExp(createHash('sha256').update('old_Id-with-dash').digest('hex')));
});

test('product key examples shared with the C++ library', async () => {
  const { readFileSync } = await import('node:fs');
  const ex = JSON.parse(readFileSync(new URL('./fixtures/product-keys.json', import.meta.url), 'utf8'));
  assert.ok(ex.length >= 14);
  for (const e of ex) {
    const id = normalizeLicenseId(e.input);
    assert.equal(id, e.id, JSON.stringify(e.input));
    const isKey = /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$/.test(id);
    assert.equal(isKey, e.isKey, JSON.stringify(e.input));
    assert.equal(e.grouped, isKey ? groupLicenseId(id) : id, JSON.stringify(e.input));
  }
});

const ids = (n) => Array.from({ length: n }, (_, i) => i.toString(16).padStart(64, '0'));
const A1 = ids(3).join(',');

test('plan: allow, add --allow, delete, snapshot', () => {
  const al = P(['allow', '--hash', H, '--set', A1]);
  assert.match(al.sql, /^CREATE TABLE IF NOT EXISTS allowed_hardware \(.*\); DELETE FROM allowed_hardware WHERE license_hash = '/);
  assert.match(al.sql, /INSERT INTO allowed_hardware .* FROM json_each\('\["0{64}","0{63}1","0{63}2"\]'\) WHERE EXISTS/);
  assert.match(al.sql, /DELETE FROM activations WHERE .* NOT IN \(SELECT hardware_id FROM allowed_hardware .*RETURNING 1 AS x; UPDATE licenses SET seats = 3 WHERE .* RETURNING 1 AS x$/);
  assert.deepEqual(al.shape([{}, {}, {}, { results: [{ x: 1 }, { x: 1 }] }, { results: [{ x: 1 }] }]), { allowed: 3, freed: 2 });
  assert.throws(() => al.shape([{}, {}, {}, { results: [] }, { results: [] }]), (e) => e.code === 'not_found');
  const cl = P(['allow', '--hash', H, '--clear']);
  assert.match(cl.sql, /DELETE FROM allowed_hardware WHERE license_hash = '.*'; UPDATE licenses SET seats = seats/);
  assert.deepEqual(cl.shape([{}, {}, { results: [{ x: 1 }] }]), { allowed: 0 });
  assert.throws(() => cl.shape([{}, {}, { results: [] }]), (e) => e.code === 'not_found');

  const a = P(['add', '--allow', A1]);
  assert.match(a.sql, /^CREATE TABLE IF NOT EXISTS allowed_hardware .*INSERT INTO licenses .* VALUES \('[0-9a-f]{64}', '', '\{\}', 3, .*; INSERT INTO allowed_hardware \(license_hash, hardware_id\) SELECT '[0-9a-f]{64}', value FROM json_each\(/);
  assert.match(P(['add', '--hash', H, '--allow', ids(1)[0]]).sql, /DELETE FROM allowed_hardware WHERE license_hash = .* AND NOT EXISTS/);
  assert.match(P(['add', '--hash', H]).sql, /DELETE FROM allowed_hardware WHERE license_hash = .* AND NOT EXISTS/);
  assert.doesNotMatch(P(['add']).sql, /allowed_hardware/);
  assert.match(P(['delete', '--hash', H]).sql, /DELETE FROM allowed_hardware WHERE license_hash = '.*'; DELETE FROM activations/);
  assert.match(P(['snapshot']).sql, /^CREATE TABLE IF NOT EXISTS allowed_hardware [\s\S]*AS allowed/);
  assert.deepEqual(P(['snapshot']).shape(rowsOf({ allowed: '[{"hash":"h","hardwareId":"x"}]' })).allowed, [{ hash: 'h', hardwareId: 'x' }]);
});

test('allow validation errors are bad_argument', () => {
  bad(['allow', '--hash', H]);
  bad(['allow', '--hash', H, '--set', A1, '--clear']);
  bad(['allow', '--set', A1]);
  bad(['allow', '--hash', H, '--set', '']);
  bad(['allow', '--hash', H, '--set', 'zz'], /64 lowercase hex/);
  bad(['allow', '--hash', H, '--set', ids(1)[0].toUpperCase().replace(/0/g, 'A')]);
  bad(['allow', '--hash', H, '--set', ids(1)[0] + ',' + ids(1)[0]], /duplicate/);
  bad(['allow', '--hash', H, '--set', ids(1)[0] + ',']);
  bad(['allow', '--hash', H, '--set', ids(251).join(',')], /at most 250/);
  assert.doesNotThrow(() => P(['allow', '--hash', H, '--set', ids(250).join(',')]));
  bad(['add', '--allow', A1, '--seats', '2'], /exclude/);
  bad(['add', '--allow', 'nothex']);
  bad(['add', '--allow', ids(251).join(',')], /at most 250/);
});

test('command line length with 250 ids', () => {
  const list = ids(250).join(',');
  const tool = ['allow', '--id', 'K7QMD4TXRB9HWPN2CFGV6JYAE', '--set', list, '--json'].join(' ');
  const r = execute('allow', { id: 'K7QMD4TXRB9HWPN2CFGV6JYAE', set: list, json: true, 'dry-run': true });
  const wrangler = [process.execPath, ...r.args].map((x) => JSON.stringify(x)).join(' ');
  console.log(`# allow with 250 ids: tool command line ${tool.length} chars, wrangler command line ${wrangler.length} chars`);
  assert.ok(tool.length < 20000 && wrangler.length < 24000);
});

test('PC list against a local D1 (also on an old 3-table database)', () => {
  const dir = mkdtempSync(path.join(tmpdir(), 'lic-allow-'));
  try {
    const wr = fileURLToPath(new URL('../node_modules/wrangler/bin/wrangler.js', import.meta.url));
    const env = { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' };
    const sql = (q) => execFileSync(process.execPath, [wr, 'd1', 'execute', 'license-db', '--local', '--persist-to', dir, '--command', q, '--yes', '--json'], { encoding: 'utf8', env, stdio: 'pipe' });
    const rowsq = (q) => JSON.parse(sql(q)).at(-1).results;
    // old schema: no allowed_hardware
    const old = readFileSync(fileURLToPath(new URL('../schema.sql', import.meta.url)), 'utf8').replace(/CREATE TABLE IF NOT EXISTS allowed_hardware[\s\S]*?\r?\n\);\r?\n/, '');
    assert.doesNotMatch(old, /allowed_hardware/);
    const f = path.join(dir, 'old.sql');
    writeFileSync(f, old);
    execFileSync(process.execPath, [wr, 'd1', 'execute', 'license-db', '--local', '--persist-to', dir, '--file', f, '--yes'], { env, stdio: 'pipe' });
    const j = (...a) => { const r = run([...a, '--json', '--persist-to', dir]); return { status: r.status, out: JSON.parse(r.stdout) }; };
    const okj = (...a) => { const r = j(...a); assert.equal(r.status, 0, JSON.stringify(r.out)); return r.out; };
    const [x, y, z] = ids(3);

    // snapshot on the old DB creates the table and has an empty allowed part
    assert.deepEqual(okj('snapshot').allowed, []);

    const a = okj('add', '--allow', `${x},${y}`);
    let l = okj('list').licenses.find((q) => q.hash === a.hash);
    assert.equal(l.seats, 2);
    assert.deepEqual(okj('snapshot').allowed, [{ hash: a.hash, hardwareId: x }, { hash: a.hash, hardwareId: y }]);

    // allow --set: frees activations of unlisted ids, seats = N, old rows replaced
    sql(`INSERT INTO activations VALUES ('${a.hash}', '${x}', 'a', 'b'), ('${a.hash}', '${y}', 'a', 'b'), ('${a.hash}', '${H}', 'a', 'b')`);
    assert.deepEqual(okj('allow', '--hash', a.hash, '--set', `${y},${z}`), { ok: true, allowed: 2, freed: 2 });
    assert.deepEqual(rowsq(`SELECT hardware_id AS h FROM activations WHERE license_hash = '${a.hash}'`).map((q) => q.h), [y]);
    assert.deepEqual(okj('snapshot').allowed.map((q) => q.hardwareId).sort(), [y, z]);
    assert.deepEqual(okj('allow', '--id', a.id, '--set', x), { ok: true, allowed: 1, freed: 1 });
    assert.equal(okj('list').licenses.find((q) => q.hash === a.hash).seats, 1);

    // another license is untouched
    const b = okj('add', '--allow', z);
    okj('allow', '--hash', a.hash, '--set', `${x},${y}`);
    assert.equal(okj('snapshot').allowed.filter((q) => q.hash === b.hash).length, 1);

    // clear
    assert.deepEqual(okj('allow', '--hash', a.hash, '--clear'), { ok: true, allowed: 0 });
    assert.equal(okj('snapshot').allowed.filter((q) => q.hash === a.hash).length, 0);
    assert.equal(okj('list').licenses.find((q) => q.hash === a.hash).seats, 2); // clear keeps the seats

    // not_found: nothing is written
    const nf = 'e'.repeat(64);
    for (const c of [['--set', x], ['--clear']]) { const r = j('allow', '--hash', nf, ...c); assert.equal(r.status, 1); assert.equal(r.out.error, 'not_found'); }
    assert.equal(rowsq(`SELECT COUNT(*) AS n FROM allowed_hardware WHERE license_hash = '${nf}'`)[0].n, 0);

    // delete and restore clean the list
    assert.deepEqual(okj('delete', '--hash', b.hash), { ok: true, deleted: 1 });
    assert.equal(rowsq(`SELECT COUNT(*) AS n FROM allowed_hardware WHERE license_hash = '${b.hash}'`)[0].n, 0);
    sql(`INSERT INTO allowed_hardware VALUES ('${nf}', '${x}')`);
    okj('add', '--hash', nf);
    assert.equal(rowsq(`SELECT COUNT(*) AS n FROM allowed_hardware WHERE license_hash = '${nf}'`)[0].n, 0);
    okj('add', '--hash', 'd'.repeat(64), '--allow', x);
    assert.equal(j('add', '--hash', 'd'.repeat(64), '--allow', y).out.error, 'bad_argument'); // exists: list not replaced
    assert.deepEqual(okj('snapshot').allowed.filter((q) => q.hash === 'd'.repeat(64)).map((q) => q.hardwareId), [x]);

    // 250 ids through the real wrangler
    const big = okj('add', '--allow', ids(250).join(','));
    assert.equal(okj('list').licenses.find((q) => q.hash === big.hash).seats, 250);
    assert.equal(rowsq(`SELECT COUNT(*) AS n FROM allowed_hardware WHERE license_hash = '${big.hash}'`)[0].n, 250);
    assert.deepEqual(okj('allow', '--hash', big.hash, '--set', ids(250).reverse().join(',')), { ok: true, allowed: 250, freed: 0 });
  } finally { rmSync(dir, { recursive: true, force: true }); }
});

test('log-fetch / log-clear: plans, validation, local D1 (also on a database without the table)', () => {
  assert.match(P(['log-fetch']).sql, /CREATE TABLE IF NOT EXISTS requests .*WHERE id > 0 ORDER BY id LIMIT 5000/);
  assert.match(P(['log-fetch', '--after', '7', '--limit', '20000']).sql, /WHERE id > 7 ORDER BY id LIMIT 20000/);
  assert.match(P(['log-clear', '--upto', '9']).sql, /DELETE FROM requests WHERE id IN \(SELECT id FROM requests WHERE id <= 9 ORDER BY id LIMIT 20000\) RETURNING/);
  bad(['log-fetch', '--limit', '0'], /limit/);
  bad(['log-fetch', '--limit', '20001'], /limit/);
  bad(['log-fetch', '--after', 'x']);
  bad(['log-clear']);
  bad(['log-clear', '--upto', '1; DROP TABLE licenses']);
  const dir = mkdtempSync(path.join(tmpdir(), 'lic-log-'));
  try {
    const wr = fileURLToPath(new URL('../node_modules/wrangler/bin/wrangler.js', import.meta.url));
    const env = { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' };
    const sql = (q) => execFileSync(process.execPath, [wr, 'd1', 'execute', 'license-db', '--local', '--persist-to', dir, '--command', q, '--yes', '--json'], { encoding: 'utf8', env, stdio: 'pipe' });
    const j = (...a) => { const r = run([...a, '--json', '--persist-to', dir]); return { status: r.status, out: JSON.parse(r.stdout) }; };
    const okj = (...a) => { const r = j(...a); assert.equal(r.status, 0, JSON.stringify(r.out)); return r.out; };
    // no schema applied at all: the commands create the table
    assert.deepEqual(okj('log-fetch'), { ok: true, rows: [], maxId: 0, minId: 0 });
    for (let i = 1; i <= 5; i++) sql(`INSERT INTO requests (at, license_hash, hardware_id, endpoint, result) VALUES ('2026-01-01T00:00:0${i}', '${H}', '${HW}', 'lease', '${i === 5 ? 'no_seats' : 'ok'}')`);
    let f = okj('log-fetch');
    assert.equal(f.rows.length, 5);
    assert.deepEqual(f.rows[4], { id: 5, at: '2026-01-01T00:00:05', hash: H, hardwareId: HW, endpoint: 'lease', result: 'no_seats' });
    assert.equal(f.maxId, 5); assert.equal(f.minId, 1);
    f = okj('log-fetch', '--after', '2', '--limit', '2');
    assert.deepEqual(f.rows.map((r) => r.id), [3, 4]);
    assert.equal(f.maxId, 5);
    assert.deepEqual(okj('log-clear', '--upto', '3'), { ok: true, deleted: 3, remaining: 0 });
    f = okj('log-fetch');
    assert.deepEqual(f.rows.map((r) => r.id), [4, 5]);
    assert.equal(f.minId, 4);
    assert.deepEqual(okj('log-clear', '--upto', '3'), { ok: true, deleted: 0, remaining: 0 });
    assert.deepEqual(okj('log-clear', '--upto', '99'), { ok: true, deleted: 2, remaining: 0 });
    // bounded per call: 20001 rows -> 20000 deleted, 1 remaining, the next call finishes it
    sql("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 20001) INSERT INTO requests (at, endpoint, result) SELECT '2026-01-01T00:00:00', 'status', 'ok' FROM n");
    assert.deepEqual(okj('log-clear', '--upto', '99999'), { ok: true, deleted: 20000, remaining: 1 });
    assert.deepEqual(okj('log-clear', '--upto', '99999'), { ok: true, deleted: 1, remaining: 0 });
    assert.deepEqual(okj('log-fetch'), { ok: true, rows: [], maxId: 0, minId: 0 });
  } finally { rmSync(dir, { recursive: true, force: true }); }
});
