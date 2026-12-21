@echo off
rem ===========================================================================================
rem install-services.cmd -- register the cross-built FoundationDB binaries as Windows services
rem via nssm (the Non-Sucking Service Manager). The
rem .exe/.dll are produced by `nix build .#{fdbserver,libfdb_c}-windows` on a Linux
rem host; THIS script only wires them into Windows' service manager on the target desk.
rem
rem CONFIG IS EXTERNAL AND RELOADABLE. No cert, key, cluster file or token is baked into the
rem nix-built binary or into the service definition. The services are pointed at a runtime config
rem directory that lives OUTSIDE the artifact (default %PROGRAMDATA%\foundationdb), so rotating a cert or
rem changing a knob is a file drop + a service restart -- never a rebuild/reinstall.
rem
rem nssm is itself a Windows .exe and is NOT fetched by the Nix build. Get it once:
rem   1. Download https://nssm.cc/release/nssm-2.24.zip  (or build from https://git.nssm.cc/)
rem   2. Copy the win64 nssm.exe somewhere on PATH, or set NSSM to its full path.
rem
rem Run from an elevated (Administrator) Command Prompt:
rem   install-services.cmd C:\fdb              (FDB_HOME: the folder with the .exe/.dll)
rem Optionally set FDB_CONFIG_DIR first to override the external config dir.
rem ===========================================================================================
setlocal enabledelayedexpansion

if "%~1"=="" ( set "FDB_HOME=C:\fdb" ) else ( set "FDB_HOME=%~1" )
if "%NSSM%"=="" set "NSSM=nssm"
rem The EXTERNAL, reloadable config dir (certs, key, cluster file, knobs). NOT under FDB_HOME.
if "%FDB_CONFIG_DIR%"=="" set "FDB_CONFIG_DIR=%PROGRAMDATA%\foundationdb"

set "FDB_PORT=127.0.0.1:4700"
set "CLUSTERFILE=%FDB_CONFIG_DIR%\fdb.cluster"
set "KNOBFILE=%FDB_CONFIG_DIR%\fdbserver.conf"
set "DATADIR=%FDB_HOME%\data"
set "LOGDIR=%FDB_HOME%\logs"

echo [install-services] FDB_HOME=%FDB_HOME%
echo [install-services] FDB_CONFIG_DIR=%FDB_CONFIG_DIR%  (external, reloadable)
if not exist "%FDB_HOME%\fdbserver.exe" ( echo ERROR: %FDB_HOME%\fdbserver.exe not found & exit /b 1 )
if not exist "%DATADIR%" mkdir "%DATADIR%"
if not exist "%LOGDIR%"  mkdir "%LOGDIR%"
if not exist "%FDB_CONFIG_DIR%" mkdir "%FDB_CONFIG_DIR%"
if not exist "%CLUSTERFILE%" (
  rem A fresh single-process loopback cluster descriptor. Replace/rotate in place -- no reinstall.
  > "%CLUSTERFILE%" echo local:local@%FDB_PORT%
  echo [install-services] wrote a loopback %CLUSTERFILE%  (edit in place to change)
)

rem ---- fdbserver: the FDB primitive -----------------------------------------------------------
rem Cluster file + data/log paths are arguments; the external config dir is also handed over as an
rem env var so a config-reload path can find its certs/knobs without a reinstall.
"%NSSM%" install fdbserver "%FDB_HOME%\fdbserver.exe" ^
  -p %FDB_PORT% -d "%DATADIR%" -L "%LOGDIR%" -C "%CLUSTERFILE%"
"%NSSM%" set fdbserver AppDirectory "%FDB_HOME%"
"%NSSM%" set fdbserver AppEnvironmentExtra "FDB_CONFIG_DIR=%FDB_CONFIG_DIR%"
"%NSSM%" set fdbserver AppStdout "%LOGDIR%\fdbserver.out.log"
"%NSSM%" set fdbserver AppStderr "%LOGDIR%\fdbserver.err.log"
"%NSSM%" set fdbserver AppRotateFiles 1
"%NSSM%" set fdbserver Start SERVICE_AUTO_START
"%NSSM%" set fdbserver DisplayName "FoundationDB fdbserver"

echo [install-services] done.
echo   Drop certs/key/knobs into %FDB_CONFIG_DIR% then:  net start fdbserver
echo   Rotate a cert later: replace the file in %FDB_CONFIG_DIR% and  nssm restart fdbserver
endlocal
