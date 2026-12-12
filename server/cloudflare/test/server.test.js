import { env } from 'cloudflare:test';
import { describe, it, expect } from 'vitest';
import { sha256Hex } from '../src/lease.js';
import { addLicense, call as callWorker, lease, release, post, verify, unwrap, hw, MK, NONCE } from './helpers.js';

const withAppKey = { ...env, APP_KEY_HEX: env.TEST_APP_KEY_HEX };
const iso = (d) => d.toISOString().slice(0, 19);

describe('lease', () => {
  it('activates, signs, fills the payload', async () => {
    const id = await addLicense({ name: 'Acme', data: { edition: 'pro' }, from: '2026-01-01' });
    const before = Date.now();
    const res = await lease(id, hw(1));
    expect(res.status).toBe(200);
    expect(res.headers.get('content-type')).toContain('application/json');
    const body = await res.text();
    expect(JSON.parse(body).libraryInfo).toEqual({ version: 'server-1' });
    const { ok, payload: p } = await verify(env.TEST_PUBLIC_KEY_PEM, body);
    expect(ok).toBe(true);
    expect(p).toMatchObject({ schema: 3, licenseId: id, name: 'Acme', licenseData: { edition: 'pro' },
      hardwareId: hw(1), validFrom: '2026-01-01', nonce: NONCE, wrappedKey: '' });
    expect(p.issuedAt).toMatch(/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d$/);
    const issued = Date.parse(p.issuedAt + 'Z');
    expect(issued).toBeGreaterThanOrEqual(before - 1000);
    expect(Date.parse(p.validUntil + 'Z') - issued).toBe(14 * 86400000);
  });

  it('caps validUntil by the entitlement end', async () => {
    const until = iso(new Date(Date.now() + 2 * 86400000));
    const id = await addLicense({ until });
    const { payload } = await verify(env.TEST_PUBLIC_KEY_PEM, await (await lease(id, hw(1))).text());
    expect(payload.validUntil).toBe(until);
    const date = iso(new Date(Date.now() + 3 * 86400000)).slice(0, 10);
    const id2 = await addLicense({ until: date });
    const r2 = await verify(env.TEST_PUBLIC_KEY_PEM, await (await lease(id2, hw(1))).text());
    expect(r2.payload.validUntil).toBe(date + 'T23:59:59');
  });

  it('signs licenseValidUntil: the license end, whatever validUntil is', async () => {
    const until = iso(new Date(Date.now() + 2 * 86400000));
    let r = await verify(env.TEST_PUBLIC_KEY_PEM, await (await lease(await addLicense({ until }), hw(1))).text());
    expect(r.payload.licenseValidUntil).toBe(until);
    expect(r.payload.validUntil).toBe(until);
    const date = iso(new Date(Date.now() + 400 * 86400000)).slice(0, 10);
    r = await verify(env.TEST_PUBLIC_KEY_PEM, await (await lease(await addLicense({ until: date }), hw(1))).text());
    expect(r.payload.licenseValidUntil).toBe(date + 'T23:59:59');
    expect(r.payload.validUntil).not.toBe(r.payload.licenseValidUntil);
    r = await verify(env.TEST_PUBLIC_KEY_PEM, await (await lease(await addLicense({}), hw(1))).text());
    expect(r.payload.licenseValidUntil).toBe('');
  });

  it('renewal consumes no seat; second machine gets 409', async () => {
    const id = await addLicense({ seats: 1 });
    expect((await lease(id, hw(1))).status).toBe(200);
    expect((await lease(id, hw(1))).status).toBe(200);
    const r = await lease(id, hw(2));
    expect(r.status).toBe(409);
    expect(await r.json()).toEqual({ error: 'no_seats' });
  });

  it('seat limit holds under concurrency', async () => {
    const id = await addLicense({ seats: 1 });
    const rs = await Promise.all([1, 2, 3, 4, 5, 6].map((i) => lease(id, hw(i))));
    expect(rs.filter((r) => r.status === 200).length).toBe(1);
    expect(rs.filter((r) => r.status === 409).length).toBe(5);
  });

  it('revoked, unknown, expired', async () => {
    expect((await lease(await addLicense({ revoked: 1 }), hw(1))).status).toBe(403);
    expect((await lease('doesnotexist', hw(1))).status).toBe(404);
    const r = await lease(await addLicense({ until: '2020-01-01' }), hw(1));
    expect(r.status).toBe(403);
    expect(await r.json()).toEqual({ error: 'expired' });
  });

  it('wraps the app key with the machine key', async () => {
    const id = await addLicense({ seats: 2 });
    const r = await callWorker(new Request('https://x/v1/lease', { method: 'POST',
      body: JSON.stringify({ licenseId: id, hardwareId: hw(1), machineKey: MK, nonce: NONCE }) }), withAppKey);
    const { payload } = await verify(env.TEST_PUBLIC_KEY_PEM, await r.text());
    expect(await unwrap(payload.wrappedKey, MK)).toBe(env.TEST_APP_KEY_HEX);
    const r2 = await callWorker(new Request('https://x/v1/lease', { method: 'POST',
      body: JSON.stringify({ licenseId: id, hardwareId: hw(1), machineKey: '', nonce: NONCE }) }), withAppKey);
    expect((await verify(env.TEST_PUBLIC_KEY_PEM, await r2.text())).payload.wrappedKey).toBe('');
  });
});

