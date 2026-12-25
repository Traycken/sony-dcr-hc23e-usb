@echo off
setlocal
title Enregistrer une cassette Sony DCR-HC23E

echo Sony DCR-HC23E - Enregistrement USB
echo.
set /p DUREE=Duree en secondes (exemple 3600 pour 1 heure) [60] : 
if "%DUREE%"=="" set "DUREE=60"
set /p NOM=Nom de l'enregistrement [cassette] : 
if "%NOM%"=="" set "NOM=cassette"
echo.
echo Mettez la cassette en lecture sur le camescope.
pause

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\enregistrer-cassette.ps1" -DureeSecondes %DUREE% -Nom "%NOM%"
echo.
if errorlevel 1 (
    echo ECHEC - les fichiers intermediaires eventuels ont ete conserves.
) else (
    echo SUCCES - ouvrez le dossier "enregistrements".
)
pause
