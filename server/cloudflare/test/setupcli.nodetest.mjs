// node --test: setup.mjs options for the License Management Tool (npm run test:setup). No account, no network: wrangler is stubbed.
import test from 'node:test';
import assert from 'node:assert/strict';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { randomBytes } from 'node:crypto';
import { run, parseLimits, setConfigVars, unsetVars, readKeysEnv, latestDeployment, accountFromWhoami, failureDoc, generateKeys } from '../scripts/setup.mjs';
import { configPath, configText, writeConfig } from '../scripts/instance.mjs';
import path from 'node:path';

const DB_ID = '11111111-2222-3333-4444-555555555555';
const keys = generateKeys();
const APP = randomBytes(32).toString('hex');

// stub for spawnSync: records every call; `state.loggedIn` controls whoami
function stub(state = {}) {
  const calls = [];
  const spawn = (cmd, args, opts = {}) => {
    const sub = args.slice(1);
    calls.push({ sub, env: { ...opts.env }, input: opts.input, stdio: opts.stdio });
    const ok = (stdout = '') => ({ status: 0, stdout, stderr: '' });
    const key = sub.slice(0, 2).join(' ');
    if (key === 'whoami --json') return state.whoamiBroken ? { status: 1, stdout: '', stderr: 'crash' } : state.loggedIn === false ? { status: 1, stdout: '{"loggedIn":false}', stderr: '' } : ok(JSON.stringify({ accounts: [{ name: 'Test Account' }] }));
    if (sub[0] === 'secret' && sub[1] === 'list') {
      if (state.secrets === 'live') return ok(JSON.stringify([{ name: 'SIGNING_KEY_PEM', type: 'secret_text' }]));
      if (state.secrets === 'error') return { status: 1, stdout: '', stderr: 'network down' };
      return { status: 1, stdout: JSON.stringify({ error: { text: 'This Worker does not exist on your account. [code: 10007]' } }), stderr: '' };
    }
    if (state.failAt && (sub.join(' ') + ' ').startsWith(state.failAt + ' ') ) return { status: 1, stdout: state.failOut ?? '', stderr: 'failed' };
    if (sub[0] === 'd1' && sub[1] === 'list') return ok(JSON.stringify(state.noDb ? [] : [{ name: state.db, uuid: DB_ID }]));
    if (sub[0] === 'd1' && sub[1] === 'create') { state.noDb = false; return ok(); }
    if (sub[0] === 'deployments') { if (state.deploymentsFail) throw new Error('boom'); if (state.noDeployments) return ok('[]'); return ok(JSON.stringify([{ created_on: '2026-12-01T10:00:00Z' }, { created_on: '2026-12-05T10:00:00Z' }])); }
    if (state.failAt && sub.join(' ').startsWith(state.failAt)) return { status: 1, stdout: state.failOut ?? '', stderr: 'failed' };
    if (sub[0] === 'deploy') { writeFileSync(opts.env.WRANGLER_OUTPUT_FILE_PATH, state.noTarget ? '' : JSON.stringify({ type: 'deploy', targets: ['x.me.workers.dev'] }) + '\n'); return ok(); }
    return ok(); // secret put, d1 execute, delete, d1 delete
  };
  return { spawn, calls };
}

// runs setup.mjs in process; returns {code, stdout (document writes), logs (console.log), errs (console.error)}
async function exec(argv, deps) {
  const writes = [], logs = [], errs = [];
  const ol = console.log, oe = console.error;
  console.log = (...a) => logs.push(a.join(' '));
  console.error = (...a) => errs.push(a.join(' '));
  try { const code = await run(argv, { ...deps, stdout: (t) => writes.push(t) }); return { code, writes, logs, errs }; }
  finally { console.log = ol; console.error = oe; }
}
const withInstance = async (name, fn) => { try { return await fn(); } finally { rmSync(path.dirname(configPath(name)), { recursive: true, force: true }); } };
const uniq = () => 'lmtest-' + randomBytes(4).toString('hex');

