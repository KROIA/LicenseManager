# License server (Cloudflare Worker)

Issues short-lived signed **leases** for the LicenseManager library. A client calls the server while online, gets a fresh license file bound to its machine, and keeps working offline until the lease ends. The server counts seats (activations per license). Plain JS, no runtime dependencies, Cloudflare free plan.

## Local test

```
npm install
npm test
```

Runs the real handler against a local D1 (`@cloudflare/vitest-plugin`; test keys are generated in memory). `npm run fixture` regenerates `test/fixtures/interop.json` (throwaway key, private key discarded).

## Deploy: one instance per application

Each application gets its own **instance**: Worker `NAME` (own entry under Workers & Pages in the dashboard, own metrics, logs and secrets), D1 database `NAME-db`, keys in `%USERPROFILE%\LicenseManagerKeys\NAME`, and a generated config `instances/NAME/wrangler.toml` (account specific, gitignored). Instances share nothing. The base `wrangler.toml` (placeholder id) is only for tests and the local dev server.

Double-click `setup-cloudflare.bat`. It asks for the application name (normalized, e.g. `My App` becomes `my-app`; default `licensemanager-test`), shows the plan (Worker, database, keys folder, account) and asks `Continue? [Y/n]`. The batch files take no parameters. Advanced / unattended use runs the Node script directly: `node scripts/setup.mjs --name my-app --yes --test-license`. Options: `--name NAME` (lowercase letters, digits, dashes; asked if missing, default `licensemanager-test`), `--keys-dir PATH` (must be outside the repository), `--yes` (skip the Continue question), `--no-app-key`, `--test-license` / `--no-test-license`, `--dry-run` (prints every step, changes nothing), `--help`.

Steps: login (browser) -> create the D1 database and the instance config -> apply `schema.sql` -> create keys (existing key files are never overwritten or regenerated; a new signing key would invalidate every shipped application) -> upload secrets `SIGNING_KEY_PEM` / `APP_KEY_HEX` -> deploy -> optional test license -> summary with the URL. Re-running with the same name updates that instance; another name creates another one.

Keys folder: `private-key.pem` (signing key, never share), `public-key.pem` (embedded in the application), `app-key.txt` (application key), `online-example-info.json` (for `examples/OnlineExample`, if a test license was made; the example passes once per test license on a deployed server, add another with `node scripts/license.mjs add ...` for a new run). Back it up; never put it in a repository. Safety: if the Worker already holds a signing secret and the keys folder is missing or incomplete (no `private-key.pem`, or no `app-key.txt` without `--no-app-key`), setup refuses with `bad_argument` instead of generating new keys (they would lock out every shipped application); nothing is changed. Restore the folder or use `--keys-env` with the project's keys. In `--json` mode `wrangler login` writes its output (the login URL) to stderr while it waits.

Manage licenses of an instance: `node scripts/license.mjs <command> --instance NAME ...` (always the remote DB; `node scripts/license.mjs` prints the usage). A license is addressed with `--id <licenseId>` or `--hash <64 hex>`.

| Command | Options |
|---|---|
| `add` | `[--seats N \| --allow ID,ID,..] [--from D] [--until D] [--data JSON] [--name TEXT]`; `--hash H` restores a license from a local record |
| `list`, `snapshot`, `activations --hash H` | licenses with seats in use / plus all activations and releases / those of one license |
| `revoke`, `unrevoke` | |
| `seats --seats N`, `validity [--from D] [--until D]` | empty value = open |
| `data` | `--merge JSON` and/or `--remove key[,key]`, on one license or `--all` (property keys `^[a-z][a-z0-9_.]{0,39}$`, string values) |
| `allow` | `(--set ID,ID,.. \| --clear)`: PC list of a license (see below) |
| `free` | `--hardware HWID` or `--all`: frees seats, not counted as releases |
| `delete` | the license with its activations and releases |

