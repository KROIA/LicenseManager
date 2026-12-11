#!/usr/bin/env node
// One-click deploy to the owner's Cloudflare account. See README "Deploy". Idempotent; --dry-run changes nothing.
import { spawnSync } from 'node:child_process';
import { generateKeyPairSync, createPrivateKey, createPublicKey, randomBytes } from 'node:crypto';
import { readdirSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { homedir, tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { DEFAULT_NAME, askName, classifyWranglerError, wranglerErrorText, coded, lastLines, configPath, dbName, deleteDatabaseArgs, deleteWorkerArgs, findDatabaseId, validName, writeConfig } from './instance.mjs';
export { findDatabaseId };
import { parseArgs } from 'node:util';
import { createInterface } from 'node:readline/promises';

const root = fileURLToPath(new URL('..', import.meta.url));
const repoRoot = path.resolve(root, '..', '..');
const wranglerJs = path.join(root, 'node_modules', 'wrangler', 'bin', 'wrangler.js');
const PLACEHOLDER_ID = '00000000-0000-0000-0000-000000000000';

// ---- pure helpers (unit-tested) -------------------------------------------------------------

// Replace the value of the `database_id = "..."` line. Returns {text, status: 'set'|'unchanged'|'other'|'missing'}.
export function setDatabaseId(toml, id) {
  const re = /^(\s*database_id\s*=\s*")([^"]*)(")/m;
  const m = re.exec(toml);
  if (!m) return { text: toml, status: 'missing' };
  if (m[2] === id) return { text: toml, status: 'unchanged' };
  if (m[2] !== PLACEHOLDER_ID && m[2] !== '') return { text: toml, status: 'other', current: m[2] };
  return { text: toml.replace(re, `$1${id}$3`), status: 'set' };
}

// Accepts the WRANGLER_OUTPUT_FILE_PATH ndjson (type "deploy", targets) or plain deploy output.
export function extractWorkerUrl(text) {
  for (const line of text.split(/\r?\n/)) {
    try {
      const e = JSON.parse(line);
      const t = e.type === 'deploy' && (e.targets || []).find((x) => /workers\.dev/.test(x));
      if (t) return /^https?:/.test(t) ? t : 'https://' + t;
    } catch { /* not json */ }
  }
  const m = /https:\/\/[A-Za-z0-9.-]+\.workers\.dev/.exec(text);
  return m ? m[0] : null;
}

export function checkKeysDir(dir) {
  const rel = path.relative(repoRoot, path.resolve(dir));
  if (rel === '' || (!rel.startsWith('..') && !path.isAbsolute(rel))) {
    throw coded('bad_argument', `keys folder ${dir} is inside the repository ${repoRoot}; choose a folder outside it (--keys-dir)`);
  }
  return path.resolve(dir);
}

export function generateKeys() {
  const { publicKey, privateKey } = generateKeyPairSync('rsa', { modulusLength: 2048 });
  return {
    privatePem: privateKey.export({ type: 'pkcs8', format: 'pem' }),
    publicPem: publicKey.export({ type: 'spki', format: 'pem' }),
    appKeyHex: randomBytes(32).toString('hex'),
  };
}

const ARG = (m) => coded('bad_argument', m);

// --lease-days 1..365, --max-releases 0..100, --log-max-rows 0..2000000 (strings from the command line); undefined = keep what the config has
export function parseLimits(o) {
  const one = (v, lo, hi, what) => {
    if (v === undefined) return undefined;
    if (!/^[0-9]{1,7}$/.test(v) || Number(v) < lo || Number(v) > hi) throw ARG(`${what} must be an integer from ${lo} to ${hi}`);
    return Number(v);
  };
  return { leaseDays: one(o['lease-days'], 1, 365, '--lease-days'), maxReleases: one(o['max-releases'], 0, 100, '--max-releases'),
    logMaxRows: one(o['log-max-rows'], 0, 2000000, '--log-max-rows') };
}

// Rewrites LEASE_DAYS / MAX_RELEASES_PER_30_DAYS / LOG_MAX_ROWS in an instance config; undefined values keep the existing line.
// A missing line (config written before the variable existed) is appended; ponytail: assumes [vars] is the last section, as configText writes it.
export function setConfigVars(toml, { leaseDays, maxReleases, logMaxRows }) {
  const put = (t, key, v) => {
    if (v === undefined) return t;
    const re = new RegExp(`^(${key}\\s*=\\s*")[^"]*(")`, 'm');
    return re.test(t) ? t.replace(re, `$1${v}$2`) : new RegExp(`${key}`).test(t) ? t : t.replace(/\s*$/, `\n${key} = "${v}"\n`);
  };
  return put(put(put(toml, 'LEASE_DAYS', leaseDays), 'MAX_RELEASES_PER_30_DAYS', maxReleases), 'LOG_MAX_ROWS', logMaxRows);
}

// name of the first requested variable the config does not hold with that value, or null
export function unsetVars(toml, { leaseDays, maxReleases, logMaxRows }) {
  const has = (key, v) => v === undefined || new RegExp(`^${key}\\s*=\\s*"${v}"\\s*(#.*)?$`, 'm').test(toml);
  if (!has('LEASE_DAYS', leaseDays)) return 'LEASE_DAYS';
  if (!has('MAX_RELEASES_PER_30_DAYS', maxReleases)) return 'MAX_RELEASES_PER_30_DAYS';
  if (!has('LOG_MAX_ROWS', logMaxRows)) return 'LOG_MAX_ROWS';
  return null;
}

// LM_SIGNING_KEY_PEM / LM_APP_KEY_HEX from an environment object; never echoes a value in an error.
export function readKeysEnv(env) {
  const pem = env.LM_SIGNING_KEY_PEM, hex = env.LM_APP_KEY_HEX;
  if (!pem) throw ARG('--keys-env: LM_SIGNING_KEY_PEM is not set');
  if (!hex) throw ARG('--keys-env: LM_APP_KEY_HEX is not set');
  let ok = false;
  try { const k = createPrivateKey(pem); ok = k.asymmetricKeyType === 'rsa' && /BEGIN PRIVATE KEY/.test(pem); } catch { /* malformed */ }
  if (!ok) throw ARG('--keys-env: LM_SIGNING_KEY_PEM is not a PKCS#8 RSA private key (PEM)');
  if (!/^[0-9a-f]{64}$/.test(hex)) throw ARG('--keys-env: LM_APP_KEY_HEX must be 64 lowercase hex characters');
  return { pem, appKeyHex: hex };
}

// account name from `wrangler whoami --json` output, or null
export function accountFromWhoami(text) {
  try {
    const j = JSON.parse(text);
    return (Array.isArray(j.accounts) ? j.accounts.map((x) => x.name).filter(Boolean) : []).join(', ') || j.email || null;
  } catch { return null; }
}

// newest created_on of `wrangler deployments list --json` (array or {deployments}), or null
export function latestDeployment(text) {
  try {
    const j = JSON.parse(text);
    const t = (Array.isArray(j) ? j : j.deployments ?? []).map((d) => d?.created_on).filter((x) => typeof x === 'string');
    return t.sort((a, b) => Date.parse(b) - Date.parse(a))[0] ?? null;
  } catch { return null; }
}

const MAX_MSG = 2000;
export const failureDoc = (e) => {
  const known = ['bad_argument', 'not_found', 'not_logged_in', 'unknown_instance', 'wrangler_failed'];
  const m = String(e.message);
  return { ok: false, error: known.includes(e.code) ? e.code : 'wrangler_failed', message: m.length > MAX_MSG ? m.slice(0, MAX_MSG - 3) + '...' : m, ...(e.extra ?? {}) };
};

// ---- main -----------------------------------------------------------------------------------

const HELP = `Usage: node scripts/setup.mjs [options]
(setup-cloudflare.bat and delete-cloudflare.bat take no options; they ask for the name.)
One independent instance per application: Worker NAME, D1 database NAME-db, keys in <keys-dir>.
  --name NAME         instance name: lowercase letters, digits, dashes (asked if missing; normalized, default ${DEFAULT_NAME})
  --keys-dir PATH     keys folder, must be outside the repository
                      (default %USERPROFILE%\\LicenseManagerKeys\\NAME)
  --no-app-key        do not create / upload an application key
  --test-license      create a test license (1 seat) without asking
  --no-test-license   do not create a test license, do not ask
  --yes               skip the "Continue?" question (setup) / the typed confirmation (--delete); no name prompt: --name is then required
  --json              progress and wrangler output go to stderr; stdout gets exactly one JSON document (set up, --delete, --status);
                      needs --yes for set up / --delete, cannot be combined with --test-license
  --status            print {ok,loggedIn,account,instanceConfig,databaseId,lastDeployment} (with --name: instance fields); never fails when logged out
  --login             run the Cloudflare login (opens a browser), then print the status document
  --keys-env          take the keys from LM_SIGNING_KEY_PEM / LM_APP_KEY_HEX (both required); no keys folder, no test license
  --lease-days D      lease length 1-365, written to the instance config before the deploy (default: keep the configured value)
  --max-releases M    seat releases per 30 days 0-100, same handling
  --log-max-rows N    request log size in rows 0-2000000 (0 = log off), same handling
  --delete            DELETE the instance (Worker + database + local config); asks to type the name
  --dry-run           print what would happen; change nothing, write nothing, no wrangler call
  --help              this text`;

export async function main(argv = process.argv.slice(2), deps = {}) {
  const spawn = deps.spawn ?? spawnSync;
  let o;
  try { ({ values: o } = parseArgs({ args: argv, options: {
    name: { type: 'string' }, 'keys-dir': { type: 'string' }, 'no-app-key': { type: 'boolean' },
    'test-license': { type: 'boolean' }, 'no-test-license': { type: 'boolean' }, delete: { type: 'boolean' },
    yes: { type: 'boolean' }, 'dry-run': { type: 'boolean' }, help: { type: 'boolean' },
    json: { type: 'boolean' }, status: { type: 'boolean' }, login: { type: 'boolean' }, 'keys-env': { type: 'boolean' },
    'lease-days': { type: 'string' }, 'max-releases': { type: 'string' }, 'log-max-rows': { type: 'string' } } })); } catch (e) { throw ARG(e.message); }
  if (o.help) { console.log(HELP); return; }
  const json = !!o.json;
  const out = (...a) => (json ? console.error : console.log)(...a); // JSON mode: stdout is reserved for the final document
  const limits = parseLimits(o);
  if (o.name !== undefined && !validName(o.name)) throw ARG(`bad name "${o.name}": lowercase letters, digits and dashes, 1-54 chars, no leading/trailing dash`);
  if (o['keys-env'] && (o['test-license'] || o['no-app-key'] || o['keys-dir'])) throw ARG('--keys-env cannot be combined with --test-license, --no-app-key or --keys-dir');
  if (o.yes && !o.name && !o.status && !o.login && !o['dry-run']) throw ARG('--yes needs --name (no name prompt)');
  if (json && !o.yes && !o.status && !o.login && !o['dry-run']) throw ARG('--json needs --yes (no prompt can be answered)');
  if (json && o['test-license']) throw ARG('--json cannot be combined with --test-license (the license id would go to the log)');
  let keys = null;
  if (o['keys-env'] && !o.status && !o.login && !o.delete) keys = readKeysEnv(process.env);
  // the keys live in `keys` only; no child process may inherit them
  delete process.env.LM_SIGNING_KEY_PEM; delete process.env.LM_APP_KEY_HEX;
  const env = { ...process.env, WRANGLER_SEND_METRICS: 'false' };
  const wr = (args, opt = {}) => spawn(process.execPath, [wranglerJs, ...args], {
    cwd: opt.cwd ?? root, env: { ...env, ...opt.env }, encoding: 'utf8', timeout: opt.timeout ?? 300000,
    stdio: opt.stream ? (json ? ['ignore', 2, 2] : 'inherit') : opt.input !== undefined ? ['pipe', json ? 2 : 'inherit', json ? 2 : 'inherit'] : opt.inherit && !json ? 'inherit' : ['ignore', 'pipe', 'pipe'],
    input: opt.input,
    windowsHide: json || !opt.visible, // only the interactive login / first deploy of the console version need a visible window
  });
  // JSON mode: output of the long steps is captured (to read wrangler's error) and forwarded to stderr afterwards
  const wrLog = (args, opt = {}) => {
    const r = wr(args, opt);
    if (json && opt.inherit) { if (r.stdout) process.stderr.write(r.stdout); if (r.stderr) process.stderr.write(r.stderr); }
    return r;
  };
  const errText = (r) => wranglerErrorText(r.stdout, r.stderr);
  const accountOf = () => {
    const r = wr(['whoami', '--json'], { timeout: 30000 });
    if (r.status === 0) return { loggedIn: true, account: accountFromWhoami(r.stdout) };
    let answered = false; // only wrangler's own {"loggedIn":false} counts as logged out
    try { answered = JSON.parse(r.stdout)?.loggedIn === false; } catch { /* not that document */ }
    if (answered) return { loggedIn: false, account: null };
    throw coded('wrangler_failed', 'wrangler whoami failed: ' + (r.error?.message ?? (lastLines(errText(r)) || 'exit code ' + r.status)));
  };
  const statusDoc = (n) => {
    const doc = { ok: true, ...accountOf() };
    if (n === undefined) return doc;
    const cp = configPath(n);
    let databaseId = null;
    if (existsSync(cp)) { const id = /^database_id\s*=\s*"([^"]*)"/m.exec(readFileSync(cp, 'utf8'))?.[1]; databaseId = id && id !== PLACEHOLDER_ID ? id : null; }
    // ponytail: `deployments list --json` field names (created_on) are taken from the API, unverified without an account; any failure -> null
    let lastDeployment = null;
    if (doc.loggedIn) { try { const r = wr(['deployments', 'list', '--name', n, '--json'], { timeout: 30000 }); if (r.status === 0) lastDeployment = latestDeployment(r.stdout); } catch { /* stays null */ } }
    return { ...doc, instanceConfig: existsSync(cp), databaseId, lastDeployment };
  };
  if (o.status) return statusDoc(o.name);
  if (o.login) {
    wr(['login'], { stream: true, visible: true, timeout: 600000 }); // JSON mode: the login URL goes to stderr while wrangler waits
    return statusDoc(o.name);
  }
  const dry = !!o['dry-run'];
  const ask = async (q) => { const rl = createInterface({ input: process.stdin, output: json ? process.stderr : process.stdout }); const a = await rl.question(q); rl.close(); return a.trim(); };

  const say = (t) => out(t);
  let name = o.name;
  if (!name) {
    if (dry) name = DEFAULT_NAME;
    else if (o.yes) throw ARG('--yes needs --name (no name prompt)');
    else if (o.delete) {
      const found = existsSync(path.join(root, 'instances')) ? readdirSync(path.join(root, 'instances')) : [];
      say(found.length ? `Instances found locally: ${found.join(', ')}` : 'No local instance configs found (instances/ is empty).');
      name = await askName(ask, say, { prompt: 'Application name to delete (empty = cancel): ' });
      if (!name) { say('Cancelled; nothing deleted.'); return; }
    } else name = await askName(ask, say, { prompt: `Application name [${DEFAULT_NAME}]: `, defaultName: DEFAULT_NAME });
  }
  if (!validName(name)) throw ARG(`bad name "${name}": lowercase letters, digits and dashes, 1-54 chars, no leading/trailing dash`);
  const db = dbName(name);
  const cfgPath = configPath(name);
  const keysDir = keys ? null : checkKeysDir(o['keys-dir'] ?? path.join(process.env.USERPROFILE || homedir(), 'LicenseManagerKeys', name));
  const tag = dry ? '[dry-run] would run: ' : 'run: ';
  const step = (n, t) => out(`\n== Step ${n}: ${t}`);
  const acct = ' If your login has several Cloudflare accounts, set the environment variable CLOUDFLARE_ACCOUNT_ID first.';
  const fail = (stepName, r, hint, code) => {
    const e = coded(code ?? classifyWranglerError(hint), `${stepName} failed (exit code ${r.status ?? r.error?.message}): ${lastLines(hint, 8)}`);
    e.human = `\nFAILED at step "${stepName}" (exit code ${r.status ?? r.error?.message}). ${hint}\nSteps already done are not undone; run the script again to continue.`;
    throw e;
  };
  const show = (args) => out(tag + 'wrangler ' + args.join(' '));
  const cfg = ['--config', cfgPath];

  // 1. login
  step(1, 'Cloudflare login');
  if (dry) { show(['whoami', '--json']); show(['login']); }
  else {
    if (wr(['whoami', '--json']).status !== 0) {
      if (json) fail('login', { status: 1 }, 'Not logged in; run the login first (setup.mjs --login).', 'not_logged_in');
      out('Not logged in. A browser window opens for the Cloudflare login.');
      wr(['login'], { stream: true, visible: true, timeout: 600000 });
      if (wr(['whoami', '--json']).status !== 0) fail('login', { status: 1 }, 'Still not logged in. Run "node node_modules/wrangler/bin/wrangler.js login" manually.', 'not_logged_in');
    }
    out('Logged in.');
  }

  if (!o.delete) await confirmPlan();

  // Never replace the keys of a live instance: new keys would lock out every shipped application / license.
  if (!o.delete && !dry && keysDir) {
    const newKeys = !existsSync(path.join(keysDir, 'private-key.pem')) || (!o['no-app-key'] && !existsSync(path.join(keysDir, 'app-key.txt')));
    if (newKeys && hasSigningSecret()) {
      throw coded('bad_argument', `instance "${name}" already has keys (its Worker holds the signing secret), but the keys folder ${keysDir} is incomplete. Use the project's keys (--keys-env from the License Manager Tool) or restore the keys folder. Nothing was changed.`);
    }
  }

  // true when the Worker already holds SIGNING_KEY_PEM; a Worker that does not exist is false, any other failure stops the run
  function hasSigningSecret() {
    const r = wr(['secret', 'list', '--name', name, '--format', 'json'], { timeout: 60000 });
    if (r.status === 0) {
      try { return JSON.parse(r.stdout).some((x) => x?.name === 'SIGNING_KEY_PEM'); } catch { fail('secret list', r, 'unreadable answer; refusing to create new keys without knowing.'); }
    }
    const text = errText(r);
    if (/not ?found|does not exist|10007/i.test(text)) return false;
    return fail('secret list', r, text + acct);
  }

  const listDbId = (cwd) => {
    const r = wr(['d1', 'list', '--json'], { cwd });
    if (r.status !== 0) fail('d1 list', r, errText(r) + acct);
    return findDatabaseId(r.stdout, db);
  };

  if (o.delete) return deleteInstance();

  async function confirmPlan() {
    let account = null;
    if (!dry) {
      try {
        account = accountFromWhoami(wr(['whoami', '--json']).stdout);
      } catch { /* skip the line */ }
    }
    const have = keysDir && existsSync(path.join(keysDir, 'private-key.pem'));
    say(`\nPlan:\n  Worker:       ${name}\n  Database:     ${db}\n  Keys:         ${keysDir ? `${keysDir} (${have ? 'existing keys are reused' : 'new keys will be created'})` : 'from the environment (--keys-env)'}` + (account ? `\n  Account:      ${account}` : ''));
    if (!dry && !o.yes && /^n/i.test(await ask('Continue? [Y/n] '))) { say('Cancelled; nothing changed.'); throw coded('cancelled', 'cancelled'); }
  }

  // 2. database + per-instance config
  step(2, `D1 database "${db}" and config ${cfgPath}`);
  let dbId = null;
  if (dry) {
    show(['d1', 'list', '--json']); show(['d1', 'create', db, '--update-config=false']); show(['d1', 'list', '--json']);
    if (limits.leaseDays !== undefined) out(`[dry-run] would set LEASE_DAYS=${limits.leaseDays} in the instance config`);
    if (limits.maxReleases !== undefined) out(`[dry-run] would set MAX_RELEASES_PER_30_DAYS=${limits.maxReleases} in the instance config`);
    if (limits.logMaxRows !== undefined) out(`[dry-run] would set LOG_MAX_ROWS=${limits.logMaxRows} in the instance config`);
    out(`[dry-run] would write ${cfgPath}: Worker "${name}", binding DB -> "${db}" with the id from the list, [vars], main = ../../src/index.js (base wrangler.toml untouched)`);
  } else {
    dbId = listDbId();
    if (!dbId) {
      const r = wr(['d1', 'create', db, '--update-config=false']);
      if (r.status !== 0) fail('d1 create', r, errText(r) + acct);
      dbId = listDbId();
      if (!dbId) fail('d1 list', { status: 1 }, 'The new database is not in the list.');
      out('Database created.');
    } else out('Database exists.');
    if (!existsSync(cfgPath)) {
      writeConfig(name, dbId);
      out('Config written.');
    } else {
      const res = setDatabaseId(readFileSync(cfgPath, 'utf8'), dbId);
      if (res.status === 'set') { writeFileSync(cfgPath, res.text); out('Config: database_id set.'); }
      else if (res.status === 'unchanged') out('Config already up to date.');
      else if (res.status === 'other') out(`Config holds another database id (${res.current}) than the account's "${db}" (${dbId}); left unchanged. Delete ${cfgPath} to regenerate.`);
      else fail('config', { status: 1 }, `No database_id line in ${cfgPath}.`, 'wrangler_failed');
    }
    // limits: only an explicit option changes the configured value
    const before = readFileSync(cfgPath, 'utf8');
    const after = setConfigVars(before, limits);
    if (after !== before) { writeFileSync(cfgPath, after); out('Config: limits updated.'); }
    const missing = unsetVars(readFileSync(cfgPath, 'utf8'), limits);
    if (missing) fail('config', { status: 1 }, `${cfgPath} cannot take ${missing}: the line is missing or not of the form NAME = "value" at the start of a line. Fix the file or delete it to regenerate.`, 'wrangler_failed');
  }

  // 3. schema
  step(3, 'schema');
  const schemaArgs = ['d1', 'execute', db, '--remote', ...cfg, '--file', 'schema.sql', '--yes'];
  if (dry) show(schemaArgs);
  else { const r = wrLog(schemaArgs, { inherit: true }); if (r.status !== 0) fail('schema', r, (json ? errText(r) + '\n' : '') + `Is the database id in ${cfgPath} right?`); }

  // 4. keys
  step(4, keys ? 'keys from the environment (not stored anywhere)' : `keys in ${keysDir}`);
  const f = (n) => path.join(keysDir ?? '', n);
  let privatePem, publicPem, appKeyHex = null;
  const writes = [];
  if (keys) {
    ({ pem: privatePem, appKeyHex } = keys);
    keys = null;
  } else if (existsSync(f('private-key.pem'))) {
    privatePem = readFileSync(f('private-key.pem'), 'utf8');
    out('private-key.pem exists: reused (never regenerated).');
  } else {
    if (existsSync(f('public-key.pem'))) throw coded('bad_argument', 'public-key.pem exists without private-key.pem; refusing to continue, resolve this manually');
    ({ privatePem, publicPem } = generateKeys());
    writes.push(['private-key.pem', privatePem]);
  }
  if (!keysDir) { /* --keys-env: nothing to store */ }
  else if (existsSync(f('public-key.pem'))) { publicPem = readFileSync(f('public-key.pem'), 'utf8'); out('public-key.pem exists: reused.'); }
  else {
    if (!publicPem) publicPem = createPublicKey(createPrivateKey(privatePem)).export({ type: 'spki', format: 'pem' });
    writes.push(['public-key.pem', publicPem]);
  }
  if (keysDir && !o['no-app-key']) {
    if (existsSync(f('app-key.txt'))) {
      appKeyHex = readFileSync(f('app-key.txt'), 'utf8').trim();
      if (!/^[0-9a-f]{64}$/.test(appKeyHex)) throw coded('bad_argument', 'app-key.txt exists but is not 64 lowercase hex chars; fix or remove it manually');
      out('app-key.txt exists: reused.');
    } else { appKeyHex = randomBytes(32).toString('hex'); writes.push(['app-key.txt', appKeyHex + '\n']); }
  }
  for (const [n] of writes) out(`${dry ? '[dry-run] would write' : 'writing'} ${f(n)}`);
  if (!dry && writes.length) {
    mkdirSync(keysDir, { recursive: true });
    for (const [n, c] of writes) writeFileSync(f(n), c, { flag: 'wx', mode: 0o600 }); // wx: never overwrite
  }

  // 5. secrets BEFORE deploy: `secret put` creates a draft Worker when none exists (confirm defaults to yes); the deploy
  //    then replaces its code and keeps the secrets, so the Worker never runs without its signing key.
  step(5, 'secrets');
  const secrets = [['SIGNING_KEY_PEM', privatePem], ...(appKeyHex ? [['APP_KEY_HEX', appKeyHex]] : [])];
  for (const [sname, value] of secrets) {
    const args = ['secret', 'put', sname, '--name', name, ...cfg];
    if (dry) { show(args); out('          (value via stdin: <hidden>)'); continue; }
    const r = wr(args, { input: value });
    if (r.status !== 0) fail(`secret ${sname}`, r, 'The value is passed via stdin; see the wrangler message above.' + acct);
  }

  // known cheaply: does the Worker have a previous deployment? (unknown counts as none, so the hint is shown)
  const hadDeployment = () => { try { const r = wr(['deployments', 'list', '--name', name, '--json'], { timeout: 30000 }); return r.status === 0 && latestDeployment(r.stdout) !== null; } catch { return false; } };

  // 6. deploy
  step(6, 'deploy');
  let url = null;
  if (dry) { show(['deploy', '--name', name, ...cfg]); out('[dry-run] stdio is inherited (a first deploy may ask for a workers.dev subdomain); the URL is read from WRANGLER_OUTPUT_FILE_PATH'); }
  else {
    const tmp = mkdtempSync(path.join(tmpdir(), 'lic-deploy-'));
    const outFile = path.join(tmp, 'out.ndjson');
    writeFileSync(outFile, '');
    const r = wrLog(['deploy', '--name', name, ...cfg], { inherit: true, visible: true, timeout: 900000, env: { WRANGLER_OUTPUT_FILE_PATH: outFile } });
    const text = readFileSync(outFile, 'utf8');
    rmSync(tmp, { recursive: true, force: true });
    if (r.status !== 0) fail('deploy', r, (json ? errText(r) + (hadDeployment() ? '' : '\nIf this is the first deployment in this Cloudflare account, register a workers.dev subdomain in the Cloudflare dashboard (Workers & Pages), then deploy again.') : 'A first deploy needs a workers.dev subdomain; answer the prompt above.') + acct);
    url = extractWorkerUrl(text);
    if (!url) out('Could not read the URL from wrangler output; see the "Deployed ..." line above.');
  }

  // 7. test license
  step(7, 'test license');
  let makeTest = o['test-license'] ? true : (o['no-test-license'] || o['keys-env']) ? false : null;
  if (makeTest === null) {
    if (dry) { out('[dry-run] would ask "Create a test license? [y/N]" (default no)'); makeTest = false; }
    else makeTest = /^y/i.test(await ask('Create a test license (1 seat, name TEST-1)? [y/N] '));
  }
  if (makeTest) {
    const lic = ['scripts/license.mjs', 'add', '--instance', name, '--seats', '1', '--name', 'TEST-1'];
    const infoPath = f('online-example-info.json');
    if (dry) {
      out(`${tag}node ${lic.join(' ')}`);
      out(`[dry-run] would write ${infoPath} {url, publicKeyPem, licenseId, appKeyHex}`);
      out(`[dry-run] would print: build\\Debug\\OnlineExample.exe "${infoPath}"`);
    } else {
      const r = spawn(process.execPath, lic, { cwd: root, env, encoding: 'utf8', timeout: 300000, windowsHide: true });
      if (r.status !== 0) fail('test license', r, (r.stderr || '').trim());
      const id = /^License id: (\S+)/m.exec(r.stdout)?.[1];
      if (!id) fail('test license', r, 'License id not found in the output.');
      out(`Test license id (shown once, not stored): ${id}`);
      writeFileSync(infoPath, JSON.stringify({ url, publicKeyPem: publicPem, licenseId: id, appKeyHex: appKeyHex ?? '' }, null, 2));
      out(`Wrote ${infoPath}\nTry it from the repository root:\n  build\\Debug\\OnlineExample.exe "${infoPath}"\nOne run per test license: the example keeps the seat. For another run add a test license with: node scripts/license.mjs add ...`);
    }
  }

  // 8. summary
  out(`
== Summary${dry ? ' (dry run: nothing was changed)' : ''} - instance "${name}"
Server URL:   ${url ?? '(shown by wrangler deploy above)'}
Worker:       ${name}     Database: ${db}     Config: ${cfgPath}
Keys folder:  ${keysDir ?? '(none: the keys came from the environment)'}
  private-key.pem  signing key, uploaded as secret SIGNING_KEY_PEM. Never share it.
  public-key.pem   what the application embeds to verify licenses.
  app-key.txt      application key (secret APP_KEY_HEX), unwrapped on the client with its machine key.
BACK UP this folder and never put it in a repository. Losing private-key.pem means a new key and a new build of every application.
Next steps in YOUR application (see documentation/OnlineLicensing.md in the repository root):
  1. server URL -> LicenseServer::Config::serverUrl
  2. content of public-key.pem -> Config::publicKey (embed it with EncryptedConstant::encrypt_string)
  3. app-key.txt is the application key your protected feature depends on: keep it with the vendor, never ship it.
Add licenses:    node scripts/license.mjs add --instance ${name} --seats N --name CUSTOMER
Revoke / list:   node scripts/license.mjs revoke --instance ${name} --id <licenseId>
                 node scripts/license.mjs list --instance ${name}
Delete instance: delete-cloudflare.bat (enter ${name})
CPU time: Cloudflare dashboard > Workers & Pages > ${name} > Metrics (free plan limit: 10 ms per request).`);

  return { ok: true, name, url, databaseId: dbId, ...(dry ? { dryRun: true } : {}) };

  // ---- delete ----
  async function deleteInstance() {
    out(`\n== Delete instance "${name}"\nThis deletes Worker "${name}" and database "${db}" from the Cloudflare account, including ALL licenses and activations.`);
    if (!dry && !o.yes && (await ask(`Type the instance name (${name}) to confirm: `)) !== name) throw coded('bad_argument', 'confirmation did not match; nothing deleted');
    const result = { ok: true, name, worker: false, database: false };
    const wArgs = deleteWorkerArgs(name);
    const dArgs = deleteDatabaseArgs(name);
    // run from an empty temp dir: no wrangler.toml can be discovered, so only the explicit --name counts
    const empty = mkdtempSync(path.join(tmpdir(), 'lic-del-'));
    try {
      if (dry) {
        show(wArgs); show(['d1', 'list', '--json']); show(dArgs);
        out(`[dry-run] would remove ${path.dirname(cfgPath)}`);
        result.dryRun = true;
      } else {
        const r = wr(wArgs, { cwd: empty });
        if (r.status === 0) { out('Worker deleted.'); result.worker = true; }
        else if (/not ?found|could not find|does not exist|10007/i.test((r.stdout || '') + (r.stderr || ''))) out('Worker already gone.');
        else fail('delete worker', r, errText(r));
        if (listDbId(empty)) {
          const d = wr(dArgs, { cwd: empty });
          if (d.status !== 0) fail('delete database', d, errText(d));
          out('Database deleted.'); result.database = true;
        } else out('Database already gone.');
        rmSync(path.dirname(cfgPath), { recursive: true, force: true });
        out('Local config removed.');
      }
    } catch (e) {
      e.extra = { worker: result.worker, database: result.database }; // what is gone so far
      throw e;
    } finally { rmSync(empty, { recursive: true, force: true }); }
    out(`The keys folder was NOT deleted: ${keysDir}\nRemove it by hand once the instance is gone for good.`);
    return result;
  }
}

// Runs main and turns the outcome into output and an exit code; with --json stdout gets exactly one document.
export async function run(argv, deps = {}) {
  const json = argv.includes('--json');
  const emit = deps.stdout ?? ((t) => process.stdout.write(t));
  try {
    const doc = await main(argv, deps);
    if (json && doc) emit(JSON.stringify(doc) + '\n');
    else if (doc && 'loggedIn' in doc) console.log(JSON.stringify(doc, null, 2)); // human --status / --login
    return 0;
  } catch (e) {
    if (e.code === 'cancelled') return 0;
    if (json) emit(JSON.stringify(failureDoc(e)) + '\n');
    else console.error(e.human ?? 'error: ' + e.message);
    return 1;
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  run(process.argv.slice(2)).then((c) => { process.exitCode = c; });
}