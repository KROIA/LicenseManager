import { readFileSync } from 'node:fs';
import { generateKeyPairSync } from 'node:crypto';
import { cloudflareTest } from '@cloudflare/vitest-plugin';
import { defineConfig } from 'vitest/config';

// Throwaway test key pair, generated in memory on every run.
const { publicKey, privateKey } = generateKeyPairSync('rsa', { modulusLength: 2048 });

export default defineConfig({
  plugins: [
    cloudflareTest({
      wrangler: { configPath: './wrangler.toml' },
      miniflare: {
        bindings: {
          SIGNING_KEY_PEM: privateKey.export({ type: 'pkcs8', format: 'pem' }),
          TEST_PUBLIC_KEY_PEM: publicKey.export({ type: 'spki', format: 'pem' }),
          TEST_APP_KEY_HEX: 'd4'.repeat(32),
          TEST_SCHEMA: readFileSync(new URL('./schema.sql', import.meta.url), 'utf8'),
        },
      },
    }),
  ],
  test: { setupFiles: ['./test/setup.js'] },
});