describe('release', () => {
  it('frees the seat, then hits the limit', async () => {
    const id = await addLicense({ seats: 1 });
    expect((await release(id, hw(1))).status).toBe(404); // not activated
    expect((await release('nope', hw(1))).status).toBe(404);
    for (let i = 1; i <= 3; i++) {
      expect((await lease(id, hw(i))).status).toBe(200);
      const r = await release(id, hw(i));
      expect(r.status).toBe(200);
      expect(await r.json()).toEqual({ released: true, releasesLeft: 3 - i, releaseLimit: 3,
        ...(i === 3 && { nextReleaseAt: expect.stringMatching(/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d$/) }) });
    }
    expect((await lease(id, hw(4))).status).toBe(200);
    const r = await release(id, hw(4));
    expect(r.status).toBe(429);
    const j = await r.json();
    expect(j).toMatchObject({ error: 'too_many_releases', releasesLeft: 0, releaseLimit: 3 });
    const next = Date.parse(j.nextReleaseAt + 'Z');
    expect(next - Date.now()).toBeGreaterThan(29.9 * 86400000);
    expect(next - Date.now()).toBeLessThanOrEqual(30 * 86400000);
  });
});

describe('status', () => {
  const status = (licenseId, hardwareId = hw(1), e = env) =>
    callWorker(new Request('https://x/v1/status', { method: 'POST', body: JSON.stringify({ licenseId, hardwareId }) }), e);
  const count = async (id) => (await env.DB.prepare('SELECT COUNT(*) AS c FROM releases WHERE license_hash = ?')
    .bind(await sha256Hex(id)).first()).c;
  it('counts down, hides nextReleaseAt until 0 left, writes nothing', async () => {
    const id = await addLicense({ seats: 1 });
    let r = await status(id); // no activation needed
    expect(r.status).toBe(200);
    expect(await r.json()).toEqual({ releasesLeft: 3, releaseLimit: 3 });
    for (let i = 1; i <= 2; i++) { await lease(id, hw(i)); await release(id, hw(i)); }
    expect(await (await status(id)).json()).toEqual({ releasesLeft: 1, releaseLimit: 3 });
    await lease(id, hw(3)); await release(id, hw(3));
    const j = await (await status(id)).json();
    expect(j).toMatchObject({ releasesLeft: 0, releaseLimit: 3 });
    expect(j.nextReleaseAt).toMatch(/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d$/);
    const before = await count(id);
    await status(id); await status(id);
    expect(await count(id)).toBe(before);
  });
  it('releases disabled: limit 0, left 0, no nextReleaseAt', async () => {
    const id = await addLicense({});
    expect(await (await status(id, hw(1), { ...env, MAX_RELEASES_PER_30_DAYS: '0' })).json()).toEqual({ releasesLeft: 0, releaseLimit: 0 });
  });
  it('validates like release', async () => {
    expect((await status('nope')).status).toBe(404);
    expect(await (await status(await addLicense({ revoked: 1 }))).json()).toEqual({ error: 'revoked' });
    expect(await (await status(await addLicense({ until: '2020-01-01' }))).json()).toEqual({ error: 'expired' });
    expect((await status('bad id!')).status).toBe(400);
    expect((await status('x', 'zz')).status).toBe(400);
    expect((await post('/v1/status', null, '{not json')).status).toBe(400);
  });
});

