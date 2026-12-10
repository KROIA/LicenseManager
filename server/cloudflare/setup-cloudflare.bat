@echo off
rem Double-click to set up a license server in your Cloudflare account. Advanced options: node scripts\setup.mjs --help
cd /d "%~dp0"
call :run
echo.
pause
exit /b %RC%

:run
set RC=0
where node >nul 2>&1
if errorlevel 1 (
  echo Node.js was not found. Install it from https://nodejs.org and run this again.
  set RC=1
  exit /b 1
)
if not exist node_modules\wrangler (
  call npm ci
  if errorlevel 1 (
    echo npm ci failed.
    set RC=1
    exit /b 1
  )
)
node scripts\setup.mjs
set RC=%errorlevel%
exit /b %RC%
