<div align="center">

# FondAnime

**Des vidéos, des GIF et des images en fond d'écran, sans ralentir Windows.**

[![Télécharger](https://img.shields.io/badge/T%C3%A9l%C3%A9charger-FondAnime-6C5CE7?style=for-the-badge)](https://github.com/6c75636173/Simple_Animate_Wallpaper/releases/latest)

![Windows 10 et 11](https://img.shields.io/badge/Windows-10%20et%2011%20(64%20bits)-3D86FF)
![C++](https://img.shields.io/badge/C%2B%2B-natif-8B5CF6)
![Moins de 400 Ko](https://img.shields.io/badge/taille-moins%20de%20400%20Ko-F97316)
![Licence MIT](https://img.shields.io/badge/licence-MIT-22A35A)

<img src="docs/apercu.webp" alt="La bibliothèque de FondAnime, avec huit fonds d'exemple, ouverte sur un bureau" width="900">

</div>

<sub>Capture faite dans un environnement de test, avec des fonds d'exemple. Le cadre de la fenêtre est reproduit.</sub>

## Installation

1. Télécharger `FondAnime.exe` dans la [dernière version](https://github.com/6c75636173/Simple_Animate_Wallpaper/releases/latest) et le ranger dans un dossier où il restera.
2. Le lancer : un seul fichier, rien d'autre à installer.

L'appli n'est pas signée. Si Windows affiche un avertissement : « Informations complémentaires », puis « Exécuter quand même ».

## Utilisation

1. **+ Ajouter**, ou glisser des fichiers dans la fenêtre : ils sont copiés dans `Vidéos\FondAnime`.
2. Double-clic ou **Appliquer** pour afficher un fond, sur tous les écrans ou sur un seul (liste en haut de la fenêtre).
3. Fermer la fenêtre laisse le programme près de l'horloge : clic gauche pour la bibliothèque, clic droit pour le menu, dont **Quitter**.

**Supprimer** envoie le fond à la corbeille. **Démarrage** lance le programme à l'ouverture de session : ne plus déplacer l'exe ensuite, ou désactiver puis réactiver l'option.

| Raccourci | Action |
|---|---|
| **Ctrl + Alt + N** | Fond suivant, même fenêtre fermée |
| **Entrée** | Appliquer |
| **F2** | Renommer |
| **Suppr** | Supprimer |
| **Échap** | Fermer la fenêtre |

## Économie de ressources

La vidéo se met en **pause** quand les fenêtres cachent au moins 90 % du bureau, sur batterie, session verrouillée ou écran éteint. Après 30 s cachée, elle est déchargée de la mémoire. Le son est toujours coupé.

## Réglages

Tout est dans **Paramètres** :

- **Pause** : part du bureau cachée, délai avant de libérer la mémoire, batterie, et logiciels qui mettent toujours le fond en pause
- **Rotation** : toutes les 5 min, 15 min ou 1 h, dans l'ordre ou au hasard, avec tous les fonds ou les **★ Favoris**
- **Fonds spéciaux** : un pour le jour (8 h à 20 h), un pour la nuit, un sur batterie
- **Affichage** : remplir ou ajuster, avec ou sans fondu entre deux fonds

## Formats

MP4, M4V, MOV, WMV, MKV, WebM, GIF, JPG et PNG, selon les codecs installés. Conseillé pour une vidéo : H.264, à la résolution de l'écran, 30 images/s.

## Limites

8 écrans maximum.

## Compiler

Avec MinGW-w64, sous Windows ou Linux :

```sh
sh build.sh
```

`mfmediaengine.h` vient de [mingw-w64](https://www.mingw-w64.org) : il est fourni ici parce que toutes les versions ne l'incluent pas.

## Licence

[MIT](LICENSE). [Nouveautés](CHANGELOG.md).