describe('bad input', () => {
  const ok = { licenseId: 'x', hardwareId: hw(1), machineKey: '', nonce: NONCE };
  it('400s', async () => {
    for (const bad of [{ ...ok, hardwareId: 'abcd' }, { ...ok, machineKey: 'ab' }, { ...ok, nonce: 'short' },
      { ...ok, licenseId: 'bad id!' }, { licenseId: 'x', hardwareId: hw(1), nonce: NONCE }]) {
      const r = await post('/v1/lease', bad);
      expect(r.status).toBe(400);
      expect(await r.json()).toEqual({ error: 'bad_request' });
    }
    expect((await post('/v1/lease', null, '{not json')).status).toBe(400);
    expect((await post('/v1/lease', { ...ok, pad: 'x'.repeat(3000) })).status).toBe(400);
    expect((await post('/v1/release', { licenseId: 'x', hardwareId: 'zz' })).status).toBe(400);
  });
  it('404s', async () => {
    expect((await callWorker(new Request('https://x/v1/lease'), env)).status).toBe(404);
    expect((await post('/other', ok)).status).toBe(404);
  });
});

describe('concurrency', () => {
  it('identical parallel first activations all succeed with one row', async () => {
    const id = await addLicense({ seats: 1 });
    const rs = await Promise.all([1, 2, 3, 4, 5, 6].map(() => lease(id, hw(1))));
    expect(rs.map((r) => r.status)).toEqual([200, 200, 200, 200, 200, 200]);
    const c = await env.DB.prepare('SELECT COUNT(*) AS c FROM activations WHERE license_hash = ?')
      .bind(await sha256Hex(id)).first();
    expect(c.c).toBe(1);
  });
});

describe('configured limits', () => {
  const call = (path, body, e) => callWorker(new Request('https://x' + path, { method: 'POST', body: JSON.stringify(body) }), e);
  it('MAX_RELEASES_PER_30_DAYS=0 disables releases, unset falls back to 3', async () => {
    const id = await addLicense({ seats: 1 });
    expect((await lease(id, hw(1))).status).toBe(200);
    const zero = { ...env, MAX_RELEASES_PER_30_DAYS: '0' };
    expect((await call('/v1/release', { licenseId: id, hardwareId: hw(1) }, zero)).status).toBe(429);
    const unset = { ...env };
    delete unset.MAX_RELEASES_PER_30_DAYS;
    expect((await call('/v1/release', { licenseId: id, hardwareId: hw(1) }, unset)).status).toBe(200);
  });
  it('LEASE_DAYS is read from the environment', async () => {
    const id = await addLicense({});
    const r = await call('/v1/lease', { licenseId: id, hardwareId: hw(1), machineKey: '', nonce: NONCE }, { ...env, LEASE_DAYS: '30' });
    const { payload } = await verify(env.TEST_PUBLIC_KEY_PEM, await r.text());
    expect(Date.parse(payload.validUntil + 'Z') - Date.parse(payload.issuedAt + 'Z')).toBe(30 * 86400000);
  });
});

describe('limit variables from a hand-edited config', () => {
  const call = (path, body, e) => callWorker(new Request('https://x' + path, { method: 'POST', body: JSON.stringify(body) }), e);
  const days = async (value) => {
    const id = await addLicense({});
    const r = await call('/v1/lease', { licenseId: id, hardwareId: hw(1), machineKey: '', nonce: NONCE }, { ...env, LEASE_DAYS: value });
    expect(r.status).toBe(200);
    const { payload } = await verify(env.TEST_PUBLIC_KEY_PEM, await r.text());
    return (Date.parse(payload.validUntil + 'Z') - Date.parse(payload.issuedAt + 'Z')) / 86400000;
  };
  it('LEASE_DAYS: only an integer 1-365 counts, else 14', async () => {
    expect(await days('30')).toBe(30);
    expect(await days('365')).toBe(365);
    for (const bad of ['-5', '1e9', '0', '366', '  ', '1.5', 'Infinity', 'abc']) expect(await days(bad)).toBe(14);
  });
  it('MAX_RELEASES_PER_30_DAYS: only an integer 0-100 counts, else 3', async () => {
    for (const [value, expected] of [['0', 429], ['-1', 200], ['1.5', 200], ['Infinity', 200], ['  ', 200], ['101', 200], ['1e9', 200]]) {
      const id = await addLicense({ seats: 1 });
      expect((await lease(id, hw(1))).status).toBe(200);
      const r = await call('/v1/release', { licenseId: id, hardwareId: hw(1) }, { ...env, MAX_RELEASES_PER_30_DAYS: value });
      expect(r.status, value).toBe(expected);
    }
  });
});

