// Generates test/fixtures/interop.json with a throwaway key pair (private key is discarded).
import { generateKeyPairSync } from 'node:crypto';
import { writeFileSync } from 'node:fs';
import { buildLease, importSigningKey } from '../src/lease.js';

const { publicKey, privateKey } = generateKeyPairSync('rsa', { modulusLength: 2048 });
const f = {
  licenseId: 'FixtureLicense_0123456789abcdef',
  hardwareId: 'a1'.repeat(32),
  machineKey: 'b2'.repeat(32),
  appKeyHex: 'c3'.repeat(32),
  nonce: 'fixtureNonce_0123456789',
  issuedAt: '2026-01-01T00:00:00',
  validUntil: '2026-01-15T00:00:00',
  nowIso: '2026-01-02T00:00:00',
  name: 'Fixture Customer',
  licenseData: { edition: 'pro', umlaut: 'Grüße' },
};
const licenseFile = await buildLease({
  signingKey: await importSigningKey(privateKey.export({ type: 'pkcs8', format: 'pem' })),
  appKeyHex: f.appKeyHex,
  lic: { name: f.name, data: f.licenseData, validFrom: '', validUntil: '' },
  licenseId: f.licenseId, hardwareId: f.hardwareId, machineKey: f.machineKey, nonce: f.nonce,
  now: new Date(f.issuedAt + 'Z'), leaseDays: 14,
});
writeFileSync(new URL('../test/fixtures/interop.json', import.meta.url),
  JSON.stringify({ publicKeyPem: publicKey.export({ type: 'spki', format: 'pem' }), ...f, licenseFile }, null, 2) + '\n');