test('parseLimits', () => {
  assert.deepEqual(parseLimits({}), { leaseDays: undefined, maxReleases: undefined, logMaxRows: undefined });
  assert.deepEqual(parseLimits({ 'lease-days': '1', 'max-releases': '0' }), { leaseDays: 1, maxReleases: 0, logMaxRows: undefined });
  assert.deepEqual(parseLimits({ 'lease-days': '365', 'max-releases': '100' }), { leaseDays: 365, maxReleases: 100, logMaxRows: undefined });
  assert.equal(parseLimits({ 'log-max-rows': '2000000' }).logMaxRows, 2000000);
  assert.equal(parseLimits({ 'log-max-rows': '0' }).logMaxRows, 0);
  for (const v of ['2000001', '-1', 'x', '']) assert.throws(() => parseLimits({ 'log-max-rows': v }), (e) => e.code === 'bad_argument', v);
  for (const bad of [{ 'lease-days': '0' }, { 'lease-days': '366' }, { 'lease-days': '1.5' }, { 'lease-days': 'x' }, { 'lease-days': '' }, { 'max-releases': '101' }, { 'max-releases': '-1' }])
    assert.throws(() => parseLimits(bad), (e) => e.code === 'bad_argument', JSON.stringify(bad));
});

test('setConfigVars keeps values unless an option is given', () => {
  const t = configText({ name: 'x', dbId: 'id', compatibilityDate: '2026-12-01', leaseDays: '21', maxReleases: '5' });
  assert.equal(setConfigVars(t, {}), t);
  const u = setConfigVars(t, { leaseDays: 30 });
  assert.match(u, /^LEASE_DAYS = "30"$/m);
  assert.match(u, /^MAX_RELEASES_PER_30_DAYS = "5"$/m);
  assert.match(setConfigVars(t, { maxReleases: 0 }), /^MAX_RELEASES_PER_30_DAYS = "0"$/m);
  assert.match(t, /^LOG_MAX_ROWS = "100000"$/m);
  assert.match(setConfigVars(t, { logMaxRows: 0 }), /^LOG_MAX_ROWS = "0"$/m);
  // a config written before LOG_MAX_ROWS existed gets the line appended; the check then passes
  const old = t.replace(/LOG_MAX_ROWS.*\n/, '');
  assert.doesNotMatch(old, /LOG_MAX_ROWS/);
  const nu = setConfigVars(old, { logMaxRows: 500 });
  assert.match(nu, /^LOG_MAX_ROWS = "500"$/m);
  assert.equal(unsetVars(nu, { logMaxRows: 500 }), null);
  assert.equal(unsetVars(old, { logMaxRows: 500 }), 'LOG_MAX_ROWS');
});

test('readKeysEnv: missing and malformed variables', () => {
  assert.deepEqual(readKeysEnv({ LM_SIGNING_KEY_PEM: keys.privatePem, LM_APP_KEY_HEX: APP }), { pem: keys.privatePem, appKeyHex: APP });
  for (const env of [{}, { LM_SIGNING_KEY_PEM: keys.privatePem }, { LM_APP_KEY_HEX: APP }, { LM_SIGNING_KEY_PEM: 'not a key', LM_APP_KEY_HEX: APP },
    { LM_SIGNING_KEY_PEM: keys.publicPem, LM_APP_KEY_HEX: APP }, { LM_SIGNING_KEY_PEM: keys.privatePem, LM_APP_KEY_HEX: APP.toUpperCase() },
    { LM_SIGNING_KEY_PEM: keys.privatePem, LM_APP_KEY_HEX: 'ab' }]) {
    assert.throws(() => readKeysEnv(env), (e) => e.code === 'bad_argument' && !e.message.includes(APP) && !e.message.includes('PRIVATE KEY-----\n'), JSON.stringify(Object.keys(env)));
  }
});

test('pure helpers: deployments, account, failure document', () => {
  assert.equal(latestDeployment(JSON.stringify([{ created_on: '2026-12-01T10:00:00Z' }, { created_on: '2026-12-05T10:00:00Z' }])), '2026-12-05T10:00:00Z');
  assert.equal(latestDeployment('[]'), null);
  assert.equal(latestDeployment('garbage'), null);
  assert.equal(accountFromWhoami(JSON.stringify({ accounts: [{ name: 'A' }, { name: 'B' }] })), 'A, B');
  assert.equal(accountFromWhoami('x'), null);
  const f = failureDoc(Object.assign(new Error('x'.repeat(5000)), { code: 'wrangler_failed' }));
  assert.ok(f.message.length <= 2000);
  assert.equal(failureDoc(new Error('m')).error, 'wrangler_failed');
});

