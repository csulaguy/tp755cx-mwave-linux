@echo off
mwcfg %1 /t
if errorlevel 1 call mwave reconfig
cls
