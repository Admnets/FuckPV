@echo off
setlocal
pushd "%~dp0"
where python >nul 2>nul
if %ERRORLEVEL%==0 (
  python "%~dp0mt_gfx_bench.py" %*
  set "RC=%ERRORLEVEL%"
) else (
  where py >nul 2>nul
  if %ERRORLEVEL%==0 (
    py -3 "%~dp0mt_gfx_bench.py" %*
    set "RC=%ERRORLEVEL%"
  ) else (
    echo Python 3.11+ not found in PATH. Install Python or run: python mt_gfx_bench.py %*
    popd
    exit /b 9009
  )
)
popd
exit /b %RC%
