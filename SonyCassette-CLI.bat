@echo off
setlocal EnableExtensions
cd /d "%~dp0"
title Sony DCR-HC23E - Capture cassette USB

:menu
cls
echo ============================================================
echo        SONY DCR-HC23E - CAPTURE CASSETTE USB
echo ============================================================
echo.
echo  Camescope : mode LECTURE, branche en USB
echo.
echo  [1] Enregistrer une cassette
echo  [2] Faire un test de 10 secondes
echo  [3] Ouvrir le dossier des enregistrements
echo  [4] Afficher le mode d'emploi
echo  [5] Quitter
echo.
choice /C 12345 /N /M "Votre choix : "

if errorlevel 5 goto quitter
if errorlevel 4 goto aide
if errorlevel 3 goto dossier
if errorlevel 2 goto test
if errorlevel 1 goto enregistrer
goto menu

:enregistrer
cls
echo === Nouvel enregistrement ===
echo.
set "duree="
set /p "duree=Duree en secondes (3600 pour une heure) : "
if not defined duree set "duree=60"

set "nom="
set /p "nom=Nom de la cassette (sans extension) : "
if not defined nom set "nom=cassette"

echo.
echo Lancez maintenant la lecture sur le camescope.
pause
call :capturer "%duree%" "%nom%"
goto retour

:test
cls
echo === Test de 10 secondes ===
echo.
echo Lancez maintenant la lecture sur le camescope.
pause
call :capturer "10" "test"
goto retour

:capturer
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\enregistrer-cassette.ps1" -DureeSecondes %~1 -Nom "%~2"
if errorlevel 1 (
    echo.
    echo ERREUR : la capture n'a pas pu etre terminee.
    echo Verifiez que le camescope est allume, en mode lecture et branche.
) else (
    echo.
    echo SUCCES : le MP4 et les sauvegardes ont ete crees.
)
exit /b

:dossier
if not exist "%~dp0enregistrements" mkdir "%~dp0enregistrements"
start "" "%~dp0enregistrements"
goto menu

:aide
cls
type "%~dp0ENREGISTRER.md"
goto retour

:retour
echo.
pause
goto menu

:quitter
endlocal
exit /b 0
