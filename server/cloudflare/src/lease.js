// Pure lease functions: Web Crypto only, no Date.now(); runs in Workers and Node.
const enc = new TextEncoder();

export const toB64 = (bytes) => {
  let s = '';
  for (const b of new Uint8Array(bytes)) s += String.fromCharCode(b);
  return btoa(s);
};
export const fromHex = (hex) => Uint8Array.from(hex.match(/../g), (h) => parseInt(h, 16));

export async function sha256Hex(text) {
  const d = await crypto.subtle.digest('SHA-256', enc.encode(text));
  return [...new Uint8Array(d)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

// '2026-01-01' -> '2026-01-01T00:00:00' ('...T23:59:59' with endOfDay: an inclusive end date); space separator -> 'T'.
export function normalizeTime(s, endOfDay = false) {
  s = s.trim().replace(' ', 'T');
  return s.length === 10 ? s + (endOfDay ? 'T23:59:59' : 'T00:00:00') : s;
}
export const isoSeconds = (date) => date.toISOString().slice(0, 19);

export async function importSigningKey(pem) {
  const b64 = pem.replace(/-----[^-]+-----/g, '').replace(/\s+/g, '');
  const der = Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));
  return crypto.subtle.importKey('pkcs8', der, { name: 'RSASSA-PKCS1-v1_5', hash: 'SHA-256' }, false, ['sign']);
}

// base64( IV(12) | ciphertext | tag(16) ); '' when no machine key / app key.
export async function wrapKey(appKeyHex, machineKeyHex) {
  if (!appKeyHex || !machineKeyHex) return '';
  const key = await crypto.subtle.importKey('raw', fromHex(machineKeyHex), 'AES-GCM', false, ['encrypt']);
  const iv = crypto.getRandomValues(new Uint8Array(12));
  const ct = new Uint8Array(await crypto.subtle.encrypt({ name: 'AES-GCM', iv }, key, fromHex(appKeyHex)));
  const out = new Uint8Array(12 + ct.length);
  out.set(iv);
  out.set(ct, 12);
  return toB64(out);
}

// lic: {name, data(object), validFrom, validUntil}; now: Date. Returns the response body text.
export async function buildLease({ signingKey, appKeyHex, lic, licenseId, hardwareId, machineKey, nonce, now, leaseDays }) {
  const leaseEnd = isoSeconds(new Date(now.getTime() + leaseDays * 86400000));
  const entEnd = lic.validUntil ? normalizeTime(lic.validUntil, true) : '';
  const payload = {
    schema: 3,
    licenseId,
    name: lic.name,
    licenseData: lic.data,
    hardwareId,
    validFrom: lic.validFrom,
    validUntil: entEnd && entEnd < leaseEnd ? entEnd : leaseEnd,
    licenseValidUntil: entEnd, // the license's own end ('' = none); informational for the app, validUntil stays the enforced bound
    issuedAt: isoSeconds(now),
    nonce,
    wrappedKey: await wrapKey(appKeyHex, machineKey),
  };
  const bytes = enc.encode(JSON.stringify(payload));
  const sig = await crypto.subtle.sign('RSASSA-PKCS1-v1_5', signingKey, bytes);
  return JSON.stringify({ payload: toB64(bytes), signature: toB64(sig), libraryInfo: { version: 'server-1' } });
}
