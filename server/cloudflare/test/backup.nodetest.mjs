// node --test: backup.mjs export / import against local D1 databases (npm run test:setup); no remote access
import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { checkDump, schemaTables, runBackup, failureDoc } from '../scripts/backup.mjs';

const root = fileURLToPath(new URL('..', import.meta.url));
const wr = path.join(root, 'node_modules', 'wrangler', 'bin', 'wrangler.js');
const env = { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' };

// a local "instance": folder with a wrangler.toml binding the database "tdb"
function localDb(dir) {
  writeFileSync(path.join(dir, 'wrangler.toml'), 'name="t"\nmain="x.js"\ncompatibility_date="2026-12-01"\n[[d1_databases]]\nbinding="DB"\ndatabase_name="tdb"\ndatabase_id="00000000-0000-0000-0000-000000000000"\n');
  writeFileSync(path.join(dir, 'x.js'), 'export default {}');
  const sql = (...a) => { const r = spawnSync(process.execPath, [wr, 'd1', 'execute', 'tdb', '--local', ...a, '--yes'], { cwd: dir, env, encoding: 'utf8' }); assert.equal(r.status, 0, r.stdout + r.stderr); return r.stdout; };
  return { dir, sql, file: (f) => sql('--file', f), cmd: (c) => JSON.parse(sql('--command', c, '--json')).at(-1).results };
}
const backup = (args) => { const r = spawnSync(process.execPath, [path.join(root, 'scripts', 'backup.mjs'), ...args, '--json'], { cwd: root, env, encoding: 'utf8' }); return { status: r.status, doc: JSON.parse(r.stdout) }; };
const SEED = `INSERT INTO licenses (license_hash,name,data,seats,valid_until,revoked,created_at) VALUES ('h1','it''s; "quoted"
two lines','{"a":"1"}',2,'2027-01-01',1,'2026-01-01'), ('h2','',  '{}',1,'',0,'2026-01-02');
INSERT INTO activations VALUES ('h1','hw1','2026-01-03','2026-01-04'), ('h1','hw2','a','b');
INSERT INTO releases VALUES ('h1','2026-01-05'), ('h1','2026-01-06'), ('h2','2026-01-07');
INSERT INTO allowed_hardware VALUES ('h1','hw1'), ('h1','hw2'), ('h2','hw3');`;
const mk = () => mkdtempSync(path.join(tmpdir(), 'lic-bk-'));

test('schemaTables reads schema.sql', () => {
  const t = schemaTables();
  assert.deepEqual(Object.keys(t).sort(), ['activations', 'allowed_hardware', 'licenses', 'releases']);
  assert.deepEqual(t.allowed_hardware, ['hardware_id', 'license_hash']);
  assert.deepEqual(t.releases, ['license_hash', 'released_at']);
  assert.ok(t.licenses.includes('valid_until') && t.licenses.length === 8);
});

test('dump check: accepts the export format, rejects foreign tables, columns and statements', () => {
  const ok = `PRAGMA defer_foreign_keys=TRUE;\nINSERT INTO "releases" ("license_hash","released_at") VALUES('h',replace('a;b','\\n',char(10)));`;
  assert.deepEqual(checkDump(ok), { licenses: 0, activations: 0, allowed_hardware: 0, releases: 1 });
  // every literal form of the export
  const lits = `INSERT INTO "licenses" ("license_hash","name","data","seats","valid_from","valid_until","revoked","created_at") VALUES('h',replace(replace('a;b''c\\n\\r','\\n',char(10)),'\\r',char(13)),'{}',-1.5e3,NULL,X'0aFF',0,'2026');`;
  assert.deepEqual(checkDump(lits), { licenses: 1, activations: 0, allowed_hardware: 0, releases: 0 });
  assert.throws(() => checkDump('INSERT INTO "users" ("a") VALUES(1);'), { code: 'schema_mismatch' });
  assert.throws(() => checkDump('INSERT INTO "releases" ("license_hash") VALUES(1);'), { code: 'schema_mismatch' });
  assert.throws(() => checkDump('INSERT INTO "releases" ("license_hash","released_at","extra") VALUES(1,2,3);'), { code: 'schema_mismatch' });
  assert.throws(() => checkDump('DROP TABLE licenses;'), { code: 'bad_argument' });
  // comments and other quoting can not hide a second statement
  const ins = 'INSERT INTO "releases" ("license_hash","released_at") VALUES(';
  assert.throws(() => checkDump(ins + "'a','b' /* ' */); DROP TABLE licenses; CREATE TRIGGER t AFTER INSERT ON releases BEGIN SELECT 1; END; /* ' */"), { code: 'bad_argument' });
  assert.throws(() => checkDump(ins + "'a','b'); -- ' \nDROP TABLE licenses;"), { code: 'bad_argument' });
  assert.throws(() => checkDump(ins + "'a','b'); DROP TABLE licenses;"), { code: 'bad_argument' });
  assert.throws(() => checkDump(ins + "'a',(SELECT 1));"), { code: 'bad_argument' });
  assert.throws(() => checkDump(ins + "'a','b')"), /truncated/);            // no terminating ;
  assert.throws(() => checkDump(ins + "'a','b"), /truncated/);              // inside a string
  assert.throws(() => checkDump(ins + "'a',"), { code: 'bad_argument' });
  assert.throws(() => checkDump(ok + "INSERT INTO releases VALUES ('x"), { code: 'bad_argument' });
  assert.equal(failureDoc(new Error('x')).error, 'wrangler_failed');
});

test('round trip: export -> import into an empty db keeps all rows; non-empty needs --replace; schema mismatch refused', { timeout: 240000 }, () => {
  const src = mk(), dst = mk();
  try {
    const a = localDb(src), b = localDb(dst);
    a.file(path.join(root, 'schema.sql'));
    a.sql('--command', SEED);
    const dump = path.join(src, 'out.sql');
    const ex = backup(['export', '--db', 'tdb', '--local-dir', src, '--out', dump]);
    assert.equal(ex.status, 0, JSON.stringify(ex.doc));
    assert.deepEqual(ex.doc.rows, { licenses: 2, activations: 2, allowed_hardware: 3, releases: 3 });

    // empty target: the schema is applied by the import itself
    const im = backup(['import', '--db', 'tdb', '--local-dir', dst, '--in', dump]);
    assert.equal(im.status, 0, JSON.stringify(im.doc));
    assert.deepEqual(im.doc, { ok: true, instance: 'tdb', replaced: false, rows: { licenses: 2, activations: 2, allowed_hardware: 3, releases: 3 } });
    const all = (d) => ['licenses ORDER BY license_hash', 'activations ORDER BY hardware_id', 'releases ORDER BY released_at', 'allowed_hardware ORDER BY license_hash, hardware_id'].map((t) => d.cmd('SELECT * FROM ' + t));
    assert.deepEqual(all(b), all(a));
    assert.equal(b.cmd("SELECT name FROM licenses WHERE license_hash='h1'")[0].name, 'it\'s; "quoted"\ntwo lines');

    // non-empty target: refused, nothing changed
    b.sql('--command', "INSERT INTO releases VALUES ('h3','2026-02-01')");
    const refused = backup(['import', '--db', 'tdb', '--local-dir', dst, '--in', dump]);
    assert.equal(refused.status, 1);
    assert.equal(refused.doc.error, 'not_empty');
    assert.deepEqual(refused.doc.rows, { licenses: 2, activations: 2, allowed_hardware: 3, releases: 4 });
    assert.equal(b.cmd('SELECT COUNT(*) AS n FROM releases')[0].n, 4);

    // --replace: old rows gone, backup rows in
    const rep = backup(['import', '--db', 'tdb', '--local-dir', dst, '--in', dump, '--replace']);
    assert.equal(rep.status, 0, JSON.stringify(rep.doc));
    assert.equal(rep.doc.replaced, true);
    assert.deepEqual(all(b), all(a));

    // schema mismatch: refused before anything is touched
    const bad = path.join(src, 'bad.sql');
    writeFileSync(bad, 'INSERT INTO "releases" ("license_hash","released_at","extra") VALUES(\'z\',\'z\',\'z\');');
    b.sql('--command', 'DELETE FROM releases');
    const mm = backup(['import', '--db', 'tdb', '--local-dir', dst, '--in', bad, '--replace']);
    assert.equal(mm.status, 1);
    assert.equal(mm.doc.error, 'schema_mismatch');
    assert.equal(b.cmd('SELECT COUNT(*) AS n FROM licenses')[0].n, 2); // --replace did not clear anything
    assert.match(readFileSync(dump, 'utf8'), /INSERT INTO "licenses"/);
  } finally { rmSync(src, { recursive: true, force: true }); rmSync(dst, { recursive: true, force: true }); }
});

test('argument errors are bad_argument', () => {
  assert.equal(backup(['export']).doc.error, 'bad_argument');
  assert.equal(backup(['export', '--instance', 'Bad Name', '--out', 'x']).doc.error, 'bad_argument');
  assert.equal(backup(['frobnicate', '--instance', 'abc']).doc.error, 'bad_argument');
});

test('the not_empty guard fails closed when the row counts are unreadable', () => {
  const dir = mk();
  try {
    const f = path.join(dir, 'd.sql');
    writeFileSync(f, 'PRAGMA defer_foreign_keys=TRUE;\nINSERT INTO "releases" ("license_hash","released_at") VALUES(\'h\',\'r\');');
    const calls = [];
    const fake = (answer) => (node, args) => { calls.push(args.join(' ')); return { status: 0, stdout: args.includes('--json') ? answer : '', stderr: '' }; };
    const run = (answer) => { calls.length = 0; return runBackup('import', { db: 'tdb', 'local-dir': dir, in: f }, { spawn: fake(answer) }); };
    for (const answer of ['not json', '[]', '[{"results":[]}]', '[{"results":[{"licenses":0,"activations":0}]}]', '[{"results":[{"licenses":"0","activations":0,"allowed_hardware":0,"releases":0}]}]']) {
      assert.throws(() => run(answer), (e) => e.code === 'wrangler_failed' && /could not count/.test(e.message), answer);
      assert.equal(calls.filter((c) => c.includes('--file')).length, 1, 'only the schema ran, never the import');
    }
    assert.equal(run('[{"results":[{"licenses":0,"activations":0,"allowed_hardware":0,"releases":0}]}]').ok, true);
  } finally { rmSync(dir, { recursive: true, force: true }); }
});

test('old 3-table dump into the new schema; new dump against an old schema is schema_mismatch', { timeout: 240000 }, () => {
  const src = mk(), dst = mk();
  try {
    const old = readFileSync(path.join(root, 'schema.sql'), 'utf8').replace(/CREATE TABLE IF NOT EXISTS allowed_hardware[\s\S]*?\r?\n\);\r?\n/, '');
    const oldFile = path.join(src, 'old-schema.sql');
    writeFileSync(oldFile, old);
    const a = localDb(src), b = localDb(dst);
    a.file(oldFile);
    a.sql('--command', SEED.replace(/\nINSERT INTO allowed_hardware.*$/, ''));
    const dump = path.join(src, 'old.sql');
    const ex = backup(['export', '--db', 'tdb', '--local-dir', src, '--out', dump]);
    assert.equal(ex.status, 0, JSON.stringify(ex.doc)); // the current schema has 4 tables, the dump 3: fine
    assert.deepEqual(ex.doc.rows, { licenses: 2, activations: 2, allowed_hardware: 0, releases: 3 });
    const im = backup(['import', '--db', 'tdb', '--local-dir', dst, '--in', dump]);
    assert.equal(im.status, 0, JSON.stringify(im.doc));
    assert.equal(b.cmd('SELECT COUNT(*) AS n FROM allowed_hardware')[0].n, 0);
    assert.equal(b.cmd('SELECT COUNT(*) AS n FROM licenses')[0].n, 2);
    // a dump with allowed_hardware against the old 3-table schema
    const dump4 = 'INSERT INTO "allowed_hardware" ("license_hash","hardware_id") VALUES(\'h\',\'x\');';
    assert.throws(() => checkDump(dump4, schemaTables(old)), { code: 'schema_mismatch' });
  } finally { rmSync(src, { recursive: true, force: true }); rmSync(dst, { recursive: true, force: true }); }
});
