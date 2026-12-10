# Writes THIRD-PARTY-NOTICES.txt of the installer. Called by build-installer.bat.
param([string]$Out, [string]$QtLicense, [string]$OpenSslLicense, [string]$NodeVersion)
$ErrorActionPreference = 'Stop'
foreach ($f in $QtLicense, $OpenSslLicense) { if (-not (Test-Path -LiteralPath $f)) { Write-Error "License file not found: $f"; exit 1 } }
$line = '=' * 78
$t = @"
THIRD-PARTY NOTICES - License Management Tool

The tool itself is MIT licensed (see LICENSE.txt). It contains or uses the following components.

$line
Qt 5.15.2 (Qt5Core, Qt5Gui, Qt5Widgets, Qt5Svg, plugins)  -  LGPL-3.0
$line
Qt is used under the GNU Lesser General Public License version 3 and linked dynamically: the Qt DLLs
and plugins in the installation folder are unmodified and may be replaced by your own build of the
same Qt version. The Qt source code is available from https://download.qt.io/ and https://code.qt.io/.
The license file of the Qt installation follows (it contains the LGPL-3.0 and the GPL-3.0 it refers to).

"@
$t += (Get-Content -Raw -LiteralPath $QtLicense)
$t += @"


$line
OpenSSL 3.5.10 (libcrypto, statically linked)  -  Apache-2.0
$line
https://www.openssl.org/ - the license file of the OpenSSL 3.5.10 sources follows.

"@
$t += (Get-Content -Raw -LiteralPath $OpenSslLicense)
$t += @"


$line
Node.js $NodeVersion (node\node.exe and the npm files in node\)  -  MIT and bundled licenses
$line
Node.js is installed unmodified in the node\ folder, only to run the optional Cloudflare server scripts.
Its license, including the licenses of the components bundled in it (V8, OpenSSL, ICU, npm, ...), is
the file node\LICENSE in the installation folder. https://nodejs.org/

$line
Libraries by the author of this tool (statically linked)
$line
AppSettings  https://github.com/KROIA/AppSettings
Logger       https://github.com/KROIA/Logger     
These two libraries have the same author as this tool. Their repositories carry no separate license
file; they are distributed here together with this tool under the terms of LICENSE.txt (MIT).

$line
Microsoft Visual C++ runtime (msvcp140.dll, vcruntime140.dll, vcruntime140_1.dll)
$line
Redistributed app-local under the Microsoft Visual Studio redistributable terms.

$line
Cloudflare Wrangler and its npm packages
$line
Not part of the installer. If you use the online functions and agree, the tool downloads the packages
of package-lock.json (wrangler and its dependencies, Apache-2.0 / MIT licensed) from the npm registry;
each package carries its own license in its node_modules folder.
"@
[IO.File]::WriteAllText($Out, $t, (New-Object Text.UTF8Encoding($false)))
