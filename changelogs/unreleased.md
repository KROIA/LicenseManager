# Unreleased

## API

| Tag | Change |
|---:|---|
| ![feature] | <details><summary>Server request log for abuse checks (LM-62)</summary><br>New table `requests` (id, time, license hash, hardware id, endpoint, result; no IP, no country). One row per lease/release/status request, refused ones included, written via `ctx.waitUntil` so a license answer is never delayed or changed.<br><ul><li>Row cap `LOG_MAX_ROWS` (default 100000, 0 = off, max 2000000) trims the oldest rows.</li><li>`license.mjs log-fetch [--after ID] [--limit N]`, `log-clear --upto ID` (at most 20000 rows per call).</li><li>`setup.mjs --log-max-rows`. Backups exclude the log.</li><li>Needs a Worker redeploy to start logging.</li></ul></details> |
| ![feature] | <details><summary>Per-installation opt-out of hardware id logging (LM-64)</summary><br>`LicenseServer::Config::noLog` (default false): lease/release/status requests carry `"noLog": true`. The hardware id is still sent and used for the seat; the Worker writes the request log row with an empty hardware id. Older Workers ignore the field (redeploy needed). Generated `makeServerConfig`/`checkOnline`/`releaseStatus`/`releaseSeat` take a trailing `bool noLog = false`.</details> |

## UI / UX

| Tag | Change |
|---:|---|
| ![feature] | <details><summary>Request log page and local log archive in the tool (LM-62)</summary><br>"Request log size" in the server settings dialog. On opening an online project the tool downloads the log, stores it encrypted next to the project (`<project>.lmlog`, archive `<project>.<n>.lmlog` every 200000 rows, read-back verified) and clears it on the server once per sync. Detects rows lost to the cap and server log resets; lock file against two windows; log files re-sealed on password change / key upgrade. New "Request log" page with filters and per-license summary (distinct PCs, no_seats/not_listed counts).</details> |
| ![feature] | <details><summary>Log analysis page in the tool (LM-63)</summary><br>New "Log analysis" page, shown when request logging is on or log data exists. Charts are drawn with QPainter (no QtCharts).<br><ul><li>Requests per day/week (ok vs refused) with hover; per-license table (requests, ok/refused, per day, PCs vs seats, last request, sparkline); PC usage chart per license.</li><li>Automatic abuse findings (Warning/Suspicion) over at least the last 30 days: more PCs than seats, refused PCs without a seat, seat hopping, overlapping use, request flood per PC, revoked/expired still trying, key guessing per PC, unknown-license and bad-request bursts per day.</li><li>Unknown license hashes are folded into one entry (500k rows of random keys analyse in about 0.15 s / 18 MB).</li></ul></details> |
| ![improvement] | Log analysis page: new Refresh button. Downloads the request log from the server again and re-analyses; offline projects, missing tools or another window downloading only re-analyse the stored log. Disabled while the download runs; the status line shows the log download status. |
| ![improvement] | Request log page shows "(not logged)" for rows without a hardware id; Log analysis counts them in the status counts (LM-64). |

## Documentation

| Tag | Change |
|---:|---|
| ![improvement] | README restructured: library overview, License Management Tool section with screenshot, workflow, hello world, documentation links. FetchContent tag in README and GettingStarted updated to v2.2.0. |
| ![improvement] | Cloudflare README: write cost of the request log on the D1 free plan. |

## Internal

| Tag | Change |
|---:|---|
| ![improvement] | Tests for the request log: server vitest 30/30, node tests 59/59, C++ ExampleTest 90 and LicenseProjectTest 176 pass. |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
