@echo off
rem Check operating system.  Don't run under Windows or OS/2.
checkos
if errorlevel 1 goto end
mwmidi on
if "%1"=="start" GOTO start
if "%1"=="START" GOTO start
if "%1"=="on" GOTO on
if "%1"=="ON" GOTO on
if "%1"=="off" GOTO off
if "%1"=="OFF" GOTO off
if "%1"=="reconfig" GOTO reconfig
goto end
:start
  copy c:\mwave_c\mwconfig.ref c:\mwave_c\mwconfig.ini > NUL
:on
  dosxmgr win
  loadhigh mwdrestr
  cls
  set show=
  if "%2"=="NOSHOW" set show=/n
  if "%2"=="noshow" set show=/n
  if "%2"=="Noshow" set show=/n
  if "%2"=="FASTCFG" set show=/s
  if "%2"=="Fastcfg" set show=/s
  if "%2"=="fastcfg" set show=/s
  mwcfg 5 %show%
  set show=
  if errorlevel 3 goto Modem288
  if errorlevel 2 goto Telegame
  if errorlevel 1 goto GamesMIDI
  goto Games
:off
  dmfree
  loadhigh dosxmgr mwmdos  %1 /q
  loadhigh dosxmgr mwaudio %1 /q
  mwdrestr /r
  mwmidi off
  goto end
:reconfig
  cls
  dmfree
  loadhigh mwdrestr
  loadhigh dosxmgr mwaudio OFF /q
  loadhigh dosxmgr mwmdos  %1 /q
  loadhigh dosxmgr mwaudio ON /q
  dosmidi 1 > NUL
  echo off
  goto end

:Modem288
  loadhigh dosxmgr mwmdos  ON /q
  goto end
:Telegame
  loadhigh dosxmgr mwmdos  ON /q
:Games
  loadhigh dosxmgr mwaudio ON /q
  goto end
:GamesMIDI
  loadhigh dosxmgr mwaudio ON /q
  dosmidi 1 > NUL
  goto end

:end
