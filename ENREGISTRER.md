# Enregistrer une cassette Sony DCR-HC23E par USB

La méthode la plus simple est de double-cliquer sur `ENREGISTRER-CASSETTE.cmd`,
puis d'indiquer la durée et un nom.

Autre méthode, depuis PowerShell :

1. Allumer le caméscope en mode lecture et lancer la cassette.
2. Ouvrir PowerShell dans ce dossier.
3. Pour enregistrer 60 secondes :

```powershell
.\scripts\enregistrer-cassette.ps1 -DureeSecondes 60 -Nom "cassette-1"
```

Les fichiers sont placés dans `enregistrements` :

- le `.mp4` est la vidéo lisible avec le son ;
- le `.raw` est la capture USB originale, conservée comme sauvegarde.
- le `.wav` est la capture audio USB originale.

La vidéo USB Sony est une source compressée 640×288. Le MP4 est remis à
640×480 pour retrouver l'affichage 4:3 attendu par l'ancien pilote. Le mode
amélioré utilise 25 images/s, une compression JPEG plus fine et une correction
PAL/BT.601 des niveaux et des couleurs.

Pour une cassette de 60 minutes, utiliser `-DureeSecondes 3600`.

Ne pas supprimer les fichiers `.raw` et `.wav` avant d'avoir vérifié le MP4.
