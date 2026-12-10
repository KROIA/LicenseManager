# License Manager Tool

Vendor-side tool of the LicenseManager library: keys, licenses and, optionally, the online license server of one application. Everything lives in one password-encrypted project file (`.lmproj`). Specification: [LicenseManagementTool.md](../../documentation/specs/LicenseManagementTool.md).

## Start

Build with `build.bat` and run `build/<Config>/LicenseManagerTool.exe`.

* Start page: new project, open project, recent projects, import of an old generator project folder and of a keys folder written by `setup-cloudflare.bat`. An import shows its notes and the plain-text files to delete by hand (the tool deletes nothing), then asks for the new project file and password.
* Project menu (`Ctrl+N` new, `Ctrl+O` open, `Ctrl+S` save, `Ctrl+L` lock), change password, export backup. There is no password recovery.
* Main window: the pages Overview, Customers, Licenses, Properties and templates, Server (online projects only), Code, Diagnostics.
  * Overview: counts, items that need attention, server summary, expiry list with "Extend…", backup reminder (last backup older than 30 days and the project changed since).
  * Customers: add, edit, delete, search.
  * Licenses: offline (issue, re-issue, assign, delete, save and check license files, developer license for this PC) and online (read from the server with "Refresh from server", rows shown as linked / server only / local only; block, seats, validity, properties for one or all licenses, free seats, delete with typed confirmation, restore, assign). Copy product key and delivery text. Every change is written to the license's history.
  * Server: Cloudflare status, log in, set up / deploy again with the project's keys, lease days and release limit, delete the server, connection test. Set up never replaces the keys of an instance that already exists without warning.
  * Code: generates `LicenseConfig.h` for the application (public keys, server URL, hardware settings, one typed read function per property; no private key, application key or license id).
  * Diagnostics: support lookup with a verdict in plain words, license file and lease check, connection test, consistency counts.
* Online administration runs the scripts in `server/cloudflare/scripts/` with your Cloudflare login (Node.js needed). The scripts folder is confirmed once (full path) before anything runs. While a server call runs, the project cannot be locked, closed or switched.
* A date-only end date means "valid through that day (UTC)". Binding a license to a machine is an explicit choice: paste the customer's request code (`LMREQ1:...`) or hardware id.
* Settings (recent projects, theme, last folder, scripts folder) are paths and UI choices only.

## Screenshots (developer switch)

`LicenseManagerTool.exe --screenshots <folder>` renders the screens of a throwaway project (made-up data, temporary folder, no user settings) as PNG files, light and dark, and exits.

## Code layout

* `store/`: encrypted project file, data model, imports, small rules (`ToolRules`); Qt Core only, unit-tested in `unittests/LicenseProjectTest`.
* `store/` also holds the online layer without widgets: `ServerAdmin` (runs the scripts), `OnlineOps` (snapshot, join, calls), `OverviewOps`, `ConnectionTest`, `FileCheckReport`.
* `inc/`, `src/`: `Session` (owns the open project and the unsaved flag), `OnlineAdmin` (one server job at a time), `ToolWindow`, pages, dialogs, `Theme`.
