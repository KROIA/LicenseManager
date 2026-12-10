import { env } from 'cloudflare:test';
import worker from '../src/index.js';
import { describe, it, expect } from 'vitest';
import { sha256Hex } from '../src/lease.js';
import { addLicense, lease, release, post, verify, unwrap, hw, MK, NONCE } from './helpers.js';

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
    expect(r2.payload.validUntil).toBe(date + 'T00:00:00');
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
    const r = await worker.fetch(new Request('https://x/v1/lease', { method: 'POST',
      body: JSON.stringify({ licenseId: id, hardwareId: hw(1), machineKey: MK, nonce: NONCE }) }), withAppKey);
    const { payload } = await verify(env.TEST_PUBLIC_KEY_PEM, await r.text());
    expect(await unwrap(payload.wrappedKey, MK)).toBe(env.TEST_APP_KEY_HEX);
    const r2 = await worker.fetch(new Request('https://x/v1/lease', { method: 'POST',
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
      expect(await r.json()).toEqual({ released: true });
    }
    expect((await lease(id, hw(4))).status).toBe(200);
    const r = await release(id, hw(4));
    expect(r.status).toBe(429);
    expect(await r.json()).toEqual({ error: 'too_many_releases' });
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
    expect((await worker.fetch(new Request('https://x/v1/lease'), env)).status).toBe(404);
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
  const call = (path, body, e) => worker.fetch(new Request('https://x' + path, { method: 'POST', body: JSON.stringify(body) }), e);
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
  const call = (path, body, e) => worker.fetch(new Request('https://x' + path, { method: 'POST', body: JSON.stringify(body) }), e);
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
