# Unreleased

## UI / UX

| Tag | Change |
|---:|---|
| ![feature] | Double-click a .lmproj file to open it in the License Manager Tool (installer option, checked by default). |
| ![bugfix] | The Server page rows no longer squeeze together: every page scrolls when the window is too small; the window opens larger (fits 1366×768) and has a minimum size. |
| ![feature] | <details><summary>Server backup and restore for moving the license server (LM-42)</summary><br>The Server page can download an encrypted server backup (protected with the project password) and restore it into another instance.<ul><li>`backup.mjs` exports and imports the D1 data; import accepts only INSERTs into the known tables, fails closed on unreadable row counts, and refuses a non-empty target unless `--replace`.</li><li>"Download server backup..." records the time; the overview reminds you after 30 days.</li><li>"Restore server backup..." asks for the password, names the target in its confirmations (with a warning for another project's backup) and makes an encrypted safety backup of the target before Replace.</li><li>Docs: custom domain and "Moving the license server".</li></ul></details> |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
[breaking]:    https://img.shields.io/badge/breaking-1e293b?style=flat-square
[removal]:     https://img.shields.io/badge/removal-f97316?style=flat-square
[deprecation]: https://img.shields.io/badge/deprecation-eab308?style=flat-square
[hardening]:   https://img.shields.io/badge/hardening-8b5cf6?style=flat-square
