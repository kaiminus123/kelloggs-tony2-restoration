# Invasion au pays de Kellogg's (1999)

Restauration pour Windows 10/11 d'un jeu de plateforme PC offert dans des boîtes de
céréales, développé par Rauser Advertainment. Version française du CD.

![Tony dans le premier niveau](docs/screenshot.png)

## Jouer

Télécharger le dépôt, puis double-cliquer sur **`Play.bat`**. Il n'y a rien à installer
et aucun droit administrateur n'est nécessaire.

- `Play without videos.bat` va directement à l'écran-titre.
- `Entrée` passe une vidéo et valide dans les menus, `Échap` met en pause.
- Le personnage se déplace avec les flèches ou avec `Z` `Q` `S` `D` (`W` `A` `S` `D` sur un
  clavier QWERTY).
- `F11` fait passer le jeu sur l'écran suivant ; ce choix est gardé pour les prochaines fois.
- **Options > Supersmooth mode** fait passer l'affichage d'environ 36 à 60 images par seconde.
- Les réglages et les parties sont enregistrés dans le registre, sous
  `HKEY_CURRENT_USER\Software\Kellogg\NewAdventures`.

## Ce qui empêchait le jeu de fonctionner

| Problème | Solution |
|---|---|
| L'installeur est un programme 16 bits, que Windows 64 bits ne lance plus. | Le jeu est fourni déjà installé. |
| En 640×480, le jeu efface 40 lignes après la fin de l'écran et plante au démarrage. C'est un bug d'origine, sans effet sous Windows 98. | Corrigé dans `Tony2.exe`. |
| La langue était choisie par l'installeur ; sans elle, les menus sont vides. | Français par défaut. |
| Les réglages et sauvegardes vont dans `HKEY_LOCAL_MACHINE`, réservé à l'administrateur. | Redirigés vers `HKEY_CURRENT_USER`. |
| Le menu « Intro » n'affiche rien, et la vidéo de fin (après le niveau 18) non plus : la vidéo démarre avant que la touche Entrée soit relâchée, ce qui la coupe. | Le jeu attend le relâchement de la touche. |
| Le jeu plante au hasard en pleine partie : il garde les adresses d'images que Windows a déplacées en mémoire, ce que Windows 98 ne faisait pas. | Les images restent à leur place. |
| Le mode 16 bits n'est plus qu'émulé, et l'image est corrompue après un Alt+Tab. | `ddraw.dll` affiche le jeu à la résolution du bureau. |
| L'image saccade sur certains écrans : le jeu ne produit que 36 images par seconde, trop peu pour FreeSync, et Windows en saute sur un deuxième écran. | `ddraw.dll` renvoie chaque image plusieurs fois, environ 144 fois par seconde. |

## Contenu du dépôt

| Chemin | Rôle |
|---|---|
| `game/` | Le jeu prêt à jouer. Seul `Tony2.exe` diffère du CD ; `ddraw.dll` est ajouté. |
| `original/Tony2-CD.7z` | Image ISO complète et intacte du CD (à ouvrir avec 7-Zip). |
| `original/Tony2.exe` | L'exécutable d'origine, non modifié. |
| `tools/patch.ps1` | Refait `game/Tony2.exe` à partir de l'original ; chaque octet modifié y est expliqué. |
| `src/ddraw/` | Code source de `ddraw.dll` et script de compilation (LLVM suffit). |

SHA-256 de l'ISO : `f99966d69df8e88701cfd2c918f447923bae994618f638a98a780efaf306f42f`

## Codes de triche

À taper pendant un niveau. `opensesame` donne les trois clés. L'exécutable contient aussi
`imsostrong`, `gimmespeed`, `warpme` et `warp99`, dont l'effet reste à documenter.

## Droits

Le jeu, ses personnages et ses marques appartiennent à leurs propriétaires respectifs
(Kellogg's, Rauser Advertainment). Ce dépôt est un projet de préservation, non commercial
et sans lien avec eux.
