#!/usr/bin/env node
// Back up / restore the license database (licenses, activations, releases) of one instance. See README "Moving the license server".
//   backup.mjs export --instance NAME --out FILE.sql [--json]
//   backup.mjs import --instance NAME --in FILE.sql [--replace] [--json]
// Local database (tests): --db NAME --local-dir DIR  (DIR holds a wrangler.toml with the D1 binding; state in DIR/.wrangler)
// The dump is data only (wrangler d1 export --no-schema); the schema always comes from schema.sql, so a restore needs no schema in the file.
import { spawnSync } from 'node:child_process';
import { readFileSync, rmSync, writeFileSync } from 'node:fs';
import path from 'node:path';
import { parseArgs } from 'node:util';
import { fileURLToPath } from 'node:url';
import { classifyWranglerError, coded, configPath, dbName, ensureConfig, validName, wranglerErrorText, wranglerJs, root } from './instance.mjs';

const ARG = (m) => coded('bad_argument', m);
export const schemaPath = path.join(root, 'schema.sql');

// table -> sorted column names, read from schema.sql (CREATE TABLE IF NOT EXISTS name ( col TYPE ..., PRIMARY KEY (...) );)
export function schemaTables(sql = readFileSync(schemaPath, 'utf8')) {
  const tables = {};
  for (const m of sql.matchAll(/CREATE TABLE IF NOT EXISTS (\w+) \(([\s\S]*?)\n\);/g)) {
    if (m[1] === 'requests') continue; // the request log is not part of the backup (a restore leaves it alone)
    tables[m[1]] = m[2].split('\n').map((l) => l.replace(/--.*$/, '').trim()).filter((l) => l && !/^PRIMARY\b/i.test(l))
      .map((l) => /^(\w+)/.exec(l)[1]).sort();
  }
  return tables;
}

// Strict reader of a data-only dump. Every statement must match, from its first to its last character, one of
//   PRAGMA defer_foreign_keys=TRUE;
//   INSERT INTO "table" ("col",...) VALUES(literal,...);
// literal = 'text' ('' escapes), number, NULL, X'hex', or replace(literal,'\n'|'\r',char(10)|char(13)) as wrangler writes
// multi-line text. No comments, no other quoting, no whitespace inside a statement: nothing can hide a second statement.
// Returns [{table, columns}] for the INSERTs.
export function parseDump(sql) {
  const out = [];
  const bad = (i) => ARG(`not a license database backup: unexpected content at character ${i}`);
  const str = (i) => { // 'text' with '' escapes -> index after the closing quote
    if (sql[i] !== "'") throw bad(i);
    for (let j = i + 1; ; ) {
      j = sql.indexOf("'", j);
      if (j < 0) throw ARG('the dump ends inside a string; the file is truncated');
      if (sql[j + 1] === "'") { j += 2; continue; }
      return j + 1;
    }
  };
  const lit = (i) => {
    if (sql[i] === "'") return str(i);
    if (sql.startsWith('NULL', i)) return i + 4;
    if (sql.startsWith("X'", i)) { const m = /X'(?:[0-9A-Fa-f]{2})*'/y; m.lastIndex = i; if (!m.test(sql)) throw bad(i); return m.lastIndex; }
    if (sql.startsWith('replace(', i)) {
      let j = lit(i + 8);
      const m = /,'\\([nr])',char\((10|13)\)\)/y; m.lastIndex = j;
      const r = m.exec(sql);
      if (!r || (r[1] === 'n') !== (r[2] === '10')) throw bad(j);
      return m.lastIndex;
    }
    const n = /-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?/y; n.lastIndex = i;
    if (!n.test(sql)) throw bad(i);
    return n.lastIndex;
  };
  const ws = /\s*/y, head = /INSERT INTO "(\w+)" \(("\w+"(?:,"\w+")*)\) VALUES\(/y, pragma = /PRAGMA defer_foreign_keys=TRUE;/y;
  let i = 0;
  for (;;) {
    ws.lastIndex = i; ws.test(sql); i = ws.lastIndex;
    if (i >= sql.length) return out;
    pragma.lastIndex = i;
    if (pragma.test(sql)) { i = pragma.lastIndex; continue; }
    head.lastIndex = i;
    const h = head.exec(sql);
    if (!h) throw bad(i);
    i = lit(head.lastIndex);
    while (sql[i] === ',') i = lit(i + 1);
    if (sql[i] !== ')' || sql[i + 1] !== ';') throw sql.length <= i + 1 ? ARG('the dump ends inside a statement; the file is truncated') : bad(i);
    i += 2;
    out.push({ table: h[1], columns: h[2].split(',').map((c) => c.slice(1, -1)).sort() });
  }
}

// Checks a data-only dump against the current schema; returns the rows per table.
export function checkDump(sql, tables = schemaTables()) {
  const rows = Object.fromEntries(Object.keys(tables).map((t) => [t, 0]));
  for (const { table, columns } of parseDump(sql)) {
    const want = tables[table];
    if (!want) throw coded('schema_mismatch', `the backup contains the table "${table}", which this server version does not have`);
    if (columns.join() !== want.join()) throw coded('schema_mismatch', `table "${table}" in the backup has the columns (${columns.join(', ')}), this server version has (${want.join(', ')})`);
    rows[table]++;
  }
  return rows;
}

const COUNT_SQL = (tables) => 'SELECT ' + Object.keys(tables).map((t) => `(SELECT COUNT(*) FROM ${t}) AS ${t}`).join(', ');
const CLEAR_SQL = (tables) => Object.keys(tables).map((t) => `DELETE FROM ${t};`).join('\n') + '\n';

