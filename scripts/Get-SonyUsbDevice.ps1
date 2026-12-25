[CmdletBinding()]
param()

$devices = Get-PnpDevice -PresentOnly -ErrorAction Stop |
    Where-Object { $_.InstanceId -like 'USB\VID_054C*' } |
    Select-Object Status, Class, FriendlyName, InstanceId

if (-not $devices) {
    Write-Error 'Aucun périphérique USB Sony (VID_054C) détecté. Branchez et allumez la caméra en mode USB Streaming.'
    exit 1
}

$devices | Format-List