test('bad arguments become one JSON failure document', async () => {
  for (const argv of [['--lease-days', '0'], ['--lease-days', '366', '--name', 'a'], ['--max-releases', '101'], ['--yes'], ['--name', 'Bad Name'], ['--keys-env', '--name', 'a', '--yes'], ['--keys-env', '--test-license', '--name', 'a', '--yes']]) {
    const saved = [process.env.LM_SIGNING_KEY_PEM, process.env.LM_APP_KEY_HEX];
    delete process.env.LM_SIGNING_KEY_PEM; delete process.env.LM_APP_KEY_HEX;
    const r = await exec([...argv, '--json'], stub());
    assert.equal(r.code, 1, argv.join(' '));
    assert.equal(r.writes.length, 1);
    assert.equal(JSON.parse(r.writes[0]).error, 'bad_argument', argv.join(' '));
    assert.equal(r.logs.length, 0);
    [process.env.LM_SIGNING_KEY_PEM, process.env.LM_APP_KEY_HEX] = saved.map((v) => v ?? '');
    if (!saved[0]) { delete process.env.LM_SIGNING_KEY_PEM; delete process.env.LM_APP_KEY_HEX; }
  }
});

test('--status: logged out is not an error; with a name; lookup failure gives null', async () => {
  const out = await exec(['--status', '--json'], stub({ loggedIn: false }));
  assert.equal(out.code, 0);
  assert.deepEqual(out.writes.map((w) => JSON.parse(w)), [{ ok: true, loggedIn: false, account: null }]);
  assert.equal(out.logs.length, 0);

  const name = uniq();
  await withInstance(name, async () => {
    const st = stub({ db: name + '-db' });
    const a = JSON.parse((await exec(['--status', '--json', '--name', name], st)).writes[0]);
    assert.deepEqual(a, { ok: true, loggedIn: true, account: 'Test Account', instanceConfig: false, databaseId: null, lastDeployment: '2026-12-05T10:00:00Z' });
    const dep = st.calls.find((c) => c.sub[0] === 'deployments');
    assert.deepEqual(dep.sub, ['deployments', 'list', '--name', name, '--json']);
    // config present
    const cp = configPath(name);
    const { writeConfig } = await import('../scripts/instance.mjs');
    writeConfig(name, DB_ID);
    const b = JSON.parse((await exec(['--status', '--json', '--name', name], stub({ db: name + '-db', deploymentsFail: true }))).writes[0]);
    assert.deepEqual([b.instanceConfig, b.databaseId, b.lastDeployment, b.ok], [true, DB_ID, null, true]);
    assert.ok(existsSync(cp));
    // without a name: only login fields
    const c = JSON.parse((await exec(['--status', '--json'], stub())).writes[0]);
    assert.deepEqual(Object.keys(c), ['ok', 'loggedIn', 'account']);
  });
});

