// node --test: normalizeTime (npm run test:setup)
import test from 'node:test';
import assert from 'node:assert/strict';
import { normalizeTime } from '../src/lease.js';

test('normalizeTime: date-only start is 00:00:00, date-only end is inclusive (23:59:59)', () => {
  assert.equal(normalizeTime('2026-12-31'), '2026-12-31T00:00:00');
  assert.equal(normalizeTime('2026-12-31', true), '2026-12-31T23:59:59');
  assert.equal(normalizeTime(' 2026-12-31 ', true), '2026-12-31T23:59:59');
  assert.equal(normalizeTime('2026-12-31 10:00:00', true), '2026-12-31T10:00:00');
  assert.equal(normalizeTime('2026-12-31T10:00:00'), '2026-12-31T10:00:00');
});
