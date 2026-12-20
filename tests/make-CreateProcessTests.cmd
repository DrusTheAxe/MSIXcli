@ECHO OFF
SETLOCAL

SET _ISCMD=0
SET _ISTCC=0
IF %_TCCVER%x != x SET _ISTCC=1
IF %COMSPEC% == C:\Windows\system32\cmd.exe SET _ISCMD=1

SET D=%TEMP%\CreateProcessTests

IF NOT EXIST %D% MD %D%

ECHO cl /O1 /std:c++20 /MD /W4 /WX /Fe%D%\CreateProcess-Console.exe %~dp0CreateProcess-Console.cpp
cl /O1 /std:c++20 /MD /W4 /WX /Fe%D%\CreateProcess-Console.exe %~dp0CreateProcess-Console.cpp
IF ERRORLEVEL 1 GOTO TheEnd

IF EXIST %~dp0CreateProcess-Console.obj DEL %~dp0CreateProcess-Console.obj 2>&1 >NUL

COPY %~dp0CreateProcessTests-AppxManifest.xml %D%\AppxManifest.xml 2>&1 >NUL
COPY %~dp0Logo.png %D% 2>&1 >NUL
makeappx.exe pack /o /d %D% /p %~dp0CreateProcessTests.msix

ECHO.
IF NOT EXIST devcert.pfx winapp cert generate --publisher CN=3E30C666-25E6-43DE-85CB-AE8C73750032 --password ShhItsASecret
signtool sign /fd SHA256 /f %~dp0devcert.pfx /p ShhItsASecret %~dp0CreateProcessTests.msix

:TheEnd
ENDLOCAL
