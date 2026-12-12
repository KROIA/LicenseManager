# Online licensing (optional)

The developer of the protected application chooses between two kinds of license:

* **Offline** — a signed license file, as described in [LicenseFile.md](LicenseFile.md).
  No network code is involved.
* **Online** — the application asks a license server for a *lease*. This page
  describes that flow.

Both end in the same `License` object and the same `License::check` result. See
[Security.md](Security.md) and [Hardening.md](Hardening.md) for the threat model.

New to this? [Getting started](GettingStarted.md) walks through the online setup
step by step. All functions and result tables: [API.md](API.md).

## Overview
* [How it works](#how-it-works)
* [Usage](#usage)
* [checkLease outcomes](#checklease-outcomes)
* [Releasing a seat](#releasing-a-seat)
* [Protocol](#protocol)
* [Example server](#example-server)
* [Practical notes](#practical-notes)
* [Limitations](#limitations)

---
## How it works
A lease is an ordinary schema-3 license, bound to this machine, with a short
validity (the example server uses 14 days). The application:

1. asks the server for a lease, sending the customer's license id;
2. caches the lease in a file;
3. asks again at the first `checkLease` of every process, and later in the same
   process after `renewAfterHours` (default 24, measured with a monotonic clock);
4. keeps working offline until the lease ends.

The server counts seats (machines per license), can revoke a license, and its
answer carries trusted time.

Why every start asks the server: if the age of the lease were judged by the
wall clock, a user who fakes the same date on every start would keep the lease
"fresh" forever, the server would never be asked, and a revoked or expired
license would keep working. With a request on every start a fresh lease brings
real server time and `check` returns `clockTampering`. Consequence: about one
request per application start (the example server's free plan allows 100,000
requests per day for the whole account).

**Machine identity.** The lease is bound to a hardware id built from the `onlineComponents` of the project's check profile (License Manager Tool, Checks page; `0` = the same components as the offline binding). Seats are counted per id. Changing the components changes every machine's id, and each machine then occupies a new seat, so the mask is fixed once online licenses exist. Leases are always time-limited and bound, whatever the time and binding settings of the offline licenses are.

A cached file is used as a lease only if it is schema 3, has the configured
`licenseId` and `hardwareId`, and a non-empty `nonce` and `validUntil`. A
received lease must also have a `validUntil`. An offline license signed with the
same key therefore cannot be dropped in as a never-expiring lease; still use
separate key pairs.

## Usage
Header: `LicenseServer.h`. `LicenseServer::checkLease()` is the one call for
applications. It loads the cached lease, refreshes it when needed and possible,
then runs `License::check`.

```c++
using namespace LicenseManager;

LicenseServer::Config cfg;
cfg.serverUrl     = "https://licenses.example.com";
cfg.licenseId     = customerLicenseKey;
cfg.publicKey     = serverPublicKey;                       // PEM of the server's signing key
cfg.hardwareId    = HardwareId::generate(components, salt);
cfg.machineKey    = HardwareId::generateMachineKey(components, salt);
cfg.leaseFilePath = appDataDir + "/lease.lic";
cfg.clockState.filePath = appDataDir + "/lease.clock";
cfg.clockState.key      = cfg.machineKey;

License lease;
LicenseServer::Result serverResult;
License::VerificationResult vr = LicenseServer::checkLease(cfg, lease, &serverResult);
if (vr != License::VerificationResult::valid)
    showMessage(LicenseServer::toString(serverResult));
else
    key = lease.deriveSecret(cfg.publicKey, cfg.machineKey, "premium-feature");
```

`Config` fields:

| Field | Meaning |
|-------|---------|
| `serverUrl` | Base URL without a trailing path. `https` required |
| `licenseId` | The customer's license key |
| `publicKey` | PEM of the key the server signs with |
| `hardwareId` | `HardwareId::generate(...)` |
| `machineKey` | `HardwareId::generateMachineKey(...)`; `""` = no wrapped key |
| `leaseFilePath` | Where the lease is cached; `""` = no cache |
| `clockState` | Rollback state (see [Hardening, layer 6](Hardening.md#6-anti-rollback-clock-check)); may be empty |
| `renewAfterHours` | Minimum hours between server requests within one running process (default 24). `<= 0` asks on every call. The first call of a process always asks |
| `timeoutMs` | Timeout per phase (resolve, connect, send, receive), default 10000, clamped to 1000..120000. The whole call is cut off after twice that value |
| `noLog` | Default `false`. When `true`, every request (lease, release, status) also carries `"noLog": true` and the server's request log leaves the hardware id out (the row is still written with time, license hash, endpoint and result). The hardware id is still sent and still used for the seat. A key sharer can set the flag too, so PC-based abuse findings cannot see those installations; refusal counts remain. Workers deployed before this option ignore it: redeploy. The generated header's `makeServerConfig`, `checkOnline`, `releaseStatus` and `releaseSeat` take a trailing `bool noLog = false` |

`LicenseServer::Result` values: `ok`, `skipped`, `unreachable`, `badResponse`,
`badRequest`, `unknownLicense`, `revoked`, `expired`, `noSeats`, `notListed`, `notActivated`,
`tooManyReleases`. `LicenseServer::toString(result)` gives a text for logging or
the UI.

Lower-level calls: `requestLease(config, lease)` (request and verify, nothing is
saved), `acceptLease(body, config, nonce, lease)` (validates an answer against
what was requested), `release(config)`.

## checkLease outcomes

| Situation | Result of `checkLease` | `serverResult` |
|-----------|------------------------|----------------|
| First call of the process, or `renewAfterHours` passed since the last successful request, server answers | `check` result of the new lease | `ok` |
| Later call, no request due | `check` result of the cached lease, no request | `skipped` |
| Server unreachable | cached lease keeps working until it expires | `unreachable` |
| License revoked or unknown | cached lease deleted, `revoked` | `revoked` / `unknownLicense` |
| Entitlement ended | `expired` | `expired` |
| No seat for this machine | cached lease deleted, `wrongMachine` | `noSeats` |
| PC not on the license's PC list | cached lease deleted, `wrongMachine` | `notListed` |

Request timing: after a successful request with a valid lease the next one is
due after `renewAfterHours`; after a failed request, or with a lease that is not
valid, after 15 minutes.

If the lease cannot be saved (`leaseFilePath` not writable) the library logs an
error. The current run still works, but the next offline start has no lease.

After every successful request the server time resets the clock state
(`AntiTamper::setTrustedTime`), so a wrongly set clock is corrected by the next
lease. Read `serverResult` for the message to show the user.

## Seats bound to PCs
A license can carry a list of 1 to 250 allowed hardware ids (the online hardware ids of the PCs, see the `o` / `om` fields of the [request code](LicenseFile.md#request-code-formats)). With a list, only these PCs get a lease, also for renewals; any other PC gets `409 no_seats` (reason `not_listed`), which `checkLease` reports as `noSeats` like a full license. A PC that is removed from the list can no longer renew; its cached lease runs until it expires. The seats of such a license equal the number of PCs.

Set the list with `node scripts/license.mjs add --allow ID,ID,..` (new license) or `allow --set ID,ID,..` / `allow --clear` (existing license), or with "Edit PCs..." in the tool. The server needs the schema with the table `allowed_hardware` and the matching Worker code: redeploy an instance that was deployed earlier (the setup applies the schema first) before you use lists. Details: [server/cloudflare/README.md](../server/cloudflare/README.md).

## Releasing a seat
`LicenseServer::release(config)` frees this machine's seat so the license can move
to another PC, and deletes the cached lease file. The example server limits
releases (3 per 30 days per license by default); beyond that the result is
`tooManyReleases`. Offering a release is optional: your application decides whether to
show a button.

`LicenseServer::release(config, &info)` also returns a `ReleaseInfo` (`left`, `limit`,
`nextReleaseAt`), and `LicenseServer::releaseStatus(config, info)` reads the same numbers
from `POST /v1/status` without releasing, so a button can show "2 of 3 left" or disable
itself with the date when the next release is possible (`nextReleaseAt`, set when
`left == 0`). A value of -1 means the server did not send it (older Worker). The generated
header has `releaseStatus(...)` and `releaseSeat(...)` wrappers in online mode.

## Protocol
Server-agnostic: any server that implements this can be used. JSON over HTTPS.

**Lease**: `POST {serverUrl}/v1/lease` with

```json
{ "licenseId": "...", "hardwareId": "...", "machineKey": "...", "nonce": "..." }
```

* `200`: a schema-3 license file whose signed payload echoes `licenseId`,
  `hardwareId` and `nonce`, and carries `issuedAt` (server time) and `validUntil`.
* Errors are `{"error": ...}`: `400 bad_request`, `404 unknown_license`,
  `403 revoked`, `403 expired`, `409 no_seats` (with `"reason": "not_listed"` when the license has a PC list the machine is not on).
* The lease payload also carries `licenseValidUntil`: the license's own end, normalized like `validUntil`
  (`""` = no end). `validUntil` stays `min(license end, lease end)`. Read it with
  `License::getLicenseValidUntil()` to show the customer when the license itself ends; `check()` ignores it.
  Leases from older servers lack the field (getter returns `""`).

**Release**: `POST {serverUrl}/v1/release` with `{licenseId, hardwareId}`.

* `200 {"released":true,"releasesLeft":2,"releaseLimit":3}`, `404 unknown_license`,
  `404 not_activated`, `429 too_many_releases` (body also has `releasesLeft` and
  `releaseLimit`). When `releasesLeft` is 0 the reply adds `nextReleaseAt` (UTC time
  the oldest release in the rolling 30 days expires; absent if releases are disabled).

**Status**: `POST {serverUrl}/v1/status` with `{licenseId, hardwareId}`. Read-only,
no activation needed.

* `200 {"releasesLeft":0,"releaseLimit":3,"nextReleaseAt":"..."}` (`nextReleaseAt`
  only when `releasesLeft` is 0), `403 revoked`, `403 expired`, `404 unknown_license`,
  `400 bad_request`.

The client only accepts a lease whose signature verifies with the configured
public key and whose nonce, license id and hardware id match the request.

## Example server
`server/cloudflare/` is a Cloudflare Worker (free plan, D1 database). See
[server/cloudflare/README.md](../server/cloudflare/README.md) for deployment and
administration. It is an example implementation, not a dependency. A working
client is in `examples/OnlineExample/main.cpp`. On a deployed server the example
passes once per test license (its fake second machine keeps the single seat); add a
new test license with `node scripts/license.mjs add ...` for another run.

One server instance per application:
* Double-click `server/cloudflare/setup-cloudflare.bat`. It asks for the
  application name, shows a plan and asks for confirmation, then creates the Worker
  `<your-app>`, the database `<your-app>-db` and the key folder
  `%USERPROFILE%\LicenseManagerKeys\<your-app>` (private key, public key,
  application key; never overwritten on a re-run), uploads the secrets and
  deploys. Each instance is a separate entry in the Cloudflare dashboard.
* Double-click `server/cloudflare/delete-cloudflare.bat`. It lists the local
  instances, asks for the application name and removes the Worker and its database
  after you type the name again.
* Unattended use: `node scripts/setup.mjs --name <your-app>` (run in
  `server/cloudflare/`; the .bat files take no options).
* Licenses: `node scripts/license.mjs <add|revoke|unrevoke|list> --instance <your-app>`.
* Into the application: the server URL goes to `Config::serverUrl`, the content
  of `public-key.pem` to `Config::publicKey`.
* Free-plan limits for several instances in one account: 10 D1 databases (so at
  most 10 instances), 100 Workers, 500 MB per database, 100,000 requests per day
  for the account as a whole.

The Worker was deployed and verified end to end (HTTPS, seats, release, revocation) on a test instance.

## Custom domain and moving the license server

The server URL is compiled into the application (`LicenseServer::Config::serverUrl`, usually through the generated `LicenseConfig.h`). A `*.workers.dev` address belongs to one Worker, so a server that moves to another instance or account gets a new address, and every shipped build would have to be replaced. Serve the Worker on your own domain from day one instead: the application only knows `https://license.example.com`, and you decide which Worker answers there.

Add a custom domain to the Worker in the Cloudflare dashboard (the domain's DNS must be on Cloudflare):

1. Dashboard > Workers & Pages > select your instance (the Worker named like your application).
2. Settings > Domains & Routes > Add > Custom Domain.
3. Enter a host name such as `license.example.com` and confirm. Cloudflare creates the DNS record and the certificate. (Alternative: Add > Route with a pattern like `license.example.com/*` on a zone that already has a proxied DNS record.)
4. Put `https://license.example.com` into the project's server URL (Tool: project settings / Server page) and generate the code again before you ship.

The `workers.dev` address keeps working in parallel; you can switch it off in the same settings page.

**Moving the license server** (new instance name, new Cloudflare account, or a rebuilt server) keeps all seat data:

1. Back up the old instance: Server page > "Download server backup..." (or `node scripts/backup.mjs export`). The file is encrypted with the project password. Take a fresh backup right before the move.
2. Deploy the new instance from the same project (Server page > "Set up / Deploy again", with the instance name changed if needed). Same project means the same signing key and application key, so licenses and leases already issued stay valid.
3. Restore the backup into the new instance: "Restore server backup...". It only writes into an empty database unless you explicitly confirm "Replace".
4. Move the custom domain: remove it from the old Worker (Settings > Domains & Routes) and add it to the new one. Applications then reach the new server without a new build.
5. Delete the old instance.

Without a custom domain the move works as well, but every application must be rebuilt with the new URL; customers cannot renew leases until they have it. Seats taken after the backup are not in it; those machines take a seat again with their next lease request. Known limit: if the tool or the computer crashes during a backup or restore, the plain SQL may stay in the tool's temporary folder; delete it by hand. Details of the scripts: `server/cloudflare/README.md`.

## Practical notes
* `https` is required. Plain `http` is accepted only for `localhost` /
  `127.0.0.1`, for local testing.
* The call blocks while the server is contacted (at most twice `timeoutMs`).
  Call `checkLease` at startup, from a worker thread if the UI must not block,
  and again periodically while the application runs, for example hourly.
  Repeated calls are cheap (`skipped`), and they catch a system clock that was
  set back only for the moment of starting.
* The HTTP transport exists on Windows only; elsewhere the server counts as
  unreachable.
* Sent to the server: license id, hardware id (a salted hash), machine key, a
  random nonce (and `noLog` if set). Nothing else.
* The hardware id is a salted SHA-256 hash, still pseudonymous personal data, and the server's request log stores it unless `noLog` is set. Mention it in your application's privacy notice. This is not legal advice.
* Use a different key pair for the server than for offline licenses.

## Limitations
* Blocking the server alone makes the lease run out. A user who blocks the
  server **and** sets the real system clock back before every start can stretch a
  lease, because no trusted time reaches the application. Periodic checks while
  running, the clock state and the file-time witness
  ([Hardening, layer 6](Hardening.md#6-anti-rollback-clock-check)) narrow this
  but do not close it.
* A released machine that is kept offline keeps working until its lease ends.
* The server does nothing against a patched binary; see
  [Hardening.md](Hardening.md).
