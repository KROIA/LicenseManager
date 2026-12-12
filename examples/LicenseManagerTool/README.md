# License Manager Tool

Vendor-side tool of the LicenseManager library: keys, licenses and, optionally, the online license server of one application. Everything lives in one password-encrypted project file (`.lmproj`).
## Start

Build with `build.bat` and run `build/<Config>/LicenseManagerTool.exe`.

* Start page: new project, open project, recent projects, import of an old generator project folder and of a keys folder written by the old `setup-cloudflare.bat`. An import shows its notes and the plain-text files to delete by hand (the tool deletes nothing), then asks for the new project file and password.
* Project menu (`Ctrl+N` new, `Ctrl+O` open, `Ctrl+S` save, `Ctrl+L` lock), change password, export backup. There is no password recovery.
* Main window: the pages Overview, Customers, Licenses, Properties and templates, Checks, Server (online projects only), Code, Diagnostics.
  * Overview: counts, items that need attention, server summary, expiry list with "Extend…", backup reminder (last backup older than 30 days and the project changed since).
  * Customers: add, edit, delete, search.
  * Licenses: offline (issue, re-issue, assign, delete, save and check license files, developer license for this PC) and online (read from the server with "Refresh from server", rows shown as linked / server only / local only; block, seats, validity, properties for one or all licenses, free seats, delete with typed confirmation, restore, assign). Copy product key and delivery text. Every change is written to the license's history.
  * Checks: which opt-in checks the licenses use (time range, hardware binding and components, clock check, TPM key, online identity). With nothing selected the library only verifies the signature. The issuing follows the settings, and the Code page generates only the functions they need. Components and salt are locked once a bound offline license exists.
  * Server: Cloudflare status, log in, set up / deploy again with the project's keys, lease days, release limit and request log size, delete the server, connection test. Set up never replaces the keys of an instance that already exists without warning.
  * Request log: the server's request log (lease, release, status, refused ones included, no IP), downloaded when the project opens, stored encrypted next to the project (`<project>.lmlog`) and cleared on the server; filters and a summary per license. The size is set on the Server page (0 = off). Rows from installations that set `noLog` show "(not logged)" instead of a hardware id; the generated `makeServerConfig`, `checkOnline`, `releaseStatus` and `releaseSeat` take a trailing `bool noLog = false` for that.
  * Log analysis (shown while the server logs, or when stored log data exists): range 7 days to all (ending at the newest stored request) and a license filter (the detectors always look at least 30 days back; every license hash the project and server do not know is one "unknown licenses" entry); requests per day (weeks above 180 days) with ok and refused; a table per license (requests, distinct PCs, seats, per-day sparkline); a Gantt-style PC usage chart of the selected license (filled: lease day, light: seat held by a lease, red: refused). Findings are listed on top, `Suspicion` before `Warning`, and a click selects the license: more PCs holding a seat than the license has (Suspicion above 2x), refused PCs that never got a seat (3 or more), seat hopping (release, then another PC takes the seat: as many as the project's releases per 30 days is a Warning, more a Suspicion), overlapping lease coverage above the seat count, more than 50 requests a day from one PC, revoked / expired licenses still asked for after 7 days, one PC asking for 3 or more unknown license keys or sending bursts of bad requests. Requests without a hardware id (`noLog`) are counted in the status line and the request counts but not in the PC checks. A finding is a hint, not proof. The thresholds are constants in `store/LogAnalysis.h`.
  * Code: generates `LicenseConfig.h` for the application (public keys, server URL, hardware settings, the check functions of the profile, one typed read function per property; no private key, application key or license id). Typical use:
    ```cpp
    #include "LicenseConfig.h"
    LicenseManager::License license;
    if (AppLicense::checkLicenseFile("license.lic", license, clockStatePath) == LicenseManager::License::VerificationResult::valid)
    {
        bool pro = AppLicense::editionPro(license);
        std::string key = AppLicense::deriveSecret(license, "my-feature");   // binding on; "" for an unbound license; only after the check returned valid
    }
    std::string request = AppLicense::makeLicenseRequest();   // binding on: the customer sends this
    // online mode: AppLicense::checkOnline(typedKey, leasePath, clockStatePath, lease)
    ```
  * Diagnostics: support lookup with a verdict in plain words, license file and lease check, connection test, consistency counts.
* Online administration runs the server scripts with your Cloudflare login. The scripts (`server/cloudflare`: `scripts/*.mjs`, `src/`, `package.json`, `package-lock.json`, `schema.sql`, `wrangler.toml`) are embedded in `LicenseManagerTool.exe` and need no folder. While a server call runs, the project cannot be locked, closed or switched.
  * Extraction: before every job the tool compares each embedded file with `%LOCALAPPDATA%\LicenseManagerTool\server\` (size and SHA-256) and rewrites missing or changed files. The folder is stable (no version in the path): the scripts keep their state inside it (`instances/<name>/wrangler.toml`, `.wrangler/`, `node_modules/`), so an update of the tool replaces only the embedded files and keeps that state. Keys are not stored there; they stay in your project (and, for the old batch files, in `%USERPROFILE%\LicenseManagerKeys`).
  * Node.js is looked up as: `node\node.exe` next to the tool (installer), then the PATH. Without it the tool says where to get it.
  * Cloudflare tools: if `node_modules/wrangler` is missing or does not match `package-lock.json` (marker `node_modules/.lm-lock.sha256`, written after a successful install) the tool asks once whether to run `npm ci --omit=dev --no-audit --no-fund` (downloads the packages of `package-lock.json` from the npm registry, about 300 MB, into the folder above). A yes is remembered; the output appears in the log of the Server page and the install can be canceled.
  * Advanced: the Server page has "Scripts folder (advanced)..." to run your own edited `server/cloudflare` instead (full path, confirmed; an old `scriptsRoot` setting counts as this override). "Use the built-in scripts" switches back.
* A date-only end date means "valid through that day (UTC)". Binding a license to a machine is an explicit choice: paste the customer's request code (`LMREQ1:...`) or hardware id.
* Seats bound to PCs: in the new-license dialog, "Bind seats to PCs" replaces the single request code by a PC list (name plus request code per PC, at most 250; "Import" takes one line per PC: name, TAB or `;`, request code). Offline this issues one schema 4 license file for all listed PCs (no TPM key); online the PCs are identified by the online hardware id of their request code and the server's seats equal the number of PCs. The PC names stay in the project file only; they are never put into the license file or sent to the server. Re-issue changes the list: kept PCs keep their keys (no request code needed), new PCs need one, and a removed PC keeps working with the old offline file until its end date, because an offline file cannot be revoked. For an online license "Edit PCs..." sends the new list (`allow --set`); removed PCs lose their seat and are refused at their next contact. The seats action is not available for such a license. Until the project's server has been redeployed (it needs the PC list table and Worker code) the tool sends no lists and shows the option as off. A project file gets format 2 only when a license has a PC list; otherwise it stays format 1. Format: [LicenseFile.md](../../documentation/LicenseFile.md#one-license-for-several-pcs-schema-4).
* Settings (recent projects, theme, last folder, optional scripts folder override, the tools-install choice) are paths and UI choices only.

## Screenshots (developer switch)

`LicenseManagerTool.exe --screenshots <folder>` renders the screens of a throwaway project (made-up data, temporary folder, no user settings) as PNG files, light and dark, and exits.

## Code layout

* `store/`: encrypted project file, data model, imports, small rules (`ToolRules`); Qt Core only, unit-tested in `unittests/LicenseProjectTest`.
* `store/` also holds the online layer without widgets: `ServerAdmin` (runs the scripts), `OnlineOps` (snapshot, join, calls), `OverviewOps`, `ConnectionTest`, `FileCheckReport`.
* `inc/`, `src/`: `Session` (owns the open project and the unsaved flag), `OnlineAdmin` (one server job at a time), `ToolWindow`, pages, dialogs, `Theme`.

## Installer

`installer/build-installer.bat` builds `build/installer/LicenseManagerTool-Setup-<version>.exe` (version from `LIBRARY_VERSION` in `CMakeLists.txt`) with [Inno Setup 6](https://jrsoftware.org/isinfo.php); `build-installer.bat nobuild` reuses `build/Release`. Needs Inno Setup 6 (`%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe`, or set `ISCC`), the Qt 5.15.2 `windeployqt` (set `QT_BIN` for another Qt) and the Node.js zip `build/installer-cache/node-v24.24.0-win-x64.zip` (its SHA-256 is checked).

* Per user, no administrator rights; default folder `%LOCALAPPDATA%\Programs\LicenseManagerTool`; Start menu entry, optional desktop icon, uninstaller. Not code-signed.
* Contents: the tool, its Qt DLLs (windeployqt), the MSVC runtime app-local, and `node\` (Node.js with npm and its LICENSE) which the tool finds by itself. The server scripts are inside the exe. The Cloudflare tools (wrangler) are not included; the tool installs them on first online use.
* The uninstaller removes the program files and only the `node_modules` and `.wrangler` caches under `%LOCALAPPDATA%\LicenseManagerTool\server`. Projects, instance configurations and keys stay.
* If you compile the tool yourself, install the Node.js LTS version from https://nodejs.org (or put `node.exe` into a `node` folder next to the exe).