PC list (`allow`): a license may carry a list of 1-250 hardware ids (64 lowercase hex, no duplicates). With a list, only these PCs get a lease (also renewals); any other PC gets 409 `{"error":"no_seats","reason":"not_listed"}`. A license without a list behaves as before. `allow --set a,b,c` replaces the list in one command, frees the activations of PCs that are not listed (`{ok, allowed, freed}`) and sets the seats to the number of ids; `allow --clear` removes the list (seats unchanged). `add --allow a,b,c` creates the license with its list in one command (the seats are the number of ids; `--seats` together with `--allow` is `bad_argument`). `snapshot` also returns the lists (`allowed: [{hash, hardwareId}]`); `delete` and the restore form of `add --hash` remove a license's list. The list is stored in the table `allowed_hardware` (4 tables now: licenses, activations, allowed_hardware, releases; backup and restore include it, a backup made before this table existed still imports). The commands create the table on demand, but the Worker queries it on every lease: **an instance deployed earlier must be redeployed (re-run `setup-cloudflare.bat` with the same name, which applies `schema.sql` and deploys the new code) before lists are used.** 250 ids make a command line of about 16,300 characters (about 18,600 for wrangler), well below the Windows limit of 32,000.

`--json` makes a command print exactly one JSON document on stdout (`{"ok":true,...}` or `{"ok":false,"error":"not_logged_in|unknown_instance|not_found|bad_argument|wrangler_failed","message":"..."}`, exit 0/1; wrangler output goes to stderr). The license id is a product key: 25 characters from `23456789ABCDEFGHJKLMNPQRSTUVWXYZ` (no `0`, `O`, `1`, `I`), printed without dashes plus a grouped line `XXXXX-XXXXX-XXXXX-XXXXX-XXXXX` for typing. `--id` accepts the grouped form (dashes and spaces removed, upper-cased); older ids of other forms are used unchanged. An unknown license is `not_found` for every command that addresses one. Without `--json` the single-license commands print `changed: N` / `freed: N` / `deleted: N` or `error: license not found` (exit 1). If `add` fails after wrangler was started, the failure document (and the human message) carries `id` and `hash`, because the license may have been created. `add --hash H` removes leftover activations/releases of that hash first. Dates are checked as calendar dates (1970..9999) and `--from` must not be after `--until`; `--data` / `--merge` allow at most 64 properties. Limits: `snapshot` returns one JSON value per table (D1's 2 MB value limit is unverified remotely; upgrade path: paginate); `--merge` travels on the command line (Windows ~32k characters). This is the interface of the License Management Tool (`examples/LicenseManagerTool`). `npm run test:setup` runs every command against a local D1.

Double-click `revoke-test-license.bat` to list an instance's licenses and revoke its test license (id from the keys folder's `online-example-info.json`); it prints how to undo it.

### Delete an instance

Double-click `delete-cloudflare.bat` (it lists the local instances and asks for the name; advanced: `node scripts/setup.mjs --delete --name NAME`). It deletes Worker `NAME` and database `NAME-db` including all licenses and activations, and the local `instances/NAME`. You must type the name to confirm (`--yes` skips that; `--dry-run` only prints). Things that are already gone are skipped. The keys folder is kept; remove it by hand when the instance is gone for good. Commands used: `wrangler delete NAME --force`, `wrangler d1 delete NAME-db --skip-confirmation`.

### Using this for your own application

1. Copy this `server/cloudflare` folder (or use it in place); the scripts depend on nothing else, and the account is whatever `wrangler login` selects.
2. Double-click `setup-cloudflare.bat` and enter `<your-app>` (or `node scripts/setup.mjs --name <your-app>`). You get Worker `<your-app>`, database `<your-app>-db`, a key set in `%USERPROFILE%\LicenseManagerKeys\<your-app>` and the server URL. The summary tells you what to put into your application: the URL into `LicenseServer::Config::serverUrl`, `public-key.pem` into `Config::publicKey` (embedded with `EncryptedConstant::encrypt_string`); `app-key.txt` stays with you. Details: `documentation/OnlineLicensing.md` in the repository root.
3. Licenses: `node scripts/license.mjs add|revoke|unrevoke|list --instance <your-app> ...`. If `instances/<your-app>/wrangler.toml` is missing (fresh copy), it is recreated from the account; if the database does not exist you are told to run setup.
4. Remove everything again: double-click `delete-cloudflare.bat`.