test('set up with --keys-env: keys only on stdin, not in env/args/output/files; limits kept on redeploy', async () => {
  const name = uniq();
  await withInstance(name, async () => {
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem;
    process.env.LM_APP_KEY_HEX = APP;
    const st = stub({ db: name + '-db', noDb: true });
    const r = await exec(['--name', name, '--yes', '--keys-env', '--json', '--lease-days', '30', '--max-releases', '0'], st);
    assert.equal(process.env.LM_SIGNING_KEY_PEM, undefined);
    assert.equal(process.env.LM_APP_KEY_HEX, undefined);
    assert.equal(r.code, 0, r.errs.join('\n'));
    assert.deepEqual(r.writes.map((w) => JSON.parse(w)), [{ ok: true, name, url: 'https://x.me.workers.dev', databaseId: DB_ID }]);
    assert.equal(r.logs.length, 0); // nothing but the document on stdout
    // children never see the variables; secrets go over stdin only
    for (const c of st.calls) {
      assert.equal(c.env.LM_SIGNING_KEY_PEM, undefined);
      assert.equal(c.env.LM_APP_KEY_HEX, undefined);
      assert.ok(!c.sub.join(' ').includes(APP) && !c.sub.join(' ').includes('PRIVATE KEY'));
    }
    const secrets = st.calls.filter((c) => c.sub[0] === 'secret');
    assert.deepEqual(secrets.map((c) => [c.sub[2], c.input]), [['SIGNING_KEY_PEM', keys.privatePem], ['APP_KEY_HEX', APP]]);
    for (const c of st.calls.filter((x) => x.sub[0] !== 'secret')) assert.equal(c.input, undefined);
    // wrangler output goes to stderr in JSON mode (secrets directly; deploy / schema captured and forwarded)
    assert.ok(st.calls.filter((c) => c.sub[0] === 'secret').every((c) => c.stdio[1] === 2 && c.stdio[2] === 2));
    assert.ok(st.calls.filter((c) => c.sub[0] === 'deploy').every((c) => c.stdio.join() === 'ignore,pipe,pipe'));
    // no key material anywhere in the output
    const all = [...r.writes, ...r.logs, ...r.errs].join('\n');
    assert.ok(!all.includes(APP) && !all.includes('PRIVATE KEY'));
    // limits written to the instance config
    let cfg = readFileSync(configPath(name), 'utf8');
    assert.match(cfg, /^LEASE_DAYS = "30"$/m);
    assert.match(cfg, /^MAX_RELEASES_PER_30_DAYS = "0"$/m);
    // redeploy without options keeps them
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem;
    process.env.LM_APP_KEY_HEX = APP;
    const r2 = await exec(['--name', name, '--yes', '--keys-env', '--json'], stub({ db: name + '-db' }));
    assert.equal(r2.code, 0);
    cfg = readFileSync(configPath(name), 'utf8');
    assert.match(cfg, /^LEASE_DAYS = "30"$/m);
    assert.match(cfg, /^MAX_RELEASES_PER_30_DAYS = "0"$/m);
    // a new value is written and deployed
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem;
    process.env.LM_APP_KEY_HEX = APP;
    const st3 = stub({ db: name + '-db' });
    await exec(['--name', name, '--yes', '--keys-env', '--json', '--lease-days', '7'], st3);
    assert.match(readFileSync(configPath(name), 'utf8'), /^LEASE_DAYS = "7"$/m);
    assert.ok(st3.calls.some((c) => c.sub[0] === 'deploy'));
  });
});

test('--keys-env with a missing or malformed variable runs nothing', async () => {
  const st = stub();
  delete process.env.LM_APP_KEY_HEX;
  process.env.LM_SIGNING_KEY_PEM = keys.privatePem;
  const r = await exec(['--name', 'whatever', '--yes', '--keys-env', '--json'], st);
  assert.equal(r.code, 1);
  assert.equal(JSON.parse(r.writes[0]).error, 'bad_argument');
  assert.equal(st.calls.length, 0);
  assert.ok(!r.writes.join('').includes('BEGIN'));
  delete process.env.LM_SIGNING_KEY_PEM;
  process.env.LM_SIGNING_KEY_PEM = 'garbage'; process.env.LM_APP_KEY_HEX = 'zz';
  const r2 = await exec(['--name', 'whatever', '--yes', '--keys-env', '--json'], st);
  assert.equal(JSON.parse(r2.writes[0]).error, 'bad_argument');
  assert.equal(st.calls.length, 0);
  delete process.env.LM_SIGNING_KEY_PEM; delete process.env.LM_APP_KEY_HEX;
});

test('set up while logged out (--json): not_logged_in, no browser', async () => {
  delete process.env.LM_SIGNING_KEY_PEM; delete process.env.LM_APP_KEY_HEX;
  process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
  const st = stub({ loggedIn: false });
  const r = await exec(['--name', 'whatever', '--yes', '--keys-env', '--json'], st);
  assert.equal(r.code, 1);
  assert.equal(JSON.parse(r.writes[0]).error, 'not_logged_in');
  assert.ok(!st.calls.some((c) => c.sub[0] === 'login'));
  assert.ok(!r.writes.join('').includes(APP));
});

test('--delete --json document', async () => {
  const name = uniq();
  await withInstance(name, async () => {
    const st = stub({ db: name + '-db' });
    const r = await exec(['--delete', '--name', name, '--yes', '--json'], st);
    assert.equal(r.code, 0, r.errs.join('\n'));
    assert.deepEqual(r.writes.map((w) => JSON.parse(w)), [{ ok: true, name, worker: true, database: true }]);
    assert.equal(r.logs.length, 0);
    const del = st.calls.find((c) => c.sub[0] === 'delete');
    assert.deepEqual(del.sub, ['delete', '--name', name, '--force']);
  });
});

