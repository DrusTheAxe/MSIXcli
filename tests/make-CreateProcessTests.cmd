@ECHO OFF
SETLOCAL

SET D=%TEMP%\CreateProcessTests

IF EXIST %TEMP%\CreateProcessTests DEL /Q %D%
IF NOT EXIST %D% MD %D%

ECHO cl /O1 /std:c++20 /MD /Wall /Fe%D%\CreateProcessConsole.exe CreateProcessConsole.cpp
cl /O1 /std:c++20 /MD /Wall /Fe%D%\CreateProcessConsole.exe CreateProcessConsole.cpp
IF ERRORLEVEL 1 GOTO TheEnd

COPY %~dp0CreateProcessTests-AppxManifest.xml %D%\AppxManifest.xml
COPY %~dp0Logo.png %D%
makeappx.exe pack /v /o /d %D% /p %~dp0CreateProcessTests.msix

:TheEnd
ENDLOCAL
