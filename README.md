# Sony DCR-HC23E : enregistrer une cassette MiniDV par USB

Outil Windows pour **enregistrer le contenu d'une cassette MiniDV** avec un caméscope Sony DCR-HC23E relié par un simple câble USB, sans carte FireWire. L'ancien pilote Sony visait Windows 2000/XP ; celui-ci passe par WinUSB, le pilote générique de Microsoft.

La cassette est lue en temps réel, puis convertie en MP4 avec le son.

> [!IMPORTANT]
> **C'est une solution de dépannage.** L'USB ne donne pas la qualité native de la cassette. Si vous pouvez utiliser la prise **DV / i.LINK (IEEE 1394, FireWire)**, préférez-la : elle copie le flux DV d'origine.

| | USB (ce projet) | DV / i.LINK (IEEE 1394) |
|---|---|---|
| Image source (PAL) | 640×288, compressée par le caméscope | 720×576, DV natif |
| Fichier obtenu | MP4 (H.264) étiré en 640×480 | DV AVI, sans perte par rapport à la cassette |
| Matériel | Câble USB | Carte FireWire et câble i.LINK 4 broches |
| Usage conseillé | Dépanner, visionner, partager | Archiver |

Ce n'est pas un pilote de webcam : il sert uniquement à récupérer ce qui se trouve sur une cassette.

## Compatibilité

- **Testé :** Sony DCR-HC23E (PAL), `USB\VID_054C&PID_00C0`, sous Windows 10.
- **Autres modèles Sony :** non testés. Le format USB peut être différent.

## Prérequis

- Visual Studio 2022 Community avec **Desktop development with C++**, un SDK Windows 10/11 et CMake (pour compiler l'outil)
- [FFmpeg](https://ffmpeg.org/) accessible dans le `PATH`
- Python 3 (commande `py`) avec Pillow : `py -3 -m pip install pillow`

## Installation

### 1. Compiler l'outil

```powershell
.\scripts\Build.ps1
```

### 2. Identifier le caméscope

Branchez le caméscope, passez-le en mode lecture (`PLAY/EDIT`), activez **USB Streaming** dans son menu, puis :

```powershell
.\scripts\Get-SonyUsbDevice.ps1
```

L'interface vidéo du DCR-HC23E est `USB\VID_054C&PID_00C0&MI_00`.

### 3. Associer WinUSB à l'interface vidéo

La méthode utilisée pour ce projet est [Zadig](https://zadig.akeo.ie/) : afficher tous les périphériques, choisir l'interface **`MI_00`** et installer **WinUSB**.

> [!WARNING]
> - Choisissez uniquement `MI_00`. L'interface `MI_01` transporte le son et doit garder le pilote audio de Microsoft.
> - WinUSB remplace le pilote lié à cette interface : un logiciel Sony qui l'utilisait ne fonctionnera plus. Créez d'abord un point de restauration.

Pour générer un paquet INF au lieu d'utiliser Zadig : `.\scripts\New-DriverPackage.ps1 -ProductId 00C0 -InterfaceNumber 00`. Ce paquet doit ensuite être signé.

## Enregistrer une cassette

1. Double-cliquez sur `SonyCassette-CLI.bat`.
2. Commencez par le **test de 10 secondes**.
3. Choisissez **Enregistrer une cassette**, puis indiquez la durée en secondes (3600 pour une heure) et un nom.
4. Lancez la lecture sur le caméscope.

Les fichiers arrivent dans `enregistrements` :

- `.mp4` : la vidéo avec le son ;
- `.raw` et `.wav` : les captures d'origine, à garder jusqu'à la vérification du MP4.

Voir aussi [ENREGISTRER.md](ENREGISTRER.md) pour la ligne de commande, et [NUMERISER_LA_CASSETTE.md](NUMERISER_LA_CASSETTE.md) pour la méthode DV / i.LINK et le retrait du pilote.

## Fonctionnement

1. `sony-usb-tool.exe` lit le flux vidéo sur l'interface `MI_00` et enregistre le son.
2. `tools/sony_raw_to_mp4.py` sépare les images, leur rend l'en-tête JPEG que le caméscope n'envoie pas, puis transmet le tout à FFmpeg.
3. FFmpeg réduit le bruit, corrige les couleurs et produit un MP4 à 25 images/s.

Pour explorer un autre appareil, `sony-usb-tool.exe list` et `sony-usb-tool.exe inspect` affichent ses interfaces et ses points d'accès USB.

## English summary

Windows tool to record MiniDV tapes from a Sony DCR-HC23E camcorder over plain USB, using WinUSB. It is a fallback: USB video is limited to 640×288 (PAL), so use DV / i.LINK (IEEE 1394, FireWire) whenever you can.

## Licence

[MIT](LICENSE). Projet indépendant, sans lien avec Sony.