test('deploy without a workers.dev target: set up still succeeds with url null', async () => {
  const name = uniq();
  await withInstance(name, async () => {
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
    const r = await exec(['--name', name, '--yes', '--keys-env', '--json'], stub({ db: name + '-db', noTarget: true }));
    assert.equal(r.code, 0, r.errs.join('\n'));
    assert.deepEqual(r.writes.map((w) => JSON.parse(w)), [{ ok: true, name, url: null, databaseId: DB_ID }]);
    assert.ok(r.errs.some((e) => /Could not read the URL/.test(e)));
  });
});

test('--json needs --yes; --json with --test-license is refused', async () => {
  for (const argv of [['--name', 'a', '--json'], ['--delete', '--name', 'a', '--json'], ['--name', 'a', '--json', '--yes', '--test-license']]) {
    const st = stub();
    const r = await exec(argv, st);
    assert.equal(r.code, 1, argv.join(' '));
    assert.equal(JSON.parse(r.writes[0]).error, 'bad_argument');
    assert.equal(r.writes.length, 1);
    assert.equal(st.calls.length, 0);
  }
});

test('partial delete failure reports what is gone; temp dir is removed', async () => {
  const name = uniq();
  const lic = () => readdirSync(tmpdir()).filter((d) => d.startsWith('lic-del-')).length;
  await withInstance(name, async () => {
    const before = lic();
    const st = stub({ db: name + '-db', failAt: 'd1 delete', failOut: JSON.stringify({ error: { text: 'boom' } }) });
    const r = await exec(['--delete', '--name', name, '--yes', '--json'], st);
    assert.equal(r.code, 1);
    const d = JSON.parse(r.writes[0]);
    assert.deepEqual([d.ok, d.worker, d.database], [false, true, false]);
    assert.match(d.message, /delete database/);
    assert.equal(lic(), before);
    const st2 = stub({ db: name + '-db', failAt: 'delete --name', failOut: '' });
    const d2 = JSON.parse((await exec(['--delete', '--name', name, '--yes', '--json'], st2)).writes[0]);
    assert.deepEqual([d2.worker, d2.database], [false, false]);
    assert.equal(lic(), before);
  });
});

test('limits that cannot be written fail before the deploy', async () => {
  const name = uniq();
  await withInstance(name, async () => {
    writeConfig(name, DB_ID);
    const cp = configPath(name);
    writeFileSync(cp, readFileSync(cp, 'utf8').replace('LEASE_DAYS = "14"', '  LEASE_DAYS = 14'));
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
    const st = stub({ db: name + '-db' });
    const r = await exec(['--name', name, '--yes', '--keys-env', '--json', '--lease-days', '30'], st);
    assert.equal(r.code, 1);
    const d = JSON.parse(r.writes[0]);
    assert.equal(d.ok, false);
    assert.match(d.message, /LEASE_DAYS/);
    assert.ok(d.message.includes(name));
    assert.ok(!st.calls.some((c) => c.sub[0] === 'deploy' || c.sub[0] === 'secret'));
  });
  assert.equal(unsetVars('LEASE_DAYS = "30"\nMAX_RELEASES_PER_30_DAYS = "0" # c\n', { leaseDays: 30, maxReleases: 0 }), null);
  assert.equal(unsetVars('  LEASE_DAYS = "30"', { leaseDays: 30 }), 'LEASE_DAYS');
  assert.equal(unsetVars('LEASE_DAYS = "30"', { maxReleases: 1 }), 'MAX_RELEASES_PER_30_DAYS');
});

test('--status: a failing wrangler is an error, only wrangler\'s logged-out answer is a state', async () => {
  const bad = await exec(['--status', '--json'], stub({ whoamiBroken: true }));
  assert.equal(bad.code, 1);
  assert.equal(JSON.parse(bad.writes[0]).error, 'wrangler_failed');
  const thrown = await exec(['--status', '--json'], { spawn: () => ({ status: null, error: new Error('spawn ENOENT') }) });
  assert.equal(JSON.parse(thrown.writes[0]).error, 'wrangler_failed');
  const out = await exec(['--status', '--json'], stub({ loggedIn: false }));
  assert.deepEqual(JSON.parse(out.writes[0]), { ok: true, loggedIn: false, account: null });
  // timeouts of 30 s on the status calls
  const calls = [];
  await exec(['--status', '--json', '--name', 'whatever'], { spawn: (c, a, o) => { calls.push(o.timeout); return { status: 0, stdout: '{}', stderr: '' }; } });
  assert.ok(calls.length >= 2 && calls.every((x) => x === 30000));
});

