@echo off
rem Remove the nssm-registered FDB services. Run elevated.
if "%NSSM%"=="" set "NSSM=nssm"
"%NSSM%" stop fdbserver
"%NSSM%" remove fdbserver confirm
echo [uninstall-services] done.
