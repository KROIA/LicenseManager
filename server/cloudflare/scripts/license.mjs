#!/usr/bin/env node
// Vendor admin tool; with --json it is the interface of the License Management Tool (examples/LicenseManagerTool).
import { readFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { createHash, randomBytes } from 'node:crypto';
import { parseArgs } from 'node:util';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { classifyWranglerError, wranglerErrorText, coded, d1ExecuteArgs, ensureConfig, lastLines, validName, wranglerJs, root } from './instance.mjs';

export const USAGE = `usage: license.mjs <command> [--instance NAME | --db NAME [--remote]] [--json] [--dry-run] [options]
  add         [--seats N | --allow ID,ID,..] [--from D] [--until D] [--data JSON] [--name TEXT]   new license (prints its id once); --hash H restores one
                --allow: PC list (1-250 hardware ids, hex64), seats = number of ids
  list                                                                         licenses with seats in use
  snapshot                                                                     licenses, activations and releases (--json)
  activations --hash H                                                         activations and releases of one license
  revoke | unrevoke  (--hash H | --id ID)
  seats       (--hash H | --id ID) --seats N
  validity    (--hash H | --id ID) [--from D] [--until D]                      empty value = open
  data        (--hash H | --id ID | --all) [--merge JSON] [--remove k1,k2]
  allow       (--hash H | --id ID) (--set ID,ID,.. | --clear)                  PC list: only these hardware ids may activate; --set frees the others, seats = N
  free        (--hash H | --id ID) (--hardware HWID | --all)                   free seats (not counted as releases)
  An unknown license is not_found for every command that addresses one; without --json single-license commands print changed: N / freed: N / deleted: N or exit 1.
  delete      (--hash H | --id ID)                                             license, activations and releases
  log-fetch   [--after ID] [--limit N]                                         request log rows with id > ID, by id (limit default 5000, max 20000); also maxId/minId of the table
  log-clear   --upto ID                                                        delete request log rows with id <= ID, oldest first, at most 20000 per call (deleted, remaining)
  D = YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS; --json prints one JSON document; --persist-to DIR: local DB folder (tests)`;

export class ArgError extends Error { constructor(m) { super(m); this.code = 'bad_argument'; } }
const bad = (m) => { throw new ArgError(m); };

const KEY_RE = /^[a-z][a-z0-9_.]{0,39}$/;
const OPTIONS = {
  db: { type: 'string', default: 'license-db' }, remote: { type: 'boolean', default: false },
  seats: { type: 'string' }, name: { type: 'string' }, from: { type: 'string' }, until: { type: 'string' },
  data: { type: 'string' }, id: { type: 'string' }, hash: { type: 'string' }, hardware: { type: 'string' },
  merge: { type: 'string' }, remove: { type: 'string' }, all: { type: 'boolean', default: false },
  instance: { type: 'string' }, json: { type: 'boolean', default: false }, 'dry-run': { type: 'boolean', default: false },
  'persist-to': { type: 'string' }, after: { type: 'string' }, limit: { type: 'string' }, upto: { type: 'string' }, allow: { type: 'string' }, set: { type: 'string' }, clear: { type: 'boolean', default: false },
};
export const parse = (argv) => {
  try { return parseArgs({ args: argv, allowPositionals: true, options: OPTIONS }); } catch (e) { throw new ArgError(e.message); }
};

// ---- validation / SQL literals ----
const str = (s) => {
  if (/[\x00-\x1f\x7f]/.test(s)) bad('control characters are not allowed');
  return "'" + s.replaceAll("'", "''") + "'";
};
const int = (s, what) => { if (!/^[0-9]{1,9}$/.test(s ?? '')) bad(`${what}: not an integer`); return parseInt(s, 10); };
const date = (s) => {
  const m = /^(\d{4})-(\d{2})-(\d{2})(?:[T ](\d{2}):(\d{2}):(\d{2}))?$/.exec(s);
  if (s === '') return s;
  if (!m) bad('bad date (YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS): ' + s);
  const [y, mo, d, h, mi, se] = m.slice(1).map((x) => (x === undefined ? 0 : Number(x)));
  const t = new Date(Date.UTC(y, mo - 1, d));
  if (y < 1970 || y > 9999 || t.getUTCFullYear() !== y || t.getUTCMonth() !== mo - 1 || t.getUTCDate() !== d || h > 23 || mi > 59 || se > 59) bad('not a valid date (1970..9999): ' + s);
  return s;
};
const norm = (s, end) => { const t = s.replace(' ', 'T'); return t.length === 10 ? t + (end ? 'T23:59:59' : 'T00:00:00') : t; };
const order = (from, until) => { if (from && until && norm(from) > norm(until, true)) bad('--from is after --until'); };
// Product key: 25 characters, 5 bits each; the grouped form XXXXX-XXXXX-... is only for reading and typing.
const KEY_ALPHABET = '23456789ABCDEFGHJKLMNPQRSTUVWXYZ';
export const generateLicenseId = () => Array.from(randomBytes(25), (b) => KEY_ALPHABET[b & 31]).join(''); // 256 % 32 == 0: no modulo bias
export const groupLicenseId = (id) => id.match(/.{5}/g).join('-');
// typed key -> id: drop '-' and whitespace, upper case; if that is 25 alphabet characters use it, else the input unchanged
export function normalizeLicenseId(text) {
  const n = String(text).replace(/[-\s]/g, '').toUpperCase();
  return /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{25}$/.test(n) ? n : text;
}
const sha = (s) => createHash('sha256').update(s).digest('hex');
const hashOf = (o) => {
  if (o.hash !== undefined && o.id !== undefined) bad('use --hash or --id, not both');
  if (o.hash !== undefined) { if (!/^[0-9a-f]{64}$/.test(o.hash)) bad('--hash must be 64 lowercase hex characters'); return o.hash; }
  if (o.id !== undefined) { const id = normalizeLicenseId(o.id); if (!/^[A-Za-z0-9_-]{1,128}$/.test(id)) bad('bad --id'); return sha(id); }
  return bad('--hash <64 hex> (or --id) required');
};
// JSON object with string values; keys must match KEY_RE
// ponytail: the value travels on the command line (Windows ~32k characters); upgrade path: wrangler --file with a temp SQL file
const props = (text, what) => {
  let d;
  try { d = JSON.parse(text); } catch { bad(`${what} is not valid JSON`); }
  if (!d || typeof d !== 'object' || Array.isArray(d)) bad(`${what} must be a JSON object`);
  if (Object.keys(d).length > 64) bad(`${what}: at most 64 properties`);
  for (const [k, v] of Object.entries(d)) {
    if (!KEY_RE.test(k)) bad(`${what}: bad property key "${k}"`);
    if (typeof v !== 'string') bad(`${what}: values must be strings`);
    if (v.length > 256) bad(`${what}: value of "${k}" is longer than 256 characters`);
  }
  return d;
};
// PC list: 1..MAX_ALLOWED distinct hex64 hardware ids; returned as the SQL literal of a JSON array (read with json_each)
const MAX_ALLOWED = 250;
const idList = (text, what) => {
  const ids = text.split(',');
  if (ids.length > MAX_ALLOWED) bad(`${what}: at most ${MAX_ALLOWED} hardware ids`);
  for (const i of ids) if (!/^[0-9a-f]{64}$/.test(i)) bad(`${what}: every hardware id must be 64 lowercase hex characters`);
  if (new Set(ids).size !== ids.length) bad(`${what}: duplicate hardware id`);
  return { n: ids.length, json: str(JSON.stringify(ids)) };
};
// the table is created on demand so that the commands also work on an instance deployed before the PC list existed
const ddl = (table) => readFileSync(path.join(root, 'schema.sql'), 'utf8').match(new RegExp(`CREATE TABLE IF NOT EXISTS ${table} \\([\\s\\S]*?\\n\\);`))[0]
  .replace(/--.*$/gm, '').replace(/\s+/g, ' ') + ' ';
const ALLOWED_DDL = ddl('allowed_hardware');
const REQUESTS_DDL = ddl('requests'); // same for the request log
const nowIso = (now) => now.toISOString().slice(0, 19);

// ---- command plans: { sql, shape(resultsOfLastStatement) -> result object } ----
const rows = (entries) => entries.at(-1)?.results ?? [];
const parseData = (t) => { try { return JSON.parse(t); } catch { return {}; } };
const NOT_FOUND = Object.assign(new Error('license not found'), { code: 'not_found' });
const count = (entries, key, allowZero) => {
  const n = rows(entries).length;
  if (n === 0 && !allowZero) throw NOT_FOUND;
  return { [key]: n };
};

const LIST_SQL = (since) => `SELECT l.license_hash AS hash, l.seats AS seats,
  (SELECT COUNT(*) FROM activations a WHERE a.license_hash = l.license_hash) AS inUse,
  l.valid_from AS validFrom, l.valid_until AS validUntil, l.revoked AS revoked, l.data AS data, l.created_at AS createdAt,
  (SELECT COUNT(*) FROM releases r WHERE r.license_hash = l.license_hash AND r.released_at >= ${str(since)}) AS releases30d
  FROM licenses l ORDER BY l.created_at, l.license_hash`;
const ACT_SQL = (where) => `SELECT license_hash AS hash, hardware_id AS hardwareId, first_seen AS firstSeen, last_seen AS lastSeen FROM activations${where} ORDER BY first_seen, hardware_id`;
const REL_SQL = (where) => `SELECT license_hash AS hash, released_at AS releasedAt FROM releases${where} ORDER BY released_at`;
// one statement returning one row with JSON-array columns (works as a single D1 statement)
const docSql = (parts) => 'SELECT ' + parts.map(([name, sql, cols]) =>
  `(SELECT json_group_array(json_object(${cols.map((c) => `'${c}', ${c}`).join(', ')})) FROM (${sql})) AS ${name}`).join(', ');
const LIC_COLS = ['hash', 'seats', 'inUse', 'validFrom', 'validUntil', 'revoked', 'data', 'createdAt', 'releases30d'];
const ACT_COLS = ['hash', 'hardwareId', 'firstSeen', 'lastSeen'];
const REL_COLS = ['hash', 'releasedAt'];
const ALLOWED_COLS = ['hash', 'hardwareId'];
const fixLic = (l) => ({ ...l, data: parseData(l.data), revoked: !!l.revoked });
const doc = (entries) => rows(entries)[0] ?? {};
const arr = (t) => (t ? JSON.parse(t) : []);

export function plan(cmd, o, { now = new Date(), randomId = generateLicenseId } = {}) {
  const since = nowIso(new Date(now.getTime() - 30 * 86400000));
  const upd = (set, key = 'changed') => {
    const h = str(hashOf(o));
    return { sql: `UPDATE licenses SET ${set} WHERE license_hash = ${h} RETURNING 1 AS x`, shape: (e) => count(e, key) };
  };
  switch (cmd) {
    case 'add': {
      if (o.id !== undefined) bad('add does not take --id (the id is generated); use --hash to restore a license');
      if (o.allow !== undefined && o.seats !== undefined) bad('--seats and --allow exclude each other (the seats are the number of listed PCs)');
      const allow = o.allow === undefined ? null : idList(o.allow, '--allow');
      const seats = allow ? allow.n : o.seats === undefined ? 1 : int(o.seats, '--seats');
      if (seats < 1) bad('--seats must be at least 1');
      const data = o.data === undefined ? {} : props(o.data, '--data');
      const id = o.hash === undefined ? randomId() : null;
      const hash = id ? sha(id) : hashOf({ hash: o.hash });
      const from = date(o.from ?? ''), until = date(o.until ?? '');
      order(from, until);
      const restore = id ? (allow ? ALLOWED_DDL : '') : ALLOWED_DDL + `DELETE FROM allowed_hardware WHERE license_hash = ${str(hash)} AND NOT EXISTS (SELECT 1 FROM licenses WHERE license_hash = ${str(hash)}); DELETE FROM activations WHERE license_hash = ${str(hash)} AND NOT EXISTS (SELECT 1 FROM licenses WHERE license_hash = ${str(hash)}); DELETE FROM releases WHERE license_hash = ${str(hash)} AND NOT EXISTS (SELECT 1 FROM licenses WHERE license_hash = ${str(hash)}); `;
      const sql = restore + `INSERT INTO licenses (license_hash, name, data, seats, valid_from, valid_until, created_at) VALUES (` +
        [str(hash), str(o.name ?? ''), str(JSON.stringify(data)), seats, str(from), str(until), str(nowIso(now))].join(', ') + ')' +
        (allow ? `; INSERT INTO allowed_hardware (license_hash, hardware_id) SELECT ${str(hash)}, value FROM json_each(${allow.json})` : '');
      return { sql, id, hash, shape: () => (id ? { id, hash } : { hash }) };
    }
    case 'list':
      return { sql: LIST_SQL(since), shape: (e) => ({ licenses: rows(e).map(fixLic) }),
        humanSql: `SELECT substr(l.license_hash, 1, 12) AS hash, l.name, l.seats,
    (SELECT COUNT(*) FROM activations a WHERE a.license_hash = l.license_hash) AS in_use,
    l.valid_until, l.revoked FROM licenses l ORDER BY l.created_at` };
    // ponytail: one JSON value per table (D1's documented 2 MB value limit, unverified remotely); upgrade path: paginate by license_hash
    case 'snapshot':
      return { sql: ALLOWED_DDL + docSql([['licenses', LIST_SQL(since), LIC_COLS], ['activations', ACT_SQL(''), ACT_COLS], ['releases', REL_SQL(''), REL_COLS],
          ['allowed', 'SELECT license_hash AS hash, hardware_id AS hardwareId FROM allowed_hardware ORDER BY license_hash, hardware_id', ALLOWED_COLS]]),
        shape: (e) => { const d = doc(e); return { licenses: arr(d.licenses).map(fixLic), activations: arr(d.activations), releases: arr(d.releases), allowed: arr(d.allowed) }; } };
    case 'activations': {
      const h = str(hashOf(o));
      const w = ` WHERE license_hash = ${h}`;
      return { sql: docSql([['activations', ACT_SQL(w), ACT_COLS], ['releases', REL_SQL(w), REL_COLS]]).replace(' AS releases', ` AS releases, (SELECT COUNT(*) FROM licenses WHERE license_hash = ${h}) AS known`),
        shape: (e) => { const d = doc(e); if (!d.known) throw NOT_FOUND; return { activations: arr(d.activations), releases: arr(d.releases) }; } };
    }
    case 'revoke': return upd('revoked = 1');
    case 'unrevoke': return upd('revoked = 0');
    case 'seats': {
      const n = int(o.seats, '--seats');
      if (n < 1) bad('--seats must be at least 1');
      return upd(`seats = ${n}`);
    }
    case 'validity': {
      const sets = [];
      if (o.from !== undefined && o.until !== undefined) order(date(o.from), date(o.until));
      if (o.from !== undefined) sets.push(`valid_from = ${str(date(o.from))}`);
      if (o.until !== undefined) sets.push(`valid_until = ${str(date(o.until))}`);
      if (!sets.length) bad('validity needs --from and/or --until (empty value = open)');
      return upd(sets.join(', '));
    }
    case 'data': {
      if (o.all && (o.hash !== undefined || o.id !== undefined)) bad('use --all or --hash, not both');
      if (o.merge === undefined && o.remove === undefined) bad('data needs --merge JSON and/or --remove key[,key]');
      let expr = 'data';
      if (o.merge !== undefined) expr = `json_patch(${expr}, ${str(JSON.stringify(props(o.merge, '--merge')))})`;
      if (o.remove !== undefined) {
        const keys = o.remove.split(',');
        for (const k of keys) if (!KEY_RE.test(k)) bad(`--remove: bad property key "${k}"`);
        expr = `json_remove(${expr}, ${keys.map((k) => `'$."${k}"'`).join(', ')})`;
      }
      if (o.all) return { sql: `UPDATE licenses SET data = ${expr} RETURNING 1 AS x`, shape: (e) => count(e, 'changed', true) };
      return upd(`data = ${expr}`);
    }
    case 'free': {
      const h = str(hashOf(o));
      if (!o.all === (o.hardware === undefined)) bad('free needs --hardware HWID or --all (not both)');
      if (o.hardware !== undefined && !/^[0-9a-f]{64}$/.test(o.hardware)) bad('--hardware must be 64 lowercase hex characters');
      const extra = o.all ? '' : ` AND hardware_id = ${str(o.hardware)}`;
      return { sql: `SELECT COUNT(*) AS known FROM licenses WHERE license_hash = ${h}; DELETE FROM activations WHERE license_hash = ${h}${extra} RETURNING 1 AS x`,
        shape: (e) => { if (e.length > 1 && !e[0].results?.[0]?.known) throw NOT_FOUND; return count(e, 'freed', true); } };
    }
    case 'allow': {
      const h = str(hashOf(o));
      if (!o.clear === (o.set === undefined)) bad('allow needs --set ID,ID,.. or --clear (not both)');
      const known = `EXISTS (SELECT 1 FROM licenses WHERE license_hash = ${h})`;
      if (o.clear) {
        return { sql: ALLOWED_DDL + `DELETE FROM allowed_hardware WHERE license_hash = ${h}; UPDATE licenses SET seats = seats WHERE license_hash = ${h} RETURNING 1 AS x`,
          shape: (e) => { count(e, 'allowed'); return { allowed: 0 }; } };
      }
      const list = idList(o.set, '--set');
      return { sql: ALLOWED_DDL + `DELETE FROM allowed_hardware WHERE license_hash = ${h}; ` +
          `INSERT INTO allowed_hardware (license_hash, hardware_id) SELECT ${h}, value FROM json_each(${list.json}) WHERE ${known}; ` +
          `DELETE FROM activations WHERE license_hash = ${h} AND ${known} AND hardware_id NOT IN (SELECT hardware_id FROM allowed_hardware WHERE license_hash = ${h}) RETURNING 1 AS x; ` +
          `UPDATE licenses SET seats = ${list.n} WHERE license_hash = ${h} RETURNING 1 AS x`,
        shape: (e) => { count(e, 'allowed'); return { allowed: list.n, freed: e.at(-2).results?.length ?? 0 }; } };
    }
    case 'log-fetch': {
      const after = o.after === undefined ? 0 : int(o.after, '--after');
      const limit = o.limit === undefined ? 5000 : int(o.limit, '--limit');
      if (limit < 1 || limit > 20000) bad('--limit must be 1..20000');
      return { sql: REQUESTS_DDL + `SELECT id, at, license_hash AS hash, hardware_id AS hardwareId, endpoint, result FROM requests WHERE id > ${after} ORDER BY id LIMIT ${limit}; ` +
          'SELECT COALESCE(MAX(id), 0) AS maxId, COALESCE(MIN(id), 0) AS minId FROM requests',
        shape: (e) => ({ rows: e.at(-2).results ?? [], maxId: rows(e)[0]?.maxId ?? 0, minId: rows(e)[0]?.minId ?? 0 }) };
    }
    case 'log-clear': {
      if (o.upto === undefined) bad('log-clear needs --upto ID');
      // bounded: every deleted row counts as a D1 write against the daily quota
      const upto = int(o.upto, '--upto');
      return { sql: REQUESTS_DDL + `DELETE FROM requests WHERE id IN (SELECT id FROM requests WHERE id <= ${upto} ORDER BY id LIMIT 20000) RETURNING 1 AS x; ` +
          `SELECT COUNT(*) AS remaining FROM requests WHERE id <= ${upto}`,
        shape: (e) => ({ deleted: e.at(-2).results?.length ?? 0, remaining: rows(e)[0]?.remaining ?? 0 }) };
    }
    case 'delete': {
      const h = str(hashOf(o));
      return { sql: ALLOWED_DDL + `DELETE FROM allowed_hardware WHERE license_hash = ${h}; DELETE FROM activations WHERE license_hash = ${h}; DELETE FROM releases WHERE license_hash = ${h}; DELETE FROM licenses WHERE license_hash = ${h} RETURNING 1 AS x`,
        shape: (e) => count(e, 'deleted') };
    }
    default: return bad(cmd ? `unknown command "${cmd}"` : 'no command given');
  }
}

// ---- running ----
const MAX_MSG = 2000;
const cap = (t) => (String(t).length > MAX_MSG ? String(t).slice(0, MAX_MSG - 3) + '...' : String(t));
const failure = (code, message, extra = {}) => ({ ok: false, error: code, message: cap(message), ...extra });
export function toFailure(e) {
  const known = ['bad_argument', 'not_found', 'not_logged_in', 'unknown_instance', 'wrangler_failed'];
  const extra = e.id ? { id: e.id, hash: e.hash } : {};
  return failure(known.includes(e.code) ? e.code : 'wrangler_failed', e.message, extra);
}

export { wranglerErrorText };

// opts.spawn replaces spawnSync (tests inject failures)
export function execute(cmd, o, opts = {}) {
  const spawn = opts.spawn ?? spawnSync;
  if (o.instance !== undefined && !validName(o.instance)) bad('bad --instance name');
  if (o.instance && o['persist-to']) bad('--persist-to is for the local database only');
  const p = plan(cmd, o, opts);
  // human mode: only list (table) goes through wrangler's own output; everything else runs the JSON path
  const direct = !o.json && cmd === 'list';
  const sql = direct && p.humanSql ? p.humanSql : p.sql;
  const persistTo = o['persist-to'] ? path.resolve(o['persist-to']) : undefined;
  const args = [wranglerJs, ...d1ExecuteArgs({ instance: o.instance, db: o.db, remote: o.remote, persistTo, json: !direct }, sql)];
  if (o['dry-run']) return { dryRun: true, args, p };
  if (o.instance) ensureConfig(o.instance);
  const env = { ...process.env, CI: 'true', WRANGLER_SEND_METRICS: 'false' };
  const withId = (e) => { if (p.id) { e.id = p.id; e.hash = p.hash; } return e; }; // add: the INSERT may have committed
  if (direct) {
    const r = spawn(process.execPath, args, { stdio: 'inherit', timeout: 120000, env, cwd: root, windowsHide: true });
    if (r.status !== 0) throw coded('wrangler_failed', 'wrangler failed');
    return { direct: true, p };
  }
  const r = spawn(process.execPath, args, { encoding: 'utf8', timeout: 120000, env, cwd: root, maxBuffer: 256 * 1024 * 1024, windowsHide: true });
  if (r.error) {
    const c = r.error.code;
    throw withId(coded('wrangler_failed', c === 'ENOBUFS' ? 'wrangler output too large (over 256 MiB)' : c === 'ETIMEDOUT' ? 'wrangler timed out after 120 s' : 'could not run wrangler: ' + r.error.message));
  }
  if (r.stderr) process.stderr.write(r.stderr);
  if (r.status !== 0) {
    const text = wranglerErrorText(r.stdout, r.stderr);
    if (/UNIQUE constraint failed/i.test(text)) throw withId(coded('bad_argument', 'a license with this hash already exists'));
    throw withId(coded(classifyWranglerError(text), text));
  }
  let entries;
  try { entries = JSON.parse(r.stdout); } catch { throw withId(coded('wrangler_failed', 'unreadable wrangler output')); }
  const result = p.shape(entries); // may throw not_found
  return { result: { ok: true, ...result }, p };
}

const humanLine = (r) => {
  const { ok, ...rest } = r;
  const k = Object.keys(rest);
  return k.length === 1 && typeof rest[k[0]] === 'number' ? `${k[0]}: ${rest[k[0]]}` : JSON.stringify(rest, null, 2);
};

export function main(argv) {
  let o = { json: argv.includes('--json') };
  try {
    const parsed = parse(argv);
    o = parsed.values;
    const cmd = parsed.positionals[0];
    const out = execute(cmd, o);
    if (out.dryRun) {
      const line = '[dry-run] node ' + out.args.map((x) => (/\s/.test(x) ? JSON.stringify(x) : x)).join(' ');
      console.log(o.json ? JSON.stringify({ ok: true, dryRun: true }) : line);
      if (o.json) console.error(line);
    } else if (out.direct) {
      // wrangler printed the table
    } else if (o.json) console.log(JSON.stringify(out.result));
    else {
      if (out.p.id) console.log(`\nLicense id: ${out.p.id}\nProduct key (the same id, grouped for typing): ${groupLicenseId(out.p.id)}\nThis id is the customer's license key. It is NOT stored (only its hash); it cannot be recovered.`);
      else console.log(humanLine(out.result));
    }
    return 0;
  } catch (e) {
    if (o.json) console.log(JSON.stringify(toFailure(e)));
    else {
      console.error('error: ' + cap(e.code === 'not_found' ? 'license not found' : e.message) + (e instanceof ArgError ? '\n' + USAGE : ''));
      if (e.id) console.error(`The license may have been created: id ${e.id}, hash ${e.hash}`);
    }
    return 1;
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) process.exitCode = main(process.argv.slice(2));