test('human --status prints the document', async () => {
  const r = await exec(['--status'], stub({ loggedIn: false }));
  assert.equal(r.code, 0);
  assert.deepEqual(JSON.parse(r.logs.join('\n')), { ok: true, loggedIn: false, account: null });
});

test('dry run: delete document says so; set up lists the limits', async () => {
  const d = await exec(['--delete', '--dry-run', '--name', 'demo-app', '--json'], stub());
  assert.deepEqual(JSON.parse(d.writes[0]), { ok: true, name: 'demo-app', worker: false, database: false, dryRun: true });
  const s = await exec(['--dry-run', '--name', 'demo-app', '--lease-days', '30', '--max-releases', '2', '--log-max-rows', '0', '--json', '--no-test-license'], stub());
  assert.ok(s.errs.some((e) => e.includes('would set LEASE_DAYS=30')));
  assert.ok(s.errs.some((e) => e.includes('would set MAX_RELEASES_PER_30_DAYS=2')));
  assert.ok(s.errs.some((e) => e.includes('would set LOG_MAX_ROWS=0')));
  assert.equal(JSON.parse(s.writes[0]).dryRun, true);
});

test('error codes: wrangler JSON error text is read; local problems are bad_argument', async () => {
  const name = uniq();
  await withInstance(name, async () => {
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
    const st = stub({ db: name + '-db', failAt: 'd1 execute', failOut: JSON.stringify({ error: { text: 'You are not authenticated. Run wrangler login' } }) });
    const d = JSON.parse((await exec(['--name', name, '--yes', '--keys-env', '--json'], st)).writes[0]);
    assert.equal(d.error, 'not_logged_in');
    assert.ok(!st.calls.some((c) => c.sub[0] === 'deploy'));
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
    const st2 = stub({ db: name + '-db', failAt: 'deploy', failOut: '', noDeployments: true });
    const d2 = JSON.parse((await exec(['--name', name, '--yes', '--keys-env', '--json'], st2)).writes[0]);
    assert.match(d2.message, /register a workers\.dev subdomain/);
    assert.doesNotMatch(d2.message, /answer the prompt/);
  });
});

test('a live instance is never given new keys', async () => {
  const delKeys = (d) => rmSync(d, { recursive: true, force: true });
  const name = uniq();
  await withInstance(name, async () => {
    const dir = path.join(mkdtempSync(path.join(tmpdir(), 'lic-keys-')), 'k');
    try {
      // live Worker + no keys folder: refused before anything changes, in JSON and human mode
      for (const extra of [['--json'], []]) {
        const st = stub({ db: name + '-db', secrets: 'live' });
        const r = await exec(['--name', name, '--yes', '--keys-dir', dir, '--no-test-license', ...extra], st);
        assert.equal(r.code, 1);
        if (extra.length) {
          const d = JSON.parse(r.writes[0]);
          assert.equal(d.error, 'bad_argument');
          assert.match(d.message, /already has keys/);
          assert.match(d.message, /--keys-env/);
          assert.match(d.message, /Nothing was changed/);
        } else assert.match(r.errs.join('\n'), /already has keys/);
        assert.ok(!st.calls.some((c) => ['secret put'.split(' ')[0]].includes(c.sub[0]) && c.sub[1] === 'put'));
        assert.ok(!st.calls.some((c) => ['d1', 'deploy'].includes(c.sub[0]) && c.sub[1] !== 'list'));
        assert.equal(existsSync(dir), false);
        assert.equal(existsSync(configPath(name)), false);
      }
      // private key present, app key missing: a new app key would replace APP_KEY_HEX -> refused too
      mkdirSync(dir, { recursive: true });
      writeFileSync(path.join(dir, 'private-key.pem'), keys.privatePem);
      const st2 = stub({ db: name + '-db', secrets: 'live' });
      const r2 = await exec(['--name', name, '--yes', '--keys-dir', dir, '--no-test-license', '--json'], st2);
      assert.equal(JSON.parse(r2.writes[0]).error, 'bad_argument');
      assert.ok(!st2.calls.some((c) => c.sub[1] === 'put'));
      assert.equal(existsSync(path.join(dir, 'app-key.txt')), false);
      // a failure of the check itself stops the run (unknown is not "no keys")
      delKeys(dir);
      const st3 = stub({ db: name + '-db', secrets: 'error' });
      const r3 = await exec(['--name', name, '--yes', '--keys-dir', dir, '--no-test-license', '--json'], st3);
      assert.equal(r3.code, 1);
      assert.ok(!st3.calls.some((c) => c.sub[1] === 'put'));
      assert.equal(existsSync(dir), false);
      // no Worker yet: keys are created and uploaded
      const st4 = stub({ db: name + '-db', secrets: 'missing' });
      const r4 = await exec(['--name', name, '--yes', '--keys-dir', dir, '--no-test-license', '--json'], st4);
      assert.equal(r4.code, 0, r4.errs.join('\n'));
      assert.ok(existsSync(path.join(dir, 'private-key.pem')));
      assert.equal(st4.calls.filter((c) => c.sub[1] === 'put').length, 2);
      // keys folder complete: reused, the Worker is not even asked
      const st5 = stub({ db: name + '-db', secrets: 'live' });
      const r5 = await exec(['--name', name, '--yes', '--keys-dir', dir, '--no-test-license', '--json'], st5);
      assert.equal(r5.code, 0);
      assert.ok(!st5.calls.some((c) => c.sub[0] === 'secret' && c.sub[1] === 'list'));
    } finally { delKeys(path.dirname(dir)); }
  });
});

