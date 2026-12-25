# Numériser une cassette MiniDV avec le DCR-HC23E

## Conclusion pour ce PC

Le disque Sony dans `G:` est lisible. C'est son lanceur de 2005 qui est incompatible avec Windows 10. Le paquet contient un « Sony USB Driver » prévu pour Windows 2000/XP et plusieurs anciens pilotes noyau (`sonyhcb.sys`, `sonyhcc.sys`, `sonyhcs.sys`). Il ne faut pas forcer leur installation sous Windows 10 64 bits.

Le manuel français du disque indique lui-même que la connexion **i.LINK est idéale pour copier l'image et le son d'une cassette**. Ce PC ne possède actuellement aucun contrôleur IEEE-1394 détecté.

## Méthode recommandée : DV/i.LINK

Matériel nécessaire :

1. une carte PCIe FireWire/IEEE-1394 avec chipset Texas Instruments, si le PC est une tour avec un port PCIe libre ;
2. un câble i.LINK **4 broches côté caméscope**, avec 6 ou 9 broches côté carte selon son connecteur ;
3. un logiciel de capture DV, par exemple WinDV, ScenalyzerLive ou une application compatible DV/AV-C.

Procédure :

1. éteindre le caméscope avant de brancher le câble FireWire ;
2. brancher la prise `DV OUT`/i.LINK du DCR-HC23E à la carte ;
3. placer le caméscope en mode `PLAY/EDIT` ;
4. ouvrir le logiciel de capture et choisir le périphérique DV Sony/Microsoft ;
5. enregistrer en **DV AVI type 2**, PAL 720×576 à 25 i/s ;
6. conserver ce fichier comme master, puis créer éventuellement une copie H.264/H.265 avec FFmpeg.

Une cassette de 60 minutes occupe environ 13 Go en DV. La capture dure en temps réel.

Important : les adaptateurs USB-vers-FireWire passifs ne convertissent pas le protocole et ne fonctionnent pas pour ce besoin.

## Méthode USB expérimentale

Elle reste possible pour rechercher le format Sony, mais sa qualité sera inférieure au DV natif. Pour poursuivre :

1. brancher la caméra en USB ;
2. la placer en `PLAY/EDIT` ;
3. dans son menu, activer `TRANSF.USB`/USB Streaming ;
4. exécuter `scripts\Get-SonyUsbDevice.ps1` ;
5. conserver l'identifiant complet affiché, notamment `VID_054C`, `PID_xxxx` et un éventuel `MI_xx`.

Le pilote WinUSB de ce dépôt pourra alors être limité au bon périphérique. Il faudra ensuite analyser les commandes USB propriétaires et identifier le codec avant de produire un fichier vidéo exploitable.

### Appareil identifié le 13 septembre 2026

- périphérique composite : `USB\VID_054C&PID_00C0` ;
- vidéo propriétaire sans pilote : `USB\VID_054C&PID_00C0&MI_00` ;
- audio USB standard fonctionnel : `USB\VID_054C&PID_00C0&MI_01` (`usbaudio`).

L'INF expérimental cible exclusivement `MI_00` afin de conserver le son sur `MI_01`.

### Pilote WinUSB installé et retour arrière

Zadig 2.9 a installé WinUSB sur `MI_00` sous le nom publié `oem130.inf`. Après installation, l'interface vidéo est démarrée et l'interface audio `MI_01` utilise toujours `wdma_usb.inf` de Microsoft.

Pour revenir exactement à l'état initial, ouvrir un terminal administrateur et exécuter :

```powershell
pnputil /delete-driver oem130.inf /uninstall
```

Débrancher puis rebrancher ensuite le caméscope. `MI_00` réapparaîtra avec « pilote indisponible », comme avant l'installation, tandis que le pilote audio restera inchangé.

Ne pas exécuter cette commande pendant une capture et vérifier préalablement que `oem130.inf` désigne toujours le paquet libwdi de `USB\VID_054C&PID_00C0&MI_00`.

## Contenu utile du disque Sony

- Guide français : `G:\FirstStepGuide\FR\FirstStepGuide\index.html`
- Pilote historique : `G:\Driver` (Windows 2000/XP seulement)
- Logiciel Picture Package : `G:\PPackage` (ancien et non recommandé sur Windows 10)

Le disque n'est donc pas défectueux : Windows bloque ou échoue sur ses exécutables anciens.
