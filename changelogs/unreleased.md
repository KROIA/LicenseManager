# Unreleased

## Build & Dependencies

| Tag | Change |
|---:|---|
| ![bugfix] | Cloudflare tools install: npm 11 no longer warns about the esbuild/workerd install scripts (allowed by name in package.json), and the tool only counts the tools as installed when wrangler actually runs (LM-46). |
| ![bugfix] | A failed Cloudflare tools install always ends with an 'Installation failed: ...' line in the Server page log, and the error popup opens in front of the tool window (LM-46). |

## UI / UX

| Tag | Change |
|---:|---|
| ![improvement] | Property editor: the Key field only accepts the allowed characters (a-z, 0-9, _ and ., starting with a letter), and every field has a tooltip that explains what it is for (LM-48). |
| ![bugfix] | No more small window flashing up when saving a property or template or when opening a license: buttons were shown before they had a parent (LM-49). |
| ![bugfix] | A retired property is no longer passed on to new licenses made from a template; the template keeps its value for when the property is un-retired (LM-50). |

[feature]:     https://img.shields.io/badge/feature-10b981?style=flat-square
[improvement]: https://img.shields.io/badge/improvement-0ea5e9?style=flat-square
[bugfix]:      https://img.shields.io/badge/bugfix-e11d48?style=flat-square
[breaking]:    https://img.shields.io/badge/breaking-1e293b?style=flat-square
[removal]:     https://img.shields.io/badge/removal-f97316?style=flat-square
[deprecation]: https://img.shields.io/badge/deprecation-eab308?style=flat-square
[hardening]:   https://img.shields.io/badge/hardening-8b5cf6?style=flat-square
