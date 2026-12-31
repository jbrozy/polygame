@echo off
rem Kopiert das neueste Server- und Web-Paket per SSH auf den Server, installiert beide dort
rem mit upload_remote.sh und startet Spielserver und Webseite.
rem Fragt nach Benutzer und Schluessel. Das Passwort des Schluessels fragen scp und ssh selbst ab,
rem hier wird nichts davon gespeichert.
setlocal
set "SERVER=87.106.28.73"
set "SSH_PORT=22"
set "WEB_PORT=7778"
set "PACKAGES=%~dp0..\build\Release"

where scp >nul 2>nul
if errorlevel 1 (
    echo scp fehlt. Windows-Einstellungen, Optionale Features, "OpenSSH-Client" installieren.
    goto failed
)

cd /d "%PACKAGES%"
if errorlevel 1 goto failed

set "GAME="
set "WEB="
for /f "delims=" %%f in ('dir /b /a-d /o-d polygame-server-*.tar.gz 2^>nul') do if not defined GAME set "GAME=%%f"
for /f "delims=" %%f in ('dir /b /a-d /o-d polygame-web-*.zip 2^>nul') do if not defined WEB set "WEB=%%f"
if not defined GAME echo Kein polygame-server-*.tar.gz in %PACKAGES%
if not defined GAME goto failed
if not defined WEB echo Kein polygame-web-*.zip in %PACKAGES%
if not defined WEB goto failed

echo Ziel:    %SERVER%
echo Pakete:  %GAME%
echo          %WEB%
echo.

set "LOGIN="
set /p "LOGIN=Benutzer (Enter = root): "
if "%LOGIN%"=="" set "LOGIN=root"

rem Ohne passenden Schluessel wuerde ssh nach dem Passwort des Servers fragen, deshalb vorher pruefen.
:ask_key
set "KEY="
set /p "KEY=Pfad zum privaten Schluessel (Enter = Standard aus %USERPROFILE%\.ssh): "
if defined KEY set KEY=%KEY:"=%
if not "%KEY%"=="" goto check_key
for %%k in (id_rsa id_ecdsa id_ed25519) do if exist "%USERPROFILE%\.ssh\%%k" set "KEY=%USERPROFILE%\.ssh\%%k"
if not "%KEY%"=="" goto check_key
echo In %USERPROFILE%\.ssh liegt kein Schluessel mit Standardnamen. Dort gibt es:
dir /b "%USERPROFILE%\.ssh" 2>nul
echo Bitte den ganzen Pfad angeben, oder die Datei in dieses Fenster ziehen.
echo.
goto ask_key

:check_key
if not exist "%KEY%" echo Diese Datei gibt es nicht: %KEY%
if not exist "%KEY%" goto ask_key
findstr /b /c:"PuTTY-User-Key-File" "%KEY%" >nul 2>nul
if not errorlevel 1 (
    echo Das ist ein PuTTY-Schluessel, den kann ssh nicht lesen. In PuTTYgen oeffnen, dann
    echo Conversions, Export OpenSSH key, und hier die neue Datei angeben.
    echo.
    goto ask_key
)
findstr /c:"PRIVATE KEY-----" "%KEY%" >nul 2>nul
if errorlevel 1 (
    echo Das ist kein privater Schluessel. Er heisst meist wie die .pub-Datei, nur ohne .pub.
    echo.
    goto ask_key
)
set KEY_OPTION=-i "%KEY%" -o IdentitiesOnly=yes -o PreferredAuthentications=publickey

echo.
echo Laufende Spiele auf dem Server enden jetzt. Abbrechen mit Strg+C.
echo Schluessel: %KEY%
echo Gleich fragt ssh "Enter passphrase for key": Passwort des Schluessels tippen, dann Enter.
echo Beim Tippen erscheint NICHTS, auch keine Sterne. Einfuegen geht mit Rechtsklick.
echo Die Frage kommt zweimal: zum Kopieren und zum Starten.
echo.
echo [1/2] Kopieren
scp -P %SSH_PORT% %KEY_OPTION% "%GAME%" "%WEB%" "..\..\tools\upload_remote.sh" "%LOGIN%@%SERVER%:"
if errorlevel 1 goto copy_failed

echo.
echo [2/2] Installieren und starten
ssh -t -p %SSH_PORT% %KEY_OPTION% "%LOGIN%@%SERVER%" "sh upload_remote.sh %GAME% %WEB% %WEB_PORT%"
if errorlevel 1 goto failed

echo.
echo Fertig. Spielserver: %SERVER%, Webseite: http://%SERVER%:%WEB_PORT%
pause
exit /b 0

:copy_failed
echo.
echo Haeufige Meldungen und was sie bedeuten:
echo - "Connection timed out": %SERVER% antwortet nicht auf Port %SSH_PORT%. Adresse, SSH-Port und Firewall pruefen.
echo - Fragt immer wieder "Enter passphrase": Das Passwort passt nicht zu diesem Schluessel.
echo - "bad permissions" oder "UNPROTECTED PRIVATE KEY FILE": Andere duerfen die Datei lesen. Beheben mit
echo   icacls "%KEY%" /inheritance:r /grant:r "%USERNAME%:R"
echo - "Permission denied (publickey)": Der Server kennt diesen Schluessel oder den Benutzer %LOGIN% nicht.

:failed
echo.
echo Abgebrochen. Was fehlt, steht in der Meldung darueber.
pause
exit /b 1
