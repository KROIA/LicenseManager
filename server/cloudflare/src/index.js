import { buildLease, importSigningKey, isoSeconds, normalizeTime, sha256Hex } from './lease.js';

const RE = {
  licenseId: /^[A-Za-z0-9_-]{1,128}$/,
  hardwareId: /^[0-9a-f]{64}$/,
  machineKey: /^(?:[0-9a-f]{64})?$/,
  nonce: /^[A-Za-z0-9_-]{16,64}$/,
};
const MAX_BODY = 2048;

// a variable from a hand-edited config: only an integer in range counts, else the default
const intInRange = (v, lo, hi, dflt) => (/^\d{1,4}$/.test(String(v ?? '').trim()) && Number(v) >= lo && Number(v) <= hi ? Number(v) : dflt);

let keyPem, keyPromise; // cache the imported key (10 ms CPU budget)

const reply = (status, obj) =>
  new Response(JSON.stringify(obj), { status, headers: { 'content-type': 'application/json' } });
const fail = (status, error) => reply(status, { error });

async function readBody(request, fields) {
  if (Number(request.headers.get('content-length')) > MAX_BODY) return null;
  const bytes = new Uint8Array(await request.arrayBuffer());
  if (bytes.length > MAX_BODY) return null;
  let body;
  try { body = JSON.parse(new TextDecoder().decode(bytes)); } catch { return null; }
  if (!body || typeof body !== 'object') return null;
  for (const f of fields) if (typeof body[f] !== 'string' || !RE[f].test(body[f])) return null;
  return body;
}

async function lease(request, env) {
  const b = await readBody(request, ['licenseId', 'hardwareId', 'machineKey', 'nonce']);
  if (!b) return fail(400, 'bad_request');
  const hash = await sha256Hex(b.licenseId);
  const now = new Date();
  const nowIso = isoSeconds(now);
  const lic = await env.DB.prepare('SELECT * FROM licenses WHERE license_hash = ?').bind(hash).first();
  if (!lic) return fail(404, 'unknown_license');
  if (lic.revoked) return fail(403, 'revoked');
  if (lic.valid_until && nowIso > normalizeTime(lic.valid_until, true)) return fail(403, 'expired');

  // a license with a PC list serves only the listed PCs (also for renewals: a removed PC can not renew)
  const list = await env.DB.prepare(`SELECT EXISTS(SELECT 1 FROM allowed_hardware WHERE license_hash = ?1) AS listed,
      EXISTS(SELECT 1 FROM allowed_hardware WHERE license_hash = ?1 AND hardware_id = ?2) AS hit`)
    .bind(hash, b.hardwareId).first();
  if (list.listed && !list.hit) return reply(409, { error: 'no_seats', reason: 'not_listed' });

  const renewed = await env.DB.prepare('UPDATE activations SET last_seen = ? WHERE license_hash = ? AND hardware_id = ?')
    .bind(nowIso, hash, b.hardwareId).run();
  if (!renewed.meta.changes) {
    // atomic seat check + insert
    const ins = await env.DB.prepare(
      `INSERT OR IGNORE INTO activations (license_hash, hardware_id, first_seen, last_seen)
       SELECT ?1, ?2, ?3, ?3 WHERE (SELECT COUNT(*) FROM activations WHERE license_hash = ?1) < ?4`)
      .bind(hash, b.hardwareId, nowIso, lic.seats).run();
    if (!ins.meta.changes) {
      // a concurrent request for the same hardware may have inserted it meanwhile
      const now_ = await env.DB.prepare('SELECT 1 AS x FROM activations WHERE license_hash = ? AND hardware_id = ?')
        .bind(hash, b.hardwareId).first();
      if (!now_) return fail(409, 'no_seats');
    }
  }

  if (keyPem !== env.SIGNING_KEY_PEM) { keyPem = env.SIGNING_KEY_PEM; keyPromise = importSigningKey(keyPem); }
  let data;
  try { data = JSON.parse(lic.data); } catch { data = {}; }
  const text = await buildLease({
    signingKey: await keyPromise,
    appKeyHex: env.APP_KEY_HEX,
    lic: { name: lic.name, data, validFrom: lic.valid_from, validUntil: lic.valid_until },
    licenseId: b.licenseId, hardwareId: b.hardwareId, machineKey: b.machineKey, nonce: b.nonce,
    now, leaseDays: intInRange(env.LEASE_DAYS, 1, 365, 14),
  });
  return new Response(text, { headers: { 'content-type': 'application/json' } });
}