describe('PC list (allowed_hardware)', () => {
  const allow = async (id, ...ns) => {
    const h = await sha256Hex(id);
    for (const n of ns) await env.DB.prepare('INSERT INTO allowed_hardware VALUES (?, ?)').bind(h, hw(n)).run();
  };
  it('a license without a list behaves as before', async () => {
    const id = await addLicense({ seats: 2 });
    expect((await lease(id, hw(1))).status).toBe(200);
    expect((await lease(id, hw(2))).status).toBe(200);
    expect((await lease(id, hw(3))).status).toBe(409);
  });
  it('listed PCs activate, unlisted get no_seats / not_listed', async () => {
    const id = await addLicense({ seats: 2 });
    await allow(id, 1, 2);
    expect((await lease(id, hw(1))).status).toBe(200);
    const r = await lease(id, hw(3));
    expect(r.status).toBe(409);
    expect(await r.json()).toEqual({ error: 'no_seats', reason: 'not_listed' });
    expect((await lease(id, hw(2))).status).toBe(200);
  });
  it('a PC removed from the list can not renew', async () => {
    const id = await addLicense({ seats: 2 });
    await allow(id, 1, 2);
    expect((await lease(id, hw(1))).status).toBe(200);
    await env.DB.prepare('DELETE FROM allowed_hardware WHERE hardware_id = ?').bind(hw(1)).run();
    const r = await lease(id, hw(1)); // still has its activation row
    expect(r.status).toBe(409);
    expect((await r.json()).reason).toBe('not_listed');
  });
  it('release then reactivate a listed PC', async () => {
    const id = await addLicense({ seats: 1 });
    await allow(id, 1);
    expect((await lease(id, hw(1))).status).toBe(200);
    expect((await release(id, hw(1))).status).toBe(200);
    expect((await lease(id, hw(1))).status).toBe(200);
  });
  it('lists are per license', async () => {
    const a = await addLicense({ seats: 2 }), b = await addLicense({ seats: 2 });
    await allow(a, 1);
    expect((await lease(a, hw(2))).status).toBe(409);
    expect((await lease(b, hw(2))).status).toBe(200); // b has no list
    await allow(b, 2);
    expect((await lease(b, hw(1))).status).toBe(409);
    expect((await lease(a, hw(1))).status).toBe(200);
  });
});

