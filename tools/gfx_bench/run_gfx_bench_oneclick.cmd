@echo off
setlocal EnableExtensions
pushd "%~dp0"
set "SCRIPT=%~dp0mt_gfx_bench.py"
set "OUTDIR=%~dp0logs"
title FuckPV T-137 gfx benchmark
echo ============================================================
echo  FuckPV: graphics settings benchmark (T-137)
echo  Local only, offline, no AI. Scenario: stage4-bando, VSync 0.
echo  Default plan: 10 major settings x 3 minor bundles (48 configs).
echo  Logs: %OUTDIR%
echo ============================================================
if exist "%~dp0python\python.exe" goto run_embedded
where python >nul 2>nul
if %ERRORLEVEL%==0 goto run_python
where py >nul 2>nul
if %ERRORLEVEL%==0 goto run_py
echo ERROR: embedded python\python.exe not found and no system Python in PATH.
set "RC=9009"
goto finish
:run_embedded
"%~dp0python\python.exe" "%SCRIPT%" --out-dir "%OUTDIR%" %*
set "RC=%ERRORLEVEL%"
goto finish
:run_python
python "%SCRIPT%" --out-dir "%OUTDIR%" %*
set "RC=%ERRORLEVEL%"
goto finish
:run_py
py -3 "%SCRIPT%" --out-dir "%OUTDIR%" %*
set "RC=%ERRORLEVEL%"
:finish
echo.
if "%RC%"=="0" goto finish_ok
echo Benchmark finished with code %RC%. Check output above and logs: %OUTDIR%
goto pause_maybe
:finish_ok
echo Done. Logs saved to: %OUTDIR%
:pause_maybe
if /i "%MT_GFX_BENCH_NO_PAUSE%"=="1" goto exit_now
echo.
echo Press any key to close...
pause >nul
:exit_now
popd
exit /b %RC%
