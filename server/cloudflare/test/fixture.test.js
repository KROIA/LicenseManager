import { it, expect } from 'vitest';
import fixture from './fixtures/interop.json';
import { verify, unwrap } from './helpers.js';

it('committed interop fixture verifies and unwraps', async () => {
  const { ok, payload } = await verify(fixture.publicKeyPem, fixture.licenseFile);
  expect(ok).toBe(true);
  expect(payload).toMatchObject({ licenseId: fixture.licenseId, hardwareId: fixture.hardwareId,
    nonce: fixture.nonce, issuedAt: fixture.issuedAt, validUntil: fixture.validUntil, name: fixture.name,
    licenseData: fixture.licenseData });
  expect(await unwrap(payload.wrappedKey, fixture.machineKey)).toBe(fixture.appKeyHex);
});