Free-plan limits that matter with several instances in one account (Cloudflare limits pages, checked 2026-12-10): 10 D1 databases per account (so at most 10 instances), 100 Workers per account, 500 MB per database, and the 100,000 requests/day limit applies to the account as a whole, not to each Worker.

### Manual fallback (what the script does, for the default config)

1. `npx wrangler login`
2. `npx wrangler d1 create license-db` - paste the printed `database_id` into `wrangler.toml` (`[[d1_databases]]`).
3. `npx wrangler d1 execute license-db --remote --file schema.sql`
4. `npx wrangler secret put SIGNING_KEY_PEM` - RSA-2048 private key, PKCS#8 PEM (`-----BEGIN PRIVATE KEY-----`), e.g. from `openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048`. The matching public key goes into the client library.
5. Optional: `npx wrangler secret put APP_KEY_HEX` - 64 hex chars (32-byte application key). Unset means `wrappedKey` is `""`.
6. `npx wrangler deploy`

`LEASE_DAYS` (14), `MAX_RELEASES_PER_30_DAYS` (3) and `LOG_MAX_ROWS` (100000, see "Request log") are in `wrangler.toml` `[vars]`. `setup.mjs` sets them with `--lease-days`, `--max-releases` and `--log-max-rows`.

## Moving the license server

Backup and restore of the license data (licenses, activations, PC lists, seat releases; not the keys and not the request log): `node scripts/backup.mjs export --instance NAME --out FILE.sql [--json]` (read only; `wrangler d1 export --remote --no-schema`) and `node scripts/backup.mjs import --instance NAME --in FILE.sql [--replace] [--json]`. The dump holds data only; an import applies `schema.sql` (`IF NOT EXISTS`) first, so it also fills a fresh database. Before anything is changed the whole dump is parsed with a strict grammar: every statement must be exactly `PRAGMA defer_foreign_keys=TRUE;` or `INSERT INTO "table" ("col",...) VALUES(literal,...);` with the known tables and exactly their columns, and literals only of the forms wrangler writes (quoted text, numbers, `NULL`, `X'..'`, `replace(...,'\n',char(10))`). Comments, other statements, other quoting or a truncated file are refused (`bad_argument`; `schema_mismatch` for tables or columns). An import into a database that holds data is refused (`not_empty`, the counts are in the message) unless `--replace` is given; an unreadable row count is an error (`wrangler_failed`), never "empty". With `--replace` the tables are cleared and refilled by one `d1 execute --file`; atomicity of that remote import is not verified, so a failed import can leave the target partly cleared. The License Manager Tool therefore saves an encrypted safety backup of the target first (`<target>-before-restore-<date-time>.lmserverbackup`, next to the chosen backup file); restoring that file is the recovery. The plain SQL contains the license hashes and hardware ids: keep it private and delete it. The License Manager Tool does this through "Download server backup..." and "Restore server backup..." on its Server page and keeps the file encrypted with the project password (`.lmserverbackup`). Tests use a local database: `--db NAME --local-dir DIR` (`test/backup.nodetest.mjs`).

To move a server to another instance (new name or new Cloudflare account):

1. Back up the old instance (Tool: Server page, "Download server backup...").
2. Deploy the new instance from the same project (same signing key and application key, so issued licenses and leases stay valid). It is empty.
3. Restore the backup into the new instance (Tool: "Restore server backup..."). Check the licenses and seats in the online view.
4. Re-point your custom domain or route from the old Worker to the new one (see below). Applications keep working without a new build.
5. Delete the old instance (`delete-cloudflare.bat`) once nothing uses it any more.

