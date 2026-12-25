[CmdletBinding()]
param(
    [ValidateRange(1, 14400)]
    [int]$DureeSecondes = 60,

    [string]$Nom = "cassette"
)

$ErrorActionPreference = "Stop"
$racine = Split-Path -Parent $PSScriptRoot
$outil = Join-Path $racine "build\Release\sony-usb-tool.exe"
$convertisseur = Join-Path $racine "tools\sony_raw_to_mp4.py"
$dossier = Join-Path $racine "enregistrements"

if (-not (Test-Path -LiteralPath $outil)) {
    throw "Programme de capture introuvable : $outil"
}
if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
    throw "FFmpeg est introuvable dans le PATH."
}

New-Item -ItemType Directory -Force -Path $dossier | Out-Null
$horodatage = Get-Date -Format "yyyy-MM-dd_HH-mm-ss"
$base = "$Nom-$horodatage"
$brut = Join-Path $dossier "$base.raw"
$audio = Join-Path $dossier "$base.wav"
$mp4 = Join-Path $dossier "$base.mp4"

Write-Host "Capture en cours pendant $DureeSecondes seconde(s)..."
Write-Host "Laissez le caméscope en lecture."
& $outil record-test 0x82 $brut $DureeSecondes 0 7 $audio
if ($LASTEXITCODE -ne 0) {
    throw "La capture USB a échoué. Le fichier brut éventuel est conservé : $brut"
}

Write-Host "Conversion en MP4..."
& py -3 $convertisseur $brut $mp4 --audio $audio
if ($LASTEXITCODE -ne 0) {
    throw "La conversion a échoué. La capture brute est conservée : $brut"
}

Write-Host "Terminé."
Write-Host "Vidéo : $mp4"
Write-Host "Sauvegarde brute : $brut"
Write-Host "Sauvegarde audio : $audio"
