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
  const since = isoSeconds(new Date(now.getTime() - 30 * 86400000));
  const max = intInRange(env.MAX_RELEASES_PER_30_DAYS, 0, 100, 3); // 0 = releases disabled
  // atomic limit check + insert
  const ins = await env.DB.prepare(
    `INSERT INTO releases (license_hash, released_at)
     SELECT ?1, ?2 WHERE (SELECT COUNT(*) FROM releases WHERE license_hash = ?1 AND released_at >= ?3) < ?4`)
    .bind(hash, isoSeconds(now), since, max).run();
  if (!ins.meta.changes) return fail(429, 'too_many_releases');
  await env.DB.prepare('DELETE FROM activations WHERE license_hash = ? AND hardware_id = ?').bind(hash, b.hardwareId).run();
  return reply(200, { released: true });
}

export default {
  async fetch(request, env) {
    try {
      const path = new URL(request.url).pathname;
      if (request.method === 'POST' && path === '/v1/lease') return await lease(request, env);
      if (request.method === 'POST' && path === '/v1/release') return await release(request, env);
      return fail(404, 'not_found');
    } catch (e) {
      console.error(String(e?.message));
      return fail(500, 'server_error');
    }
  },
};
