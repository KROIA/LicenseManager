import { env, createExecutionContext, waitOnExecutionContext } from 'cloudflare:test';
import worker from '../src/index.js';
import { sha256Hex, fromHex } from '../src/lease.js';

export const b64 = (s) => Uint8Array.from(atob(s), (c) => c.charCodeAt(0));
export const hw = (n) => n.toString(16).padStart(2, '0').repeat(32);
export const MK = 'ab'.repeat(32);
export const NONCE = 'nonce_0123456789abcdef';
let n = 0;

export async function addLicense({ seats = 1, name = 'Cust', data = { k: 'v' }, from = '', until = '', revoked = 0 } = {}) {
  const id = 'lic_' + ++n + '_' + Math.random().toString(36).slice(2);
  await env.DB.prepare('INSERT INTO licenses VALUES (?,?,?,?,?,?,?,?)')
    .bind(await sha256Hex(id), name, JSON.stringify(data), seats, from, until, revoked, '2026-01-01T00:00:00').run();
  return id;
}

// the request log is written after the answer: wait for it before returning
export async function call(request, e = env) {
  const ctx = createExecutionContext();
  const res = await worker.fetch(request, e, ctx);
  await waitOnExecutionContext(ctx);
  return res;
}
export const post = (path, body, raw) =>
  call(new Request('https://x' + path, { method: 'POST', body: raw ?? JSON.stringify(body) }));
export const lease = (licenseId, hardwareId, machineKey = '', nonce = NONCE) =>
  post('/v1/lease', { licenseId, hardwareId, machineKey, nonce });
export const release = (licenseId, hardwareId) => post('/v1/release', { licenseId, hardwareId });

export async function verify(publicKeyPem, bodyText) {
  const { payload, signature } = JSON.parse(bodyText);
  const der = b64(publicKeyPem.replace(/-----[^-]+-----/g, '').replace(/\s+/g, ''));
  const key = await crypto.subtle.importKey('spki', der, { name: 'RSASSA-PKCS1-v1_5', hash: 'SHA-256' }, false, ['verify']);
  const bytes = b64(payload);
  const ok = await crypto.subtle.verify('RSASSA-PKCS1-v1_5', key, b64(signature), bytes);
  return { ok, payload: JSON.parse(new TextDecoder().decode(bytes)) };
}

export async function unwrap(wrapped, machineKeyHex) {
  const raw = b64(wrapped);
  const key = await crypto.subtle.importKey('raw', fromHex(machineKeyHex), 'AES-GCM', false, ['decrypt']);
  const pt = await crypto.subtle.decrypt({ name: 'AES-GCM', iv: raw.slice(0, 12) }, key, raw.slice(12));
  return [...new Uint8Array(pt)].map((x) => x.toString(16).padStart(2, '0')).join('');
}
