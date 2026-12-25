[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidatePattern('^[0-9A-Fa-f]{4}$')]
    [string] $ProductId,

    [ValidatePattern('^[0-9A-Fa-f]{2}$')]
    [string] $InterfaceNumber = '00',

    [string] $OutputDirectory = (Join-Path $PSScriptRoot '..\build\driver')
)

$template = Join-Path $PSScriptRoot '..\driver\sony-dcr-winusb.inf.in'
$resolvedOutput = [System.IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $resolvedOutput -Force | Out-Null
$destination = Join-Path $resolvedOutput 'sony-dcr-winusb.inf'

$content = Get-Content -LiteralPath $template -Raw
$content = $content.Replace('@PID@', $ProductId.ToUpperInvariant())
$content = $content.Replace('@INTERFACE@', $InterfaceNumber.ToUpperInvariant())
[System.IO.File]::WriteAllText($destination, $content, [System.Text.Encoding]::ASCII)

Write-Host "INF généré : $destination"
Write-Host 'Avant installation, créez/signez le catalogue ou activez temporairement le mode test sur une machine de laboratoire.'
