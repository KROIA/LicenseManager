# Unreleased

## Build & Dependencies

| Tag | Change |
|---:|---|
| ![bugfix] | Cloudflare tools install: npm 11 no longer warns about the esbuild/workerd install scripts (allowed by name in package.json), and the tool only counts the tools as installed when wrangler actually runs (LM-46). |
| ![bugfix] | A failed Cloudflare tools install always ends with an 'Installation failed: ...' line in the Server page log, and the error popup opens in front of the tool window (LM-46). |

## Licensing

| Tag | Change |
|---:|---|
| ![breaking] | <details open><summary>A license stores only enabled property values; a missing value means off, 0 or empty (LM-51)</summary><br>A bool is stored only when on, a text when not empty, an int when not 0. The property default now only prefills the editor for new licenses and templates; it no longer decides what is stored. The generated accessors return `false`, `0` or `""` when the key is missing.<br><br>**Migration:** licenses issued before this change left out a value equal to a non-zero default. In an app built with the newly generated code such a value reads as off or 0. Re-issue those licenses (the editor then shows the missing value as off) or set the value explicitly.</details> |

| ![feature] | Schema 4 license files. One signed file lists up to 1000 PCs by hardware id, with the application key wrapped per PC. `check()` accepts only listed PCs (otherwise wrongMachine). Strict loading means any malformed list gives malformed. New `License::addSeat` / `removeSeat` / `getSeats`. Older library versions reject schema 4 files as malformed. Schema 4 carries no TPM binding (LM-53). |
| ![feature] | Request codes (LMREQ1/LMREQ2) can carry the online hardware id (`o`, `om`) when the online mask differs. New `HardwareId::LicenseRequest` and `parseLicenseRequest` overload, and `makeLicenseRequest(..., onlineComponents)` overloads. Old codes and old tools keep working (LM-53). |
| ![feature] | Server PC lists (`allowed_hardware` table). When a license has a list, only listed hardware ids can lease. Unlisted PCs get `no_seats` (`reason: not_listed`), and a PC removed from the list can't renew. New admin commands `license.mjs allow --set ids` / `allow --clear` and `add --allow ids`, with max 250 ids. Snapshot and backup include the list. Existing instances must be redeployed (setup applies the schema first) (LM-53). |

| ![feature] | Tool (internal): licenses can hold a list of named PCs. Issuing creates one schema 4 file for all of them. On reissue, kept PCs keep their keys, and only new PCs need a request code. PC names stay in the project. Project files use format 2 only when PC lists exist, so older tools refuse them instead of dropping the lists. License file size limit raised to 256 KB. The generated `makeLicenseRequest` also includes the online hardware id when the online mask differs (LM-53). |

## UI / UX

| Tag | Change |
|---:|---|
| ![feature] | Tool: "Bind seats to PCs" in New license. It opens a PC list editor: PC name plus request code, a live check, import of `name;code` lines, rename and remove, max 250. Re-issue edits the list and warns that removed PCs keep the old file until its end date. The license detail shows the PCs and has "Rename PC...". The file check asks which PC to check a shared file against (LM-53). |
| ![feature] | Tool: online licenses can also be bound to a PC list. The server accepts only the listed PCs. "Edit PCs..." updates the list on the server and frees the seats of removed PCs. The detail view warns when the local and server lists differ ("Send PC list"). "Seats..." is disabled for PC-bound licenses. PC lists are sent only after the server was redeployed with this version (the project remembers the server protocol) (LM-53). |
| ![feature] | Tool: when the C++ header is copied or saved on the Code page, the project remembers the settings it was made from. Changed settings on the Checks page are then marked orange, with a tooltip and a banner. The Code page and its navigation entry show "out of date" when the header would differ, which also covers property changes. (LM-55) |
| ![improvement] | Property editor: the Key field only accepts the allowed characters (a-z, 0-9, _ and ., starting with a letter), and every field has a tooltip that explains what it is for (LM-48). |
| ![bugfix] | No more small window flashing up when saving a property or template or when opening a license: buttons were shown before they had a parent (LM-49). |
| ![bugfix] | A retired property is no longer passed on to new licenses made from a template; the template keeps its value for when the property is un-retired (LM-50). |
| ![bugfix] | New license dialog: the dialog shrinks back after "Bind seats to PCs" is unticked (LM-53). |
| ![bugfix] | New license dialog: no lone radio button that cannot be clicked. With hardware binding off, a text explains how to enable binding on the Checks page. With binding required, the forced choice is no longer shown as a radio button (LM-53). |
| ![improvement] | Tool: the mouse wheel over a combo box or spin box inside a scrollable page or dialog scrolls the page instead of changing the value. |
| ![bugfix] | Server README: the license command table had a pasted copy of the README's beginning inside the `data` row (LM-53). |
| ![bugfix] | "Copy delivery text" no longer copies an empty text: without a project text a built-in default is used, and the new "Edit delivery text..." button edits the project's text with placeholder list, live preview and reset (LM-52). |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
[breaking]:    https://img.shields.io/badge/breaking-1e293b?style=flat-square
[removal]:     https://img.shields.io/badge/removal-f97316?style=flat-square
[deprecation]: https://img.shields.io/badge/deprecation-eab308?style=flat-square
[hardening]:   https://img.shields.io/badge/hardening-8b5cf6?style=flat-square
