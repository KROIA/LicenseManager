# License Manager Tool

Vendor-side tool of the LicenseManager library: keys, licenses and, optionally, the online license server of one application. Everything lives in one password-encrypted project file (`.lmproj`). Specification: [LicenseManagementTool.md](../../documentation/specs/LicenseManagementTool.md).

## Start

Build with `build.bat` and run `build/<Config>/LicenseManagerTool.exe`.

* Start page: new project, open project, recent projects, import of an old generator project folder and of a keys folder written by `setup-cloudflare.bat`. An import shows its notes and the plain-text files to delete by hand (the tool deletes nothing), then asks for the new project file and password.
* Project menu (`Ctrl+N` new, `Ctrl+O` open, `Ctrl+S` save, `Ctrl+L` lock), change password, export backup. There is no password recovery.
* Main window: Overview (what the project knows today) and the pages Customers, Licenses, Properties and templates, Server (online projects only), Code, Diagnostics. Customers (add, edit, delete, search), Licenses (issue, re-issue, assign, delete, save and check offline license files, copy product key and delivery text) Properties and templates, and Code (generates `LicenseConfig.h` for the application: public keys, server URL, hardware settings and one typed read function per property; no private key, application key or license id) work; **Server and Diagnostics are placeholders** for later stages of the specification. A date-only end date means "valid through that day (UTC)". Binding a license to a machine is an explicit choice: paste the customer's request code (`LMREQ1:...`) or hardware id.
* Settings (recent projects, theme, last folder) are paths and UI choices only.

## Screenshots (developer switch)

`LicenseManagerTool.exe --screenshots <folder>` renders the screens of a throwaway project (made-up data, temporary folder, no user settings) as PNG files, light and dark, and exits.

## Code layout

* `store/`: encrypted project file, data model, imports, small rules (`ToolRules`); Qt Core only, unit-tested in `unittests/LicenseProjectTest`.
* `inc/`, `src/`: `Session` (owns the open project and the unsaved flag), `ToolWindow`, pages, dialogs, `Theme`.
