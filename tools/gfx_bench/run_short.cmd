@echo off
setlocal EnableExtensions
pushd "%~dp0"
set "SCRIPT=%~dp0mt_gfx_bench.py"
if exist "%~dp0python\python.exe" goto run_embedded
where python >nul 2>nul
if %ERRORLEVEL%==0 goto run_python
where py >nul 2>nul
if %ERRORLEVEL%==0 goto run_py
echo Python 3.11+ not found: embedded python\python.exe is missing and no system Python in PATH.
popd
exit /b 9009
:run_embedded
"%~dp0python\python.exe" "%SCRIPT%" --short %*
set "RC=%ERRORLEVEL%"
goto finish
:run_python
python "%SCRIPT%" --short %*
set "RC=%ERRORLEVEL%"
goto finish
:run_py
py -3 "%SCRIPT%" --short %*
set "RC=%ERRORLEVEL%"
:finish
popd
exit /b %RC%