const DAY = 86400000;
const maxReleases = (env) => intInRange(env.MAX_RELEASES_PER_30_DAYS, 0, 100, 3); // 0 = releases disabled

// releasesLeft / releaseLimit / nextReleaseAt (only when nothing is left and a release is in the window)
async function releaseInfo(env, hash, now) {
  const limit = maxReleases(env);
  const since = isoSeconds(new Date(now.getTime() - 30 * DAY));
  const r = await env.DB.prepare('SELECT COUNT(*) AS c, MIN(released_at) AS o FROM releases WHERE license_hash = ? AND released_at >= ?')
    .bind(hash, since).first();
  const releasesLeft = Math.max(0, limit - r.c);
  const info = { releasesLeft, releaseLimit: limit };
  if (releasesLeft === 0 && r.o) info.nextReleaseAt = isoSeconds(new Date(Date.parse(r.o + 'Z') + 30 * DAY));
  return info;
}

async function release(request, env) {
  const b = await readBody(request, ['licenseId', 'hardwareId']);
  if (!b) return fail(400, 'bad_request');
  const hash = await sha256Hex(b.licenseId);
  const known = await env.DB.prepare('SELECT 1 AS x FROM licenses WHERE license_hash = ?').bind(hash).first();
  if (!known) return fail(404, 'unknown_license');
  const act = await env.DB.prepare('SELECT 1 AS x FROM activations WHERE license_hash = ? AND hardware_id = ?')
    .bind(hash, b.hardwareId).first();
  if (!act) return fail(404, 'not_activated');
  const now = new Date();
  const since = isoSeconds(new Date(now.getTime() - 30 * DAY));
  // atomic limit check + insert
  const ins = await env.DB.prepare(
    `INSERT INTO releases (license_hash, released_at)
     SELECT ?1, ?2 WHERE (SELECT COUNT(*) FROM releases WHERE license_hash = ?1 AND released_at >= ?3) < ?4`)
    .bind(hash, isoSeconds(now), since, maxReleases(env)).run();
  // the counts are read after the insert; a concurrent release only makes them more current
  const info = await releaseInfo(env, hash, now);
  if (!ins.meta.changes) return reply(429, { error: 'too_many_releases', ...info });
  await env.DB.prepare('DELETE FROM activations WHERE license_hash = ? AND hardware_id = ?').bind(hash, b.hardwareId).run();
  return reply(200, { released: true, ...info });
}

// read-only; needs no activation (it only reveals a count of the caller's own license)
async function status(request, env) {
  const b = await readBody(request, ['licenseId', 'hardwareId']);
  if (!b) return fail(400, 'bad_request');
  const hash = await sha256Hex(b.licenseId);
  const now = new Date();
  const lic = await env.DB.prepare('SELECT revoked, valid_until FROM licenses WHERE license_hash = ?').bind(hash).first();
  if (!lic) return fail(404, 'unknown_license');
  if (lic.revoked) return fail(403, 'revoked');
  if (lic.valid_until && isoSeconds(now) > normalizeTime(lic.valid_until, true)) return fail(403, 'expired');
  return reply(200, await releaseInfo(env, hash, now));
}

export default {
  async fetch(request, env) {
    try {
      const path = new URL(request.url).pathname;
      if (request.method === 'POST' && path === '/v1/lease') return await lease(request, env);
      if (request.method === 'POST' && path === '/v1/release') return await release(request, env);
      if (request.method === 'POST' && path === '/v1/status') return await status(request, env);
      return fail(404, 'not_found');
    } catch (e) {
      console.error(String(e?.message));
      return fail(500, 'server_error');
    }
  },
};
