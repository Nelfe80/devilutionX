# DevilutionX NelfePlay — core libretro expérimental

**Version modifiée de DevilutionX.** Ce fork ajoute un frontend libretro et un
transport réseau pour les sessions NelfePlay de deux à quatre joueurs. Le moteur
conserve le gameplay, la sélection des personnages, les sauvegardes et le
protocole de jeu de DevilutionX. Chaque borne affiche sa propre vue et contrôle
son propre personnage.

La branche de développement est `nelfeplay-netplay`. Le core s'appelle
`devilutionx_nelfeplay_libretro` ; il s'installe à côté des autres cores.

## Fichiers nécessaires

Pour **Diablo de base**, `DIABDAT.MPQ` est le seul fichier à extraire de son
exemplaire du jeu original. On ne lance ni `Diablo.exe`, ni Windows 95/98.
Le moteur et ses ressources propres sont également nécessaires : ils sont
fournis séparément du contenu commercial.

| Élément | Nécessaire pour | Provenance |
|---|---|---|
| `DIABDAT.MPQ` | Jeu complet Diablo | CD ou installation personnelle du jeu, notamment GOG |
| DLL/so du core | Exécution dans RetroArch | Compilation de ce fork |
| Dossier `assets` correspondant à la compilation | Interface, polices, scripts et données de DevilutionX | Ressources du dépôt, livrées avec le core |
| `hellfire.mpq`, `hfmonk.mpq`, `hfmusic.mpq`, `hfvoice.mpq` | Extension Hellfire uniquement, en plus de `DIABDAT.MPQ` | Installation personnelle de Hellfire |
| `fonts.mpq` | Polices supplémentaires, notamment chinois, japonais et coréen | Projet DevilutionX |

Le core n'inclut aucun MPQ commercial. **Cette intégration exige le dossier
`assets` décompressé** ; le seul `devilutionx.mpq` utilisé par d'autres versions de
DevilutionX ne le remplace pas. Un ancien `devilutionx.mpq` présent dans les
chemins de données peut prendre priorité sur certaines ressources et provoquer
des erreurs : ne pas mélanger les versions. La documentation amont des ressources est dans
[`installing.md`](installing.md) et leur copie est définie par
[`CMake/Assets.cmake`](../CMake/Assets.cmake).

`spawn.mpq` est le contenu de démonstration ; il ne remplace pas le jeu complet.
Une validation avec la démonstration ne prouve pas le fonctionnement de tous les
niveaux de Diablo ni celui de Hellfire.

## Installation de test dans RetroBat

Utiliser des RetroArch et cores de même architecture, normalement **Windows x64**.
Fermer RetroArch avant de copier ses fichiers.

