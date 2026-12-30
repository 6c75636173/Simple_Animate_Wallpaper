# FondAnime

Fond d'écran vidéo léger pour Windows 10 et 11.

## Utilisation
1. Lancer `FondAnime.exe` (SmartScreen : « Informations complémentaires » puis « Exécuter quand même »).
2. **Ajouter…** copie les vidéos dans `Vidéos\FondAnime`.
3. Double-clic ou **Appliquer** pour afficher un fond.
4. Fermer la fenêtre laisse le programme près de l'horloge : clic gauche pour la bibliothèque, clic droit pour le menu (dont **Quitter**).

**Supprimer** envoie la vidéo à la corbeille. **Démarrage auto** lance le programme à l'ouverture de session : ne plus déplacer l'exe ensuite (sinon, décocher puis recocher).

## Économie de ressources
Pause si les fenêtres cachent au moins 90 % du bureau, sur batterie, session verrouillée ou écran éteint. Son coupé. Après 30 s cachée, la vidéo est déchargée de la mémoire.

Ces réglages se changent dans **Paramètres**.

## Bibliothèque
Glisser des vidéos dans la fenêtre pour les ajouter. **★ Favori**, **Renommer** et la recherche gèrent la liste. La rotation se règle dans **Paramètres**. **Ctrl+Alt+N** passe au fond suivant.

## Formats
JPG, PNG, GIF, MP4, M4V, MOV, WMV (selon les codecs installés). Conseillé : H.264, résolution de l'écran, 30 images/s.

## Limites
8 écrans maximum (choix dans la liste en haut de la fenêtre).

## Compilation (MinGW-w64)
Nécessite `mfmediaengine.h` (dépôt mingw-w64) à côté des sources si votre version ne le fournit pas.

    windres app.rc app.o
    g++ -Os -s -static -municode -mwindows -I. fond.cpp app.o -o FondAnime.exe -lmfplat -lmfuuid -ld3d11 -ldxguid -lole32 -loleaut32 -lshell32 -lcomdlg32 -lwtsapi32 -ldwmapi -ladvapi32 -luser32 -lgdi32 -luuid -lcomctl32 -luxtheme -lshlwapi -lgdiplus