// opts.spawn replaces spawnSync (tests). Returns {ok:true,...} or throws a coded error.
export function runBackup(cmd, o, opts = {}) {
  const spawn = opts.spawn ?? spawnSync;
  if (cmd !== 'export' && cmd !== 'import') throw ARG(cmd ? `unknown command "${cmd}"` : 'no command given (export | import)');
  const local = o['local-dir'] !== undefined;
  if (local ? (o.instance !== undefined || !o.db) : !validName(o.instance)) throw ARG('give --instance NAME (or --db NAME --local-dir DIR)');
  const db = local ? o.db : dbName(o.instance);
  const cwd = local ? path.resolve(o['local-dir']) : root;
  const where = local ? ['--local'] : ['--remote', '--config', configPath(o.instance)];
  const wr = (args) => {
    const r = spawn(process.execPath, [wranglerJs, ...args], { cwd, encoding: 'utf8', timeout: 600000, maxBuffer: 256 * 1024 * 1024, windowsHide: true,
      env: { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' } });
    if (r.error) throw coded('wrangler_failed', 'could not run wrangler: ' + r.error.message);
    if (r.status !== 0) { const t = wranglerErrorText(r.stdout, r.stderr); throw coded(classifyWranglerError(t), t || 'wrangler failed'); }
    return r;
  };
  const exec = (...a) => wr(['d1', 'execute', db, ...where, ...a, '--yes']);
  const tables = schemaTables();
  if (!local) ensureConfig(o.instance);

  if (cmd === 'export') {
    if (!o.out) throw ARG('--out FILE required');
    const out = path.resolve(o.out);
    wr(['d1', 'export', db, ...where, '--no-schema', ...Object.keys(tables).flatMap((t) => ['--table', t]), '--output', out, '--skip-confirmation']);
    try { return { ok: true, instance: o.instance ?? db, rows: checkDump(readFileSync(out, 'utf8'), tables) }; }
    catch (e) { rmSync(out, { force: true }); throw e; } // never leave a plain dump that is unusable
  }
  if (cmd === 'import') {
    if (!o.in) throw ARG('--in FILE required');
    const dump = readFileSync(path.resolve(o.in), 'utf8');
    const rows = checkDump(dump, tables);        // nothing touched before the dump is known to match the schema
    exec('--file', schemaPath);                  // IF NOT EXISTS: also creates the tables of a fresh database
    let have;
    try { have = JSON.parse(exec('--command', COUNT_SQL(tables), '--json').stdout)?.at(-1)?.results?.[0]; } catch (e) { if (e.code) throw e; }
    // fail closed: an answer that does not hold every count must not look like an empty database
    if (!have || Object.keys(tables).some((t) => typeof have[t] !== 'number' || !Number.isFinite(have[t]))) throw coded('wrangler_failed', 'could not count the rows of the target database; nothing was changed');
    const used = Object.fromEntries(Object.keys(tables).map((t) => [t, have[t]]));
    if (!o.replace && Object.values(used).some((n) => n > 0)) {
      throw Object.assign(coded('not_empty', 'the target database is not empty (' + Object.entries(used).map(([t, n]) => `${t}: ${n}`).join(', ') + '); use --replace to overwrite it'), { extra: { rows: used } });
    }
    if (!o.replace) exec('--file', path.resolve(o.in));
    else {
      // The clearing and the inserts go in one file and one execution, but a failed import can still leave the target partly
      // cleared (remote atomicity is not verified): the tool saves a safety backup first. The file is written next to the input
      // (the tool's private temp folder) so that nothing plain is left in a shared place when the process is killed.
      const f = path.join(path.dirname(path.resolve(o.in)), 'restore-replace.sql');
      try { writeFileSync(f, CLEAR_SQL(tables) + dump, { mode: 0o600 }); exec('--file', f); } finally { rmSync(f, { force: true }); }
    }
    return { ok: true, instance: o.instance ?? db, replaced: !!o.replace && Object.values(used).some((n) => n > 0), rows };
  }
}

const MAX_MSG = 2000;
export const failureDoc = (e) => {
  const known = ['bad_argument', 'not_found', 'not_logged_in', 'unknown_instance', 'wrangler_failed', 'not_empty', 'schema_mismatch'];
  const m = String(e.message);
  return { ok: false, error: known.includes(e.code) ? e.code : 'wrangler_failed', message: m.length > MAX_MSG ? m.slice(0, MAX_MSG - 3) + '...' : m, ...(e.extra ?? {}) };
};

export function main(argv, opts = {}) {
  const json = argv.includes('--json');
  try {
    const { values: o, positionals } = parseArgs({ args: argv, allowPositionals: true, options: {
      instance: { type: 'string' }, db: { type: 'string' }, 'local-dir': { type: 'string' }, out: { type: 'string' }, in: { type: 'string' },
      replace: { type: 'boolean' }, json: { type: 'boolean' } } });
    const r = runBackup(positionals[0], o, opts);
    console.log(json ? JSON.stringify(r) : `${positionals[0]} ok: ` + Object.entries(r.rows).map(([t, n]) => `${t} ${n}`).join(', '));
    return 0;
  } catch (e) {
    const err = e.code ? e : coded('bad_argument', e.message); // parseArgs errors
    if (json) console.log(JSON.stringify(failureDoc(err))); else console.error('error: ' + err.message);
    return 1;
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) process.exitCode = main(process.argv.slice(2));