describe('request log', () => {
  const rows = async () => (await env.DB.prepare('SELECT * FROM requests ORDER BY id').all()).results;
  const clear = () => env.DB.prepare('DELETE FROM requests').run();
  const status = (licenseId, hardwareId) => post('/v1/status', { licenseId, hardwareId });

  it('one row per request: every endpoint, refused ones included', async () => {
    await clear();
    const id = await addLicense({ seats: 1 });
    const h = await sha256Hex(id);
    await lease(id, hw(1));                       // ok
    await lease(id, hw(2));                       // no_seats
    await lease('nope', hw(1));                   // unknown_license
    await status(id, hw(1));                      // ok
    await release(id, hw(9));                     // not_activated
    await release(id, hw(1));                     // ok
    const rev = await addLicense({ revoked: 1 });
    await lease(rev, hw(1));                      // revoked
    await status(rev, hw(1));                     // revoked
    await lease(await addLicense({ until: '2020-01-01' }), hw(1)); // expired
    expect((await rows()).map((r) => [r.endpoint, r.result])).toEqual([
      ['lease', 'ok'], ['lease', 'no_seats'], ['lease', 'unknown_license'], ['status', 'ok'], ['release', 'not_activated'],
      ['release', 'ok'], ['lease', 'revoked'], ['status', 'revoked'], ['lease', 'expired']]);
    const r = (await rows())[0];
    expect(r).toMatchObject({ license_hash: h, hardware_id: hw(1) });
    expect(r.at).toMatch(/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d$/);
  });

  it('noLog: the row is written without the hardware id, the seat still uses it', async () => {
    await clear();
    const id = await addLicense({ seats: 1 });
    expect((await post('/v1/lease', { licenseId: id, hardwareId: hw(1), machineKey: '', nonce: NONCE, noLog: true })).status).toBe(200);
    expect((await lease(id, hw(2))).status).toBe(409);                     // the seat is bound to hw(1)
    await post('/v1/status', { licenseId: id, hardwareId: hw(1), noLog: true });
    await post('/v1/release', { licenseId: id, hardwareId: hw(1), noLog: 'yes' });   // only true counts
    expect((await rows()).map((r) => [r.endpoint, r.result, r.hardware_id])).toEqual([
      ['lease', 'ok', ''], ['lease', 'no_seats', hw(2)], ['status', 'ok', ''], ['release', 'ok', hw(1)]]);
  });

  it('not_listed, too_many_releases, bad_request (ids only if parseable), 404 paths are not logged', async () => {
    await clear();
    const id = await addLicense({ seats: 2 });
    await env.DB.prepare('INSERT INTO allowed_hardware VALUES (?, ?)').bind(await sha256Hex(id), hw(1)).run();
    await lease(id, hw(2));
    await env.DB.prepare('UPDATE licenses SET revoked = 0').run();
    await post('/v1/lease', { licenseId: id, hardwareId: hw(1) });   // missing fields
    await post('/v1/status', null, 'not json');
    await post('/v1/status', { licenseId: 'bad id!', hardwareId: hw(3) });
    await callWorker(new Request('https://x/v1/other', { method: 'POST', body: '{}' }));
    await callWorker(new Request('https://x/v1/lease', { method: 'GET' }));
    const got = await rows();
    expect(got.map((r) => r.result)).toEqual(['not_listed', 'bad_request', 'bad_request', 'bad_request']);
    expect(got[1]).toMatchObject({ license_hash: await sha256Hex(id), hardware_id: hw(1), endpoint: 'lease' });
    expect(got[2]).toMatchObject({ license_hash: '', hardware_id: '' });
    expect(got[3]).toMatchObject({ license_hash: '', hardware_id: hw(3) });
    await clear();
    const rl = await addLicense({ seats: 1 });
    for (let i = 0; i < 4; i++) { await lease(rl, hw(1)); await release(rl, hw(1)); }
    expect((await rows()).map((r) => r.result)).toContain('too_many_releases');
  });

  it('cap trims the oldest rows', async () => {
    await clear();
    const id = await addLicense();
    const capped = { ...env, LOG_MAX_ROWS: '3' };
    for (let i = 0; i < 5; i++) await callWorker(new Request('https://x/v1/status', { method: 'POST', body: JSON.stringify({ licenseId: id, hardwareId: hw(i) }) }), capped);
    const got = await rows();
    expect(got.map((r) => r.hardware_id)).toEqual([hw(2), hw(3), hw(4)]);
  });

  it('LOG_MAX_ROWS=0 writes nothing; bad values use the default', async () => {
    await clear();
    const id = await addLicense();
    const req = (e) => callWorker(new Request('https://x/v1/status', { method: 'POST', body: JSON.stringify({ licenseId: id, hardwareId: hw(1) }) }), e);
    expect((await req({ ...env, LOG_MAX_ROWS: '0' })).status).toBe(200);
    expect(await rows()).toEqual([]);
    await req({ ...env, LOG_MAX_ROWS: 'many' });
    expect((await rows()).length).toBe(1);
  });

  it('ids are never reused after the log is cleared', async () => {
    await clear();
    const id = await addLicense();
    await status(id, hw(1)); await status(id, hw(1));
    const last = (await rows()).at(-1).id;
    await clear();
    await status(id, hw(1));
    expect((await rows())[0].id).toBe(last + 1);
  });

  it('a logging failure does not change the answer', async () => {
    const id = await addLicense();
    await env.DB.prepare('DROP TABLE requests').run();
    try {
      const res = await status(id, hw(1));
      expect(res.status).toBe(200);
      expect(await res.json()).toMatchObject({ releaseLimit: 3 });
    } finally {
      await env.DB.exec(env.TEST_SCHEMA.match(/CREATE TABLE IF NOT EXISTS requests \([\s\S]*?\n\);/)[0].replace(/--.*$/gm, '').replace(/\s+/g, ' '));
    }
  });
});
