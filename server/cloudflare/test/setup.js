import { env } from 'cloudflare:test';

const stmts = env.TEST_SCHEMA.replace(/--.*$/gm, '').split(';').map((s) => s.trim()).filter(Boolean);
await env.DB.batch(stmts.map((s) => env.DB.prepare(s)));