Seats taken between the backup and the switch are not in the backup; those machines take a seat again with their next lease request. The URL is compiled into the application (`LicenseConfig.h`), so serve the Worker on your own domain from the start: see "Custom domain" in `documentation/OnlineLicensing.md`.

## Local end-to-end server

`npm run dev:server` starts the Worker on http://127.0.0.1:8787 with a fresh local D1 (`.wrangler/dev-state`, recreated on every start), a new in-memory RSA key pair and app key, and one demo license with 1 seat. It writes `.wrangler/dev-info.json` (`url`, `publicKeyPem`, `licenseId`, `appKeyHex`; gitignored, no private key) and runs until stopped: Ctrl+C, SIGTERM, or type/pipe the line `stop` on its stdin (for parents that cannot send Ctrl+C on Windows). Both stop `workerd` too. Each start uses a new `.wrangler/dev-state-*` directory; old ones are deleted best-effort. Set `DEV_PORT` to use another port; it refuses to start if the port already answers. Intended for testing the C++ client.

## Manage licenses

For the default local DB, apply the schema once first: `npx wrangler d1 execute license-db --local --file schema.sql` (state lands in `.wrangler/`). Without `--instance`: add `--remote` for a deployed DB (default is the local one), `--db NAME` if not `license-db`.

```
node scripts/license.mjs add --seats 2 --name "C-1042" --from 2026-01-01 --until 2027-01-01 --data '{"edition":"pro"}'
node scripts/license.mjs revoke --id <licenseId>
node scripts/license.mjs unrevoke --id <licenseId>
node scripts/license.mjs list
```

`add` prints the license id once. It is the customer's license key; only its SHA-256 hash is stored, so it cannot be recovered.

## API

All bodies are JSON, max 2 KB. Errors are `{"error":"<code>"}`.

`POST /v1/lease` `{licenseId, hardwareId, machineKey, nonce}` (activate or renew, idempotent)
- `licenseId` `[A-Za-z0-9_-]{1,128}`, `hardwareId` 64 lowercase hex, `machineKey` `""` or 64 lowercase hex, `nonce` `[A-Za-z0-9_-]{16,64}`
- 200 `{payload, signature, libraryInfo}` (payload and signature base64; signature is RSASSA-PKCS1-v1_5/SHA-256 over the decoded payload bytes)
- 400 `bad_request`, 403 `revoked` / `expired`, 404 `unknown_license`, 409 `no_seats`, 500 `server_error`

`POST /v1/release` `{licenseId, hardwareId}` (free a seat)
- 200 `{"released":true,"releasesLeft":2,"releaseLimit":3}`
- 400 `bad_request`, 404 `unknown_license` / `not_activated`, 429 `too_many_releases` (limit per license per 30 days; the body also carries `releasesLeft` (0) and `releaseLimit`)
- `releasesLeft` counts after this release, `releaseLimit` is `MAX_RELEASES_PER_30_DAYS`. When `releasesLeft` is 0 the reply adds `nextReleaseAt` (UTC, when the oldest release in the rolling 30 days leaves the window; absent if releases are disabled with limit 0).

`POST /v1/status` `{licenseId, hardwareId}` (read-only: how many releases are left)
- 200 `{"releasesLeft":0,"releaseLimit":3,"nextReleaseAt":"2026-12-30T10:00:00"}` (`nextReleaseAt` only when `releasesLeft` is 0)
- 400 `bad_request`, 403 `revoked` / `expired`, 404 `unknown_license`
- Same input rules as release. The machine needs no activation: the reply only reveals a count for its own license. Writes nothing but the request log row.

Anything else: 404 `not_found`.

Lease `validUntil` = the earlier of the entitlement end and now + `LEASE_DAYS`. Times are UTC `YYYY-MM-DDTHH:MM:SS`. A date-only entitlement end (`valid_until`) is inclusive: it means `T23:59:59` of that day, a date-only start `T00:00:00`.