test('--login streams wrangler output to stderr in JSON mode; deploy hint only without a previous deployment', async () => {
  const st = stub({ loggedIn: false });
  const r = await exec(['--login', '--json'], st);
  const login = st.calls.find((c) => c.sub[0] === 'login');
  assert.deepEqual(login.stdio, ['ignore', 2, 2]);
  assert.equal(r.writes.length, 1);
  const name = uniq();
  await withInstance(name, async () => {
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
    const first = JSON.parse((await exec(['--name', name, '--yes', '--keys-env', '--json'], stub({ db: name + '-db', failAt: 'deploy', noDeployments: true }))).writes[0]);
    assert.match(first.message, /register a workers\.dev subdomain in the Cloudflare dashboard \(Workers & Pages\), then deploy again/);
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem; process.env.LM_APP_KEY_HEX = APP;
    const again = JSON.parse((await exec(['--name', name, '--yes', '--keys-env', '--json'], stub({ db: name + '-db', failAt: 'deploy' }))).writes[0]);
    assert.doesNotMatch(again.message, /workers\.dev subdomain/);
  });
});

test('every deploy applies schema.sql first; a failed schema step prevents the deploy (the Worker needs allowed_hardware)', async () => {
  const name = uniq();
  await withInstance(name, async () => {
    const idx = (st, f) => st.calls.findIndex(f);
    const isSchema = (c) => c.sub[0] === 'd1' && c.sub[1] === 'execute' && c.sub.includes('schema.sql');
    // first setup, plain redeploy and a redeploy with changed settings (the tool's "Change settings") all run the same steps
    for (const extra of [[], [], ['--lease-days', '7']]) {
      process.env.LM_SIGNING_KEY_PEM = keys.privatePem;
      process.env.LM_APP_KEY_HEX = APP;
      const st = stub({ db: name + '-db' });
      assert.equal((await exec(['--name', name, '--yes', '--keys-env', '--json', ...extra], st)).code, 0);
      assert.ok(idx(st, isSchema) >= 0 && idx(st, isSchema) < idx(st, (c) => c.sub[0] === 'deploy'), extra.join(' '));
    }
    process.env.LM_SIGNING_KEY_PEM = keys.privatePem;
    process.env.LM_APP_KEY_HEX = APP;
    const bad = stub({ db: name + '-db', failAt: 'd1 execute', failOut: JSON.stringify({ error: { text: 'boom' } }) });
    assert.equal((await exec(['--name', name, '--yes', '--keys-env', '--json'], bad)).code, 1);
    assert.ok(!bad.calls.some((c) => c.sub[0] === 'deploy'));
  });
});