| Fichier ou dossier | Destination habituelle |
|---|---|
| `devilutionx_nelfeplay_libretro.dll` | `C:\RetroBat\emulators\retroarch\cores\` |
| `devilutionx_nelfeplay_libretro.info` | `C:\RetroBat\emulators\retroarch\info\` |
| Contenu du dossier `assets` livré | `C:\RetroBat\bios\devilutionx\assets\` |
| `DIABDAT.MPQ` | Dossier personnel du jeu sélectionné avec « Charger du contenu » |
| MPQ Hellfire facultatifs | Même dossier que `DIABDAT.MPQ` |

Le chemin `bios` ci-dessus correspond au **dossier système** choisi par RetroArch.
S'il a été changé, utiliser ce dossier réel. Conserver toute l'arborescence
interne des ressources. Charger `DIABDAT.MPQ` avec le core NelfePlay.

Cette installation du core ne modifie pas à elle seule les menus d'EmulationStation
ni le catalogue de production NelfePlay. La déclaration d'un jeu dans ce catalogue
et le routage d'emulatorLauncher restent une étape d'intégration distincte.

## Options et contrôles

| Option du core | Valeurs | Effet |
|---|---|---|
| `devilutionx_nelfeplay_mode` | `diablo`, `hellfire` | Jeu de base ou extension ; demande un nouveau lancement |
| `devilutionx_nelfeplay_netplay` | `enabled`, `disabled` | Transport RetroArch Netpacket ; activé par défaut |
| `devilutionx_nelfeplay_checkpoint` | `none`, `save`, `resume` | Sauvegarde ou reprise coordonnée, demandée par l’hôte ; voir ci-dessous |

Chaque borne utilise **son port RetroPad 1** — index `0` dans l'API libretro —
même si elle représente le deuxième, troisième ou quatrième participant réseau.
Le numéro d'un client réseau n'est pas le numéro de sa manette locale.
Le stick de la borne est présenté comme une croix directionnelle ; la navigation
et les actions emploient les contrôles de manette du moteur.

Le tableau décrit les réglages de manette par défaut de DevilutionX, avant
remappage dans ses options. Les lettres sont celles du **RetroPad** : elles peuvent
différer des inscriptions physiques de la borne.

| Contrôle RetroPad | Action en jeu |
|---|---|
| Croix directionnelle / stick gauche | Déplacer le personnage et naviguer |
| `A` | Attaquer, parler, manipuler un objet d'inventaire |
| `B` | Fermer une fenêtre ou ouvrir la sélection rapide de sorts ; valider dans les menus d'accueil |
| `X` | Ouvrir une porte ou un coffre, ramasser un objet |
| `Y` | Lancer le sort actif |
| `L` / `R` | Potion de vie / de mana |
| `L2` / `R2` | Fiche du personnage / inventaire |
| `L3` | Carte automatique |
| Maintenir `Start` | Navigation vers les fenêtres du jeu |
| Maintenir `Select` | Raccourcis de sorts et actions modifiées |
| `Select` + `Start` | Menu du jeu |
| `Select` + `L2` / `R2` | Journal des quêtes / livre de sorts |

Une borne à six boutons peut affecter `A`, `B`, `X`, `Y`, `L` et `R` à ses six
boutons d'action, puis utiliser le navigateur accessible avec `Start` pour les
fenêtres du jeu. L'affectation de `Start` et `Select` doit rester disponible.
Quand la création de personnage est pilotée à la manette, DevilutionX propose
un nom prérempli que l'on peut valider avec les boutons. Un nom personnalisé
nécessite un clavier ; le core transmet les événements clavier de RetroArch.

Le frontend utilise un rendu logiciel 640 × 480 et une sortie sonore stéréo
44 100 Hz. Il ne crée pas une fenêtre de jeu indépendante de RetroArch.

## Une partie à quatre

1. Installer **la même compilation** du core et les mêmes ressources sur les
   quatre machines ; charger la même édition du jeu, avec le même mode
   Diablo/Hellfire.
2. Créer une session Netplay RetroArch sur l'hôte. Les trois autres machines
   rejoignent cette session par l'adresse directe ou le relais RetroArch.
3. Utiliser le mode multijoueur et le fournisseur RetroArch/NelfePlay dans les
   menus de Diablo. Chaque participant sélectionne son propre personnage.
4. L'hôte crée la partie de jeu ; les invités la rejoignent depuis leurs menus.
5. Vérifier que chacun déplace un personnage distinct, voit les trois autres,
   échange des actions et conserve sa propre progression.

La connexion à la session **RetroArch** et l'entrée dans la partie **Diablo** sont
deux étapes distinctes. Les événements du transport ne doivent pas inventer des
personnages ni détourner la sauvegarde de l'hôte vers ses invités.

Commencer la recette par une connexion directe entre machines, puis répéter via
le relais effectivement utilisé par NelfePlay. Une connexion au lobby ne suffit
pas à valider une partie à quatre.

## Sauvegardes et limites de session

Les fichiers natifs de personnage sont enregistrés séparément sur chaque borne,
sous le dossier de sauvegardes que fournit RetroArch :

- `devilutionx-nelfeplay/diablo/` pour le jeu de base ;
- `devilutionx-nelfeplay/hellfire/` pour l'extension.

Pour plusieurs utilisateurs sur la même borne, NelfePlay doit fournir le dossier
de sauvegardes du **bon compte** avant le lancement. Le core ne sait pas identifier
un compte NelfePlay à partir d'une manette. L'isolation des dossiers évite de
remplacer le personnage d'un autre utilisateur.

### Checkpoint de campagne coordonné

Le core ajoute une sauvegarde de groupe, distincte des fichiers natifs de
personnage et de l’API de savestates RetroArch. Cette implémentation accepte **deux à
quatre joueurs**, avec l’hôte en première place et les autres places occupées
sans trou. Elle suspend la campagne depuis la ville pour la reprendre dans une
nouvelle session réseau.

**Conditions :** tous les participants doivent être vivants, immobiles en ville,
sans objet tenu ni action en attente. Fermer l’inventaire, les boutiques, le
coffre, les dialogues et menus du jeu. Les échanges d’objets et l’arrivée de
nouveaux joueurs doivent être terminés. Les sorts encore actifs, à l’exception
des portails de retour en ville, empêchent le checkpoint.

Pour enregistrer :

1. Réunir le groupe en ville et satisfaire ces conditions sur toutes les bornes.
2. Sur l’hôte, choisir `save` pour l’option
   `devilutionx_nelfeplay_checkpoint`, puis fermer le menu rapide de RetroArch.
3. Attendre le message de réussite de la sauvegarde de groupe. Les entrées sont
   bloquées pendant la coordination ; chaque moteur s’arrête au même tour,
   termine ses échanges en attente, écrit sa partie du checkpoint et la vérifie.
4. Replacer l’option sur `none` avant de redemander `save` plus tard : l’action
   est déclenchée par le **changement de valeur**, pas en permanence.

Pour reprendre :

1. Relancer RetroArch sur chaque borne et recréer la session Netplay avec la
   **même release du core, les mêmes fichiers de jeu et le même mode de quêtes**.
2. Sélectionner les mêmes personnages dans les **mêmes places**. L’hôte crée une
   nouvelle partie native et les invités la rejoignent ; attendre tout le groupe
   en ville avec les menus fermés.
3. Sur l’hôte, sélectionner `resume`, fermer le menu rapide de RetroArch et
   attendre le message de réussite. L’hôte choisit son dernier checkpoint
   confirmé ; chaque invité doit posséder sa propre partie de ce checkpoint.
4. Replacer l’option sur `none` avant une autre demande identique.

L’identité du groupe repose sur les places, noms et classes des personnages ;
elle ne remplace pas l’identification des comptes NelfePlay. La reprise vérifie
également les empreintes des fichiers de jeu, l’édition, la release, le manifeste
commun et les fichiers de chaque place. Un fichier manquant, modifié ou issu
d’une autre sauvegarde provoque un refus.

| État conservé par le checkpoint | Contenu |
|---|---|
| Personnages et places | Enregistrements natifs des joueurs actifs, positions en ville, caractéristiques, expérience, sorts, inventaires, ceintures, équipement et raccourcis |
| Campagne | Graines des niveaux et état du générateur aléatoire, quêtes, portails, objets et monstres des niveaux déjà visités selon les deltas multijoueurs du moteur |
| Ville | Objets au sol et état natif de la scène de ville |
| Exploration locale | Cartes découvertes de chaque joueur, conservées sur sa borne |
| Coffre | Or, objets, pages et disposition du coffre local du mode multijoueur |
| Marchands | Stocks de Griswold, Pepin, Adria et Wirt, tous les objets premium et niveaux des stocks |

Le checkpoint ne capture pas une image de toute la mémoire du processus. Les
animations, interfaces ouvertes, transactions de boutique et échanges réseau
intermédiaires ne sont pas rejoués. La restriction à une ville au repos évite de
reprendre au milieu d’un combat ou d’un transfert d’objet. Le format est lié à
cette release du moteur ; aucune migration de checkpoint entre versions n’est
annoncée.

### Fichiers et comportement en cas d’échec

Chaque borne écrit sous son dossier de sauvegardes de l’édition active :

```text
checkpoints/<identifiant>/seat-N/native.sv
checkpoints/<identifiant>/seat-N/delta.bin
checkpoints/<identifiant>/seat-N/metadata.bin
checkpoints/<identifiant>/seat-N/manifest.bin
checkpoints/latest-seat-N
```

`N` va de `0` à `3`. `native.sv` contient les enregistrements natifs et les
extensions joueurs/marchands ; `delta.bin` contient les deltas du monde et
l’exploration locale ; `metadata.bin` contient les paramètres et le tour de la
campagne. Le manifeste commun associe les empreintes SHA-256 des parties du
groupe. Un nouveau checkpoint utilise un nouvel identifiant ; les données du
checkpoint précédent ne sont pas écrasées pendant sa préparation.

Le format de checkpoint actuel est **2**. `native.sv` est une composante interne
qui conserve les identifiants d’objets du moteur ; son chargement exige le routage
et le marqueur de format du checkpoint. Conserver ce fichier dans son bundle :
le renommer en sauvegarde ordinaire de personnage (`multi_0.sv`, par exemple)
ne produit pas un fichier natif interchangeable. Les checkpoints des prototypes
au format 1 sont refusés ; créer un nouveau checkpoint avec cette release.

**Une copie du dossier de l’hôte seul ne sauvegarde pas tout le groupe.** Les
fichiers locaux des autres places sont nécessaires. Le transport réseau transmet
les messages de coordination et les empreintes, pas les sauvegardes des autres
bornes. Pour sauvegarder ou déplacer une campagne, conserver les dossiers de
checkpoint de chaque participant avec les comptes correspondants. La
synchronisation vers un stockage central NelfePlay n’est pas incluse.

Une erreur avant la phase d’application annule l’opération et conserve le
checkpoint précédemment sélectionné. Une reprise ne permet pas de continuer si
un joueur a déjà appliqué son snapshot et qu’un autre échoue : la session se
ferme, les écritures natives de personnages/coffres restent bloquées, et il faut
relancer le groupe. Une fermeture pendant cette phase ne doit pas sauvegarder un
mélange de campagne restaurée et de nouvelle partie. Les écritures natives
ordinaires reprennent après la confirmation du groupe.

### Limites générales

Ce core n’annonce pas les fonctionnalités suivantes :

- savestates RetroArch, retour arrière ou runahead ;
- replays BSV déterministes reproduisant les quatre joueurs ;
- spectateur passif ou mosaïque de quatre écrans ;
- migration d'hôte et reprise transparente d'une session après déconnexion.

**Une seule exécution du moteur est admise par chargement du module du core.**
Après avoir démarré le jeu, fermer complètement RetroArch et le relancer pour une
nouvelle session. Le moteur amont conserve certains objets globaux et sa
configuration en cache. Le frontend refuse un second chargement après cette
première exécution et demande un redémarrage lors d'un reset.

Sur une fermeture normale, le worker du jeu arrête son thread réseau, sauvegarde
le personnage multijoueur actif, libère la partie et rend le contrôle au frontend.
Les sorties explicites par `diablo_quit()` et les dialogues d'erreur
`app_fatal()` / `ErrDlg()` sont redirigés vers le frontend, sans appel à `exit()`
pour arrêter RetroArch. Un personnage n'est pas resauvegardé par ce chemin
d'erreur afin de ne pas écraser sa dernière version valide. Cela ne démontre pas
l'interception de tous les arrêts internes aux bibliothèques : un panic Lua non
protégé reste notamment un cas non récupéré par cette alpha.

## Architecture

Contrairement aux cores mGBA Splitscreen et Beetle NGP Link de NelfePlay, ce core
n'exécute pas quatre copies complètes du jeu sur chaque borne. Il exécute **un
moteur par borne**, avec les échanges natifs du jeu transportés par l'interface
`RETRO_ENVIRONMENT_SET_NETPACKET_INTERFACE` de libretro.

Cette architecture suit le principe du fork PPSSPP Netpacket de NelfePlay :

- le frontend conserve la responsabilité du lobby, de la connexion et du relais ;
- le moteur conserve la responsabilité des personnages et de la partie ;
- le thread du jeu et ses workers ne doivent jamais appeler les callbacks du
  frontend directement : les échanges passent par des files ;
- les callbacks libretro sont exécutés sur le thread du frontend ;
- les identifiants de clients réseau sont associés à au plus quatre participants ;
- le protocole et les tailles des messages doivent être validés à la réception.

Le rendu, le son et les entrées sont adaptés au frontend libretro. Une SDL statique
privée fournit les services attendus par le moteur ; elle ne doit pas exporter ses
symboles ou partager son état avec la SDL de RetroArch. Cela est particulièrement
important pour que son nettoyage SDL ne ferme pas la vidéo ou l'audio du frontend.

## Télémétrie APIExpose — ABI 2

Un instantané **en lecture seule**, de 512 octets, est déclaré dans la carte mémoire
libretro à l'adresse `0x00000000`. Il sert à lire l'état de la partie ; écrire dans
cette copie ne modifie pas le jeu. Les entiers sont little-endian.

| Décalage | Type / taille | Signification |
|---:|---|---|
| `0` | 4 octets | Signature ASCII `NPDX` |
| `4` | `u16` | Version d’ABI : `2` |
| `6` | `u16` | Taille : `512` |
| `8` | `u32` | Drapeaux : en cours `1`, multijoueur `2`, transport actif `4`, Hellfire `8` |
| `12` | `u32` | Identifiant du joueur local dans le moteur |
| `16` | `u32` | Masque des personnages actifs, bits 0 à 3 |
| `20` | `u32` | Numéro de mise à jour de l'instantané |
| `24` | `u32` | Statut du checkpoint, voir ci-dessous |
| `28` | `u32` | Tour associé au checkpoint ou à sa barrière |
| `32 + n × 56` | 56 octets | Personnage `n`, pour `n` de 0 à 3 |
| `256` | ASCII, 32 octets | Identifiant hexadécimal du checkpoint ; lire une longueur fixe de 32 octets |
| `288` | 4 octets | Réservés |
| `292` | `u32` | Compteur local d’opérations réussies |
| `296` | `u32` | Tour courant du moteur |
| `300` | `u32` | Empreinte de diagnostic FNV-32 de l’inventaire local |
| `304` | `u32` | Nombre d’objets au sol dans le niveau courant |
| `308` | `u32` | Empreinte de diagnostic FNV-32 des objets au sol |
| `312` | `u32` | Or du personnage local |
| `316` | `u32` | Or du coffre local |
| `320` | `u32` | Nombre d’objets dans le coffre local |
| `324` | `u32` | Empreinte de diagnostic FNV-32 du coffre |
| `328` | `u32` | Empreinte de diagnostic FNV-32 des marchands |
| `332` | `u32` | Expérience du personnage local |
| `336` | `u32` | Empreinte de diagnostic FNV-32 des quêtes |
| `340` | 172 octets | Réservés |

Les statuts de checkpoint sont `0` (aucune opération), `1` (coordination),
`2` (barrière atteinte), `3` (écriture du snapshot local), `4` (sauvegarde
confirmée), `5` (application d’une reprise), `6` (reprise confirmée), `7`
(annulation avant application) et `8` (échec après le début de l’application,
fermeture requise). Les valeurs finales restent visibles jusqu’à la demande
suivante. Les empreintes FNV servent à comparer des états pendant la recette ;
elles ne remplacent ni les SHA-256 des fichiers ni une validation complète du
monde.

Chaque enregistrement de personnage contient :

| Décalage relatif | Type / taille | Signification |
|---:|---|---|
| `0` | UTF-8, 32 octets | Nom du personnage, terminé par zéro |
| `32` | `u8` | Personnage actif |
| `33` | `u8` | Niveau du personnage |
| `34` | `u8` | Niveau du donjon |
| `35` | `u8` | Classe selon l'énumération du moteur |
| `36` | `i16` | Coordonnée X |
| `38` | `i16` | Coordonnée Y |
| `40` | `i32` | Points de vie courants, valeur native |
| `44` | `i32` | Points de vie maximum, valeur native |
| `48` | `i32` | Mana courant, valeur native |
| `52` | `i32` | Mana maximum, valeur native |

Les valeurs natives de vie et de mana sont en virgule fixe : **diviser par 64**
pour obtenir la quantité affichée. Les identifiants de personnage ne sont pas
forcément les places de la gameroom NelfePlay : conserver explicitement cette
association au niveau de la session.

Ce bloc est une interface de lecture du jeu, pas une preuve antitriche ni une
soumission certifiée au World Scoring.

## Raccordement au catalogue NelfePlay

Le catalogue actuel accepte un nom de core, des `options` communes et des
`seat_options` locales. Le frontend `MultiplayerLaunchPlan` remplace `{players}`
et `{seat}` dans les valeurs. Les autres forks utilisent déjà ces mécanismes.

Pour les premiers essais, conserver le niveau `classique` : menus natifs,
aucun départ préparé par savestate, aucun résultat compétitif présenté comme
certifié. Ne pas ajouter de bloc `spectator` : le spectateur caché existant de
NelfePlay crée un client RetroArch supplémentaire et ne doit pas occuper une place
Diablo.

Le core peut emprunter les arguments de lancement hôte/invité, le lobby et le
relais RetroArch existants. La prise en compte du jeu par le catalogue nécessite
des empreintes de contenu réelles, calculées sur les fichiers autorisés pour la
recette ; aucun hash de jeu n'est inventé dans ce document.

Références d'intégration :

- [PPSSPP NelfePlay, documentation Netpacket](https://github.com/Nelfe80/ppsspp/blob/nelfeplay-netplay/libretro/README_NETPLAY.md)
- [Catalogue Multiplayer](https://github.com/Nelfe80/RetroBat-DataPack/blob/main/multiplayer/catalogue.json)
- [Plan de lancement APIExpose](https://github.com/Nelfe80/RetroBat-APIExpose/blob/main/src/RetroBat.Api/Multiplayer/MultiplayerLaunchPlan.cs)
- [Build RetroArch 1.22.2 NelfePlay](https://github.com/Nelfe80/RetroArch/blob/nelfeplay/1.22.2-lot3/pkg/nelfeplay/LISEZMOI.md)

## Compilation

Les prérequis, commandes Linux et Windows x64, options CMake et fichiers produits
sont détaillés dans [`Packaging/libretro/BUILD.md`](../Packaging/libretro/BUILD.md).
Le workflow de la branche prépare les cores, leurs métadonnées, les ressources
et les notices de licence.

## Recette et statut

La release `1.6.0-dev-nelfeplay.2` a réussi le scénario complet de checkpoint
avec quatre processus réels du core Linux : sauvegarde au même tour, arrêt des
quatre processus, nouveau réseau, refus collectif d’un fichier invité corrompu,
puis reprise et poursuite du jeu. Les inventaires, la massue déposée au sol,
les positions et les empreintes des marchands ont retrouvé leurs valeurs
sauvegardées. La recette utilise la démonstration `spawn.mpq` en ville et un
frontend libretro de test. Le détail, les empreintes des binaires et les rapports
bruts sont dans [VALIDATION_NELFEPLAY.md](VALIDATION_NELFEPLAY.md).

Le codec canonique des deltas est testé directement avec le code de `msg.cpp` :
aller-retour, indépendance de l’ordre des tables de hachage, absence de mutation
pendant la capture, rejet des troncatures et données incohérentes, et absence de
modification du monde en cas de rejet. Exécution depuis le dépôt, avec une
compilation Linux déjà configurée et `compile_commands.json` disponible :

```sh
python3 test/nelfeplay/run_delta_test.py --build-dir ../build-linux
python3 test/nelfeplay/run_delta_test.py --build-dir ../build-linux --sanitize
python3 test/nelfeplay/run_item_test.py --build-dir ../build-linux
```

Le test du codec d’objets utilise les fonctions natives de sérialisation et le
chiffrement des sauvegardes. Il couvre les 168 identifiants du moteur dans les
profils jeu complet/démonstration et Diablo/Hellfire, avec une régression dédiée
au parchemin de Phasing. Les archives de checkpoint portent un marqueur de
format obligatoire et conservent les identifiants actuels ; la conversion
historique des sauvegardes natives ordinaires reste inchangée.

Les tests de transport sans données du jeu vérifient le protocole et les limites
de ressources. Les tests qui chargent réellement le core vérifient son ABI et
son cycle de vie. La recette de quatre personnages dans le jeu doit vérifier en
plus le déplacement, le combat, les changements de niveau, la déconnexion et les
sauvegardes. Pour le checkpoint, il faut vérifier l’arrêt des quatre processus,
leur relancement, la reprise des quatre parties du bundle et la comparaison des
inventaires, objets au sol, coffres, marchands, quêtes et niveaux visités. Il faut
aussi provoquer une partie manquante/corrompue et une déconnexion pendant
l’opération. Un test du codec seul ne valide pas cette reprise dans le jeu.

Consulter le compte rendu livré avec la compilation pour savoir quels tests ont
été exécutés et leurs résultats. En l'absence de preuve de recette à quatre dans
le jeu complet et via le relais cible, considérer la compilation comme une
**alpha de développement**.

## Licence et ressources

Le moteur de cette révision est sous **Sustainable Use License 1.0** : lire
[`LICENSE.md`](../LICENSE.md). Ses conditions autorisent notamment les
modifications pour les usages qu'elle décrit et encadrent la redistribution,
limitée à des fins non commerciales et gratuite. Ce n'est pas une autorisation
générale d'exploitation commerciale du moteur dans un réseau de bornes.

Cette notice identifie explicitement la version modifiée. Toute redistribution
doit conserver la licence du moteur ainsi que les notices applicables aux
bibliothèques et aux ressources embarquées. Les données commerciales de Diablo
et Hellfire ne font pas partie de cette distribution.