## Request log

Abuse checks (a shared key, seats hopping between PCs): the Worker writes one row per request to `/v1/lease`, `/v1/release` and `/v1/status` into the table `requests` (`id`, `at` UTC, `license_hash`, `hardware_id`, `endpoint` lease / release / status, `result`). Refused requests are logged too; `result` is `ok` or the error code (`unknown_license`, `revoked`, `expired`, `not_listed`, `no_seats`, `too_many_releases`, `not_activated`, `bad_request`, `server_error`). For `bad_request` the hash and hardware id are stored only if they could be read. Requests to unknown paths are not logged. `id` is AUTOINCREMENT and never reused, so a gap in the ids shows rows that were trimmed. A logging failure never changes the answer.

- Privacy: **no IP address and no country** are stored. The hardware ids are pseudonymous identifiers (hashes of machine properties), the license id is stored only as its SHA-256 hash. The log is not part of the backup.
- Opt-out: a request body with `"noLog": true` (library: `LicenseServer::Config::noLog`) still writes its row (time, license hash, endpoint, result) but with an empty `hardware_id`. The hardware id is still used for the seat. A key sharer can set the flag too, so PC-based abuse findings cannot see those installations; refusal counts remain. Workers deployed before this change ignore the field and keep logging: redeploy. The server-wide off switch is `LOG_MAX_ROWS=0`. The hardware id is a salted SHA-256 hash, still pseudonymous personal data: mention it in the application's privacy notice (not legal advice).
- Size: `LOG_MAX_ROWS` (default 100000, 0 = log off, max 2000000; about 200 bytes per row, 100000 rows are about 20 MB). After each insert the Worker deletes the rows with `id <= MAX(id) - LOG_MAX_ROWS`, so the table never holds more than that many ids.
- Free plan: D1 allows 100,000 row writes/day. A first lease now costs 2 writes (activation + log row), a renewal 2, every other request 1, and once the log is at its cap each request adds 1 trim delete. Every logged row is 1 insert and eventually 1 delete (trim or `log-clear`; deletes count as writes), and refused requests and `/v1/status` write too, so budget about 2 writes per request. Set `LOG_MAX_ROWS=0` if you need every write.
- Commands (`scripts/license.mjs`, `--json` like all commands): `log-fetch [--after ID] [--limit N]` returns `{"ok":true,"rows":[{"id","at","hash","hardwareId","endpoint","result"}],"maxId","minId"}` with the rows of `id > after` ordered by id (limit default 5000, max 20000; `maxId` / `minId` are the highest and lowest id in the table, 0 if empty). `log-clear --upto ID` deletes `id <= ID`, oldest first, at most 20000 rows per call, and returns `{"ok":true,"deleted":N,"remaining":M}` (`remaining` = rows with `id <= ID` still there). Clears are bounded so one sync cannot burn the daily write quota; what is left is removed by the next sync's clear or trimmed by the cap. Download loop: fetch, save, `log-clear --upto <last fetched id>` (repeat while `remaining` > 0), repeat until `rows` is empty. Both commands create the table on demand.
- An instance deployed earlier must be redeployed (re-run `setup-cloudflare.bat` with the same name: it applies `schema.sql` and deploys the new Worker) for the Worker to write the log. Until then the Worker keeps working and logs nothing.

## Free-plan limits

100,000 requests/day, 10 ms CPU per request, D1 100,000 row writes/day (each lease writes one row). When exceeded, the server answers with errors or refuses; clients keep working on their current lease and retry later.

## What is stored

Per license: SHA-256 hash of the id, `name`, `data`, seats, dates, revoked flag, optionally the list of allowed hardware ids. Per activation: hardware id and timestamps. Per release: timestamp. `name` is your choice; a customer number is recommended over personal data. Request bodies, license ids and machine keys are never logged.

## Watch CPU time

`npx wrangler tail` streams live requests; CPU time and outcome are in the Cloudflare dashboard (Workers > license-server > Metrics).
