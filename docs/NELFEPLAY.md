# DevilutionX NelfePlay — core libretro expérimental

**Version modifiée de DevilutionX.** Ce fork ajoute un frontend libretro et un
transport réseau pour les sessions NelfePlay de deux à quatre joueurs, des états
sérialisés en mémoire, une sauvegarde coordonnée et des vues de replay/spectateur. Le moteur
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
| `devilutionx_nelfeplay_session` | `play`, `replay`, `observer` | Jeu, lecture du dernier replay ou spectateur ; nouveau lancement requis |
| `devilutionx_nelfeplay_view` | `player1` à `player4` | Place native à observer ; nouveau lancement requis |
| `devilutionx_nelfeplay_recording` | `off`, `on` | Enregistre la vue locale dans un journal `.npr` avec le son ; modifiable en jeu |
| `devilutionx_nelfeplay_party` | `manual`, `auto` | Entrée automatique : l'hôte crée la partie, les invités la rejoignent, sans menus ; nouveau lancement requis |
| `devilutionx_nelfeplay_players` | `2` à `4` | Nombre de joueurs attendus par l'hôte en entrée automatique |
| `devilutionx_nelfeplay_seat` | `1` à `4` | Place de la machine dans le groupe (place de la salle NelfePlay) |
| `devilutionx_nelfeplay_class` | `ask`, `warrior`, `rogue`, `sorcerer`, `monk`, `bard`, `barbarian` | Classe d'un héros neuf ; `ask` affiche seulement la liste des classes |
| `devilutionx_nelfeplay_difficulty` | `normal`, `nightmare`, `hell` | Difficulté d'une nouvelle partie de groupe |
| `devilutionx_nelfeplay_adventure` | `off`, `on` | Sauvegarde de groupe tenue par l'hôte dans le dossier de sauvegardes, sauvegardes automatiques et reprise automatique |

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

Curseur de la souris (1249h, 12/12) : une touche du clavier passe le moteur en
mode clavier et souris ; le curseur (la main grise de Diablo) ne s'y dessine que
si la souris a vraiment servi (déplacement ou clic, la première position lue ne
compte pas) APRÈS la dernière entrée de la manette (`RetroCoreMouseInUse`,
`retro_frontend.cpp`). Avant, une saisie du chat du havre au clavier laissait le
curseur immobile à la dernière position de la souris, comme un objet posé au sol.

Le frontend utilise un rendu logiciel 640 × 480 et une sortie sonore stéréo
44 100 Hz. Il ne crée pas une fenêtre de jeu indépendante de RetroArch.

## Entrée automatique et sauvegarde d'aventure (releases `.4` à `.9`)

Ces deux options servent à une partie qu'un **groupe** reprend plus tard,
sans manipulation des menus de Diablo. Elles se posent avant le lancement.

**Entrée automatique** (`party = auto`). Le contenu peut être le fichier
`DIABDAT.MPQ` ou un dossier qui le contient (par exemple `diablo.game`).
Après le chargement, chaque machine attend la session Netplay de RetroArch
(30 s au plus, sinon les menus ordinaires reviennent). Les invités se
présentent à l'hôte avec leur place (`seat`) et leur identité ; l'hôte attend
`players` joueurs, puis donne à chacun sa place native. Pour une partie
neuve, les places natives suivent les places de la salle ; l'hôte peut
occuper n'importe quelle place native (`.5`). Après une minute d'attente,
`Start` sur l'hôte commence avec les joueurs présents (deux au moins).
**Identité du joueur** : le lanceur peut écrire, sur chaque machine,
`adventure/player.ini` sous le dossier de sauvegardes de l'édition :

```ini
id=identifiant stable et unique du joueur
name=nom du héros
```

Depuis `.6`, le même fichier peut porter la place stable du joueur dans une
**branche** de l'aventure et la reprise d'un héros :

```ini
seat=3
takes_over=identifiant du joueur absent dont il joue le héros
branch=identifiant de la branche jouée
parent_branch=identifiant de la branche d'où elle part
```

L'hôte peut aussi recevoir `adventure/roster.json` (places occupées et
absentes de la branche) : il y lit le nombre de joueurs à attendre.

Sans ce fichier, le nom d'utilisateur de RetroArch (`netplay_nickname`)
sert d'identité et de nom. Le nom du héros est réduit aux caractères latins
de base et à 15 caractères (`player` à défaut).
Un héros existant de ce nom est repris ; sinon il est créé avec la classe de
l'option, ou choisie dans la seule liste des classes (`ask`). L'hôte crée la
partie Diablo, les invités la rejoignent à leur place réservée. Quitter la
partie ferme la session au lieu de revenir à l'écran titre.

**Déroulé du lobby (`.7`).** L'hôte remet d'abord à chaque invité son plan
(place native, héros éventuel) et attend l'accusé de réception ; il a ensuite la
main seul : il choisit son héros (liste des classes avec `ask`). Pendant ce
temps, chaque invité voit la même liste redessinée en lecture seule (curseur de
l'hôte, sans vidéo : message `Lobby` de quelques octets, quatre fois par
seconde), sous le bandeau `HOST IS SETTING UP THE GAME - PLEASE WAIT` ; ses
entrées ne font rien. Quand l'hôte a fini, **tous les invités choisissent en
même temps** (chacun sur son écran) ; l'hôte affiche
`WAITING FOR PLAYERS (n/N)`, et tout le monde entre en jeu ensemble. Pour une
aventure reprise (héros déjà dans `group.npa`), l'hôte n'a pas d'écran de
réglage : les invités ont le bandeau seul jusqu'au départ. Les notifications de
RetroArch étant coupées dans un lancement NelfePlay, le cœur dessine lui-même
ces écrans d'attente dans l'image (police VGA 8x8). Jusqu'à `.6`, l'hôte
ouvrait sa liste juste après l'en-tête du plan, dont les données ne partaient
qu'après son choix : l'invité attendait sur un écran noir (essai à deux bornes
du 04/12). Protocole Netplay `nelfeplay-devilutionx-7` en `.7`,
`nelfeplay-devilutionx-9` depuis `.9` (deux cœurs de protocoles différents ne se
mêlent pas ; la `.8` du havre, partie de `.6`, n'a jamais eu le lobby).

**Sauvegarde d'aventure** (`adventure = on`). Chaque checkpoint de groupe
confirmé est rassemblé chez l'hôte : chaque invité lui envoie sa part
(monde local, héros natif, coffre) par le transport Netpacket. L'hôte écrit
un seul fichier vérifié, relu avant publication :

```text
adventure/group.npa      la partie du groupe (l'hôte seul)
adventure/status.json    état lisible (rôle, place, reprise, génération, raison, erreur)
adventure/save.request   demande d'une sauvegarde immédiate (posée par le lanceur)
```

Ces fichiers sont sous le dossier de sauvegardes de l'édition, comme les
héros. Les sauvegardes partent seules : peu après l'entrée d'une partie
neuve, toutes les cinq minutes, après un changement de niveau (deux minutes
au moins entre deux) et dès qu'un fichier `save.request` apparaît chez
l'hôte. Chaque place continue de jouer jusqu'à ce qu'elle offre son tour à
la barrière : un joueur dans une boutique peut la fermer. Une opération
automatique abandonnée après 45 s est retentée plus tard, sans message
d'erreur. `group.npa` garde aussi les héros des places absentes.

Au lancement suivant, l'hôte lit `group.npa` et décide :

- **mêmes places occupées** (`.6`, places données par `player.ini`) : même
  ensemble de places que la sauvegarde ; un joueur qui remplace un absent à
  sa place (`takes_over`) joue le héros de cet absent dans le monde exact ;
  le nouveau fichier attribue ce héros au remplaçant (champ d'héritage) ;
- **mêmes joueurs** (sans places données : chaque joueur reconnu par son
  identité, ou à défaut par sa place de salle), **quel que soit l'hôte et
  l'ordre de connexion** : chaque joueur reprend la place native qu'il avait dans la
  sauvegarde ; l'hôte remet à chaque invité sa part et son héros avant la
  jonction, puis demande la reprise coordonnée, qu'il coordonne depuis sa
  propre place native. Monde, donjons, quêtes, positions,
  inventaires, coffres et marchands reviennent tels quels ;
- **autre groupe** : nouvelle partie Diablo, comme une nouvelle partie
  multijoueur native, avec les héros du groupe : chaque joueur reprend son
  héros (niveau, objets, or, coffre), retrouvé par son identité ; un joueur
  sans héros en crée un. Le monde est neuf.

Les invités n'ont besoin d'aucun fichier : un invité dont le dossier est
vide retrouve sa place.

**Fichier partagé** (`.6`) : après chaque sauvegarde de groupe, l'hôte envoie
le `group.npa` complet à chaque joueur, en paquets de 640 octets, deux par
image au plus pour tous les invités ensemble. Chaque invité vérifie le
fichier, l'écrit de façon atomique dans son dossier et l'indique dans
`status.json` (`bundle_received`, `bundle_sha256`, `bundle_receive_ms`). Tous
les joueurs ont donc le même fichier et n'importe lequel peut héberger la
séance suivante. `group.npa` porte la branche qui l'a écrit ; un fichier
d'une autre branche est employé tel quel et journalisé. Un fichier d'une autre release ou d'un autre
contenu ne restaure pas le monde ; ses héros continuent dans une partie
neuve. Sur chaque machine, les trois checkpoints locaux les plus récents
sont gardés.

Le client Netplay n'écrit plus sous le dossier `.netplay` que RetroArch
impose aux invités : une même personne retrouve les mêmes héros, qu'elle
héberge ou rejoigne.

Depuis `.8`, après chaque sauvegarde de groupe, chaque joueur publie aussi
son propre héros dans `adventure/hero.out` (l'archive native multijoueur,
octets exacts) et `adventure/hero.json` (nom, classe, niveau, expérience,
or, sha256 de `hero.out`) : c'est le format du havre ci-dessous.

## Havre (`devilutionx_nelfeplay_mode = haven`, releases `.8` et `.9`)

Une partie à un joueur, sans réseau du core, directement dans Tristram avec
le héros donné par le lanceur. Dossier d'échange :
`<saves>/devilutionx-nelfeplay/diablo/haven/` (le sous-dossier `native/`
appartient au core).

- `hero.in` (lanceur) : archive native de héros **multijoueur** (`multi_N.sv`,
  entrées `hero`, `hotkeys`, `heroitems`), le format de `group.npa`. Vérifiée
  (Diablo, classe connue) puis installée comme héros solo de la séance.
  `player.ini` `name=` renomme le héros s'il diffère.
- `ghosts.json` (lanceur, écriture atomique) : `{"t":..,"ghosts":[{"id","name",
  "class","level","x","y","dir","moving","gfx"?}]}`, 64 au plus. Le core les
  dessine (sprite de la classe au repos ou en marche, nom au-dessus, léger
  fondu) ; aucune collision, aucune interaction, rien dans les sauvegardes.
- `me.json` (core, ~4 fois par seconde) : position, direction, marche,
  apparence `gfx`, niveau, classe.
- `hero.out` + `hero.json` (core) : au départ, après chaque changement du héros
  (achat, vente, soin, réparation : 1 s de calme, jamais avec un objet tenu)
  et à la sortie.
- `portal.json` (core) : le héros a marché sur une entrée du donjon ; elle
  reste fermée (message), le héros revient d'un pas.
- `status.json` (core) : `loading`, `town`, `exited`, `error`.

États RetroArch refusés en havre. Contrat complet : `CONTRAT.md` du chantier
havre (NelfePlay).

Coffre du héros (cachette, « stash », 11/12, `retro_coffre.cpp`) : ouvert dans
le havre quand `player.ini` porte `stash=on` (le lanceur garde le coffre avec le
héros), sinon fermé (« The stash is closed in the haven. »).
- `stash.in` (lanceur) : le coffre du héros, archive native en forme
  multijoueur (entrée `mpstashitems`, comme `hero.out`) ; absent = coffre vide.
  La cachette native du dossier (`haven/native/stash.sv`) est effacée puis
  refaite depuis lui à chaque installation : jamais le coffre d'un autre héros.
  Illisible ou refusé (contrôles natifs des pages, cases et objets) : coffre
  fermé pour la séance, jamais exporté.
- `stash.out` (core) : écrit AVANT `hero.out` à chaque export ; `hero.json`
  porte alors `"stash":{"sha256","size","gold","items","pages"}`. Un dépôt ou
  un retrait au coffre suffit à refaire l'export (empreinte du héros + coffre).
- Accès : Gillian « Accéder au coffre », et tout meuble `"use":"stash"` d'une
  disposition (le coffre de la chambre de l'étage de la taverne). L'objet tenu
  en main à la sortie va au sac, sinon au coffre.

Depuis `.9`, un seul cœur porte le lobby de `.7` et le havre de `.8`. Le havre
n'ouvre ni le Netpacket ni la party : le lobby (écrans d'attente, bandeau,
pompe à chaque image) n'y est jamais actif ; inversement les crochets du havre
ne font rien hors de `mode = haven`.

### Aventure : héros personnels et étage de départ

Dans `<saves>/devilutionx-nelfeplay/diablo/adventure/` (aventure seulement,
jamais en MULTIPLAYER ni en Hellfire) :

- `heroes/<classe>.in` (lanceur, `warrior`, `rogue`, `sorcerer`) : le héros
  personnel du joueur de cette borne pour cette classe, archive native
  multijoueur (le format de `hero.in` et de `group.npa`). Le joueur joue SON
  héros de la classe qu'il joue : celle de son héros dans l'aventure, celle
  choisie en jeu pour un nouveau venu, ou `hero_class=` de `player.ini` (le
  héros du havre). Sans fichier pour cette classe, rien ne change.
- `player.ini` `hero_class=<classe>` : la classe que ce joueur joue (son
  fichier doit être posé, sinon la ligne est ignorée) ; `start_level=<n>` :
  une partie NEUVE commence à cet étage (1, 5, 9, 13 ; ville sinon). N'importe
  quel joueur peut le dire : chaque invité l'envoie dans son `Hello`, l'hôte
  garde le plus profond et le transmet avec le plan ; chacun descend seul en
  arrivant en ville (escaliers de la ville, raccourcis : `CMD_NEWLVL` natif),
  les étages venant de la graine commune de la partie.
- Le monde exact ne revient que si chaque joueur y retrouve son héros
  d'aujourd'hui : même classe, et même contenu persistant (position exclue)
  que son héros personnel de cette classe. Sinon partie neuve avec les héros
  d'aujourd'hui (aucune greffe). Le monde exact ignore `start_level`.
- `heroes/installed.json` (core, au départ) : `{"t","source":"personal|same|
  adventure|new","class","name","level","sha256_in","exact","start_level"}`.
  `personal` : le fichier posé a été installé ; `same` : monde exact gardé,
  son héros est le héros personnel inchangé ; `adventure` : héros de
  l'aventure (aucun héros personnel de cette classe) ; `new` : héros neuf.
- Format du `Hello` (queue facultative, ignorée par un hôte d'avant) : classe
  voulue (0xFF aucune), nombre de héros posés, pour chacun classe et SHA-256
  du contenu persistant, puis `start_level`. Plan : un octet de plus,
  l'étage de départ (0 : la ville).

### Taverne du Soleil Levant (havre, branche `feat/taverne`)

Un niveau intérieur du havre, chargé comme les niveaux fixes du moteur
(`setlevel` `SL_NELFE_TAVERN`, après `SL_LAST` qui ne change pas :
`LoadL1Dungeon` sur un DUN de nos assets, tuiles de la cathédrale).

- Assets : `nelfeplay/rising_sun_tavern.json` (disposition : `map`, `spawn`,
  `exits`, `town_door`, `town_return`, `ambient_light`, `palette` (fixe ; vide = au
  hasard comme la cathédrale), `tables` avec leurs
  `seats`, `folk`) et la carte qu'il nomme (`nelfeplay/rising_sun_ground.dun`,
  la salle commune). Sans ces fichiers, la porte reste fermée.
- Entrée : la case devant la porte d'Ogden à Tristram (`town_door`), une porte
  du havre (voir « Intérieurs du havre »). Sortie : le bas du vestibule
  sud (`exits`), retour devant la porte (`town_return`).
- Aucun monstre, objet au sol, quête ni combat : pas de monstre dans le DUN, ni
  peuplement (niveau fixe) ; attaques refusées, sorts et parchemins selon les
  règles de la ville, rien ne se pose au sol ; les meubles sont des objets
  natifs rendus inertes (ni sélection, ni casse, ni piège). Le niveau est
  reconstruit à chaque visite. Les héros y ont l'allure de la ville.
- Places invisibles : le bouton d'action près d'une place libre (1 case, puis
  2) y conduit le héros, qui s'assoit face à la table. `me.json` porte
  `"place":"town"|"tavern"` et, place réservée ou prise, `"table"`, `"seat"`,
  `"seated"`. Assis, l'action parle à un fantôme proche ou à un habitant, sinon
  le héros se lève ; quitter la case libère la place.
- Fantômes : champ facultatif `"place"` dans `ghosts.json` (absent = ville) ;
  seuls ceux du lieu du héros sont dessinés. `table`, `seat`, `seated`
  facultatifs : une place d'un fantôme est occupée.
- Habitants (`folk` : `ogden`, `gillian`, `farnham`) : leurs sprites de la
  ville, immobiles, et leur menu natif (`StartStore`), à 3 cases au plus.
  `offset` [dx, dy] facultatif : décalage à l'écran en pixels (borné à 32 x 16),
  dessiné à sa case ; Ogden [10, 5] se tient contre son comptoir au lieu du
  centre de la case (il paraissait flotter, 08/12).
- Export du héros dans la taverne : `hero.out` le place en ville devant la
  porte (jamais dans un niveau fixe).
- Musique : celle de L03 (voir « Musique des lieux du havre »).
- Graphismes propres à la taverne (facultatifs, jamais à la place de ceux de la
  cathédrale, qui restent lus dans le `DIABDAT.MPQ` du joueur) :
  - `"tiles": "nelfeplay\\tavern\\tiles"` : `tiles.cel` (blocs neufs, format des
    CEL de niveau) et `tiles.min` (en-tête `NPTM`, version 1, blocs par pilier
    (10), nombre de piliers ; puis par pilier son numéro et ses 10 blocs dans
    l'ordre du `.MIN`, un numéro d'image avec le bit `0x800` désignant un bloc de
    `tiles.cel`). Joints après `LoadLvlGFX` dans la taverne seulement
    (`RetroHavenTavernTiles`) ; mêmes numéros de piliers (carte, solidité, carte
    automatique inchangées) ; un fichier refusé ne change rien.
  - `"tiles_palette": "nelfeplay\\tavern\\tavern.pal"` : palette dans laquelle
    nos tuiles et nos meubles sont peints (768 octets RVB ; indices 0-127 propres
    à la taverne, 128-255 identiques à ceux du jeu : héros, objets, interface,
    habitants). Prise à chaque entrée dans la taverne (escalier, porte, retour
    d'une sauvegarde) SEULEMENT si nos tuiles ont été jointes ; sinon `palette`
    (les blocs de la cathédrale gardent la leur). La ville et les autres niveaux
    ne la voient jamais.
  - `"furniture": [{"at":[x,y], "sprite":"nelfeplay\\tavern\\objects\\<id>",
    "width":96, "frames":1, "delay":1, "frame":1, "solid":-1|0|1, "pre":0|1,
    "lit":-1|0|1, "blocks":[[dx,dy],...]}]` : habille l'objet natif posé sur la
    case `at` par la carte (le porteur garde sa lumière) : notre sprite, notre
    animation, notre solidité, dessiné sous le héros (`pre`), cases prises en
    plus (`blocks`, derrière l'ancre).
- Meubles posés librement et décor de sol (mécanisme générique d'un intérieur
  décrit par une disposition, `PlaceTavernFurniture`) :
  - une entrée de `furniture` dont la case `at` n'a pas d'objet de la carte
    devient un OBJET LIBRE : même tenue des emplacements qu'`AddObject`, type
    `OBJ_SKPILE` (aucun code n'agit sur lui), jamais sélectionné, ouvert,
    cassé ni piégé ; tout son aspect et sa conduite viennent de l'entrée
    (`sprite` obligatoire hors mode sans écran, `solid` 1 par défaut, `pre`,
    `lit`, `blocks`, animation). Une case déjà prise (objet ou case en plus
    d'un autre meuble) refuse le meuble (journal « furniture refused ») ; au
    plus 127 objets dans le niveau (`MAXOBJECTS`).
  - `"use": "stash"` (11/12) : le meuble libre est le COFFRE DU HÉROS : il se
    vise (souris, manette) sous le nom « Chest » et l'action ouvre la cachette
    (`RetroHavenOperateStashChest`), comme Gillian « Accéder au coffre ».
  - `"light": 1..15` : lumière fixe à la case (rayon du moteur), cuite avec la
    lumière ambiante au chargement (`DoLighting` avant `SavePreLighting`) ; une
    entrée sans `sprite` avec `"layer":"floor"` est une lumière seule.
  - `"layer": "floor"` : DÉCOR DE SOL (tapis), sans objet ni case prise ; dessiné
    après tout le sol et avant les murs, objets et héros
    (`RetroHavenDrawFloorDecor`, appelé à la fin du passage du sol de
    `scrollrt.cpp`) : les héros marchent toujours dessus. Lumière de sa case,
    sauf `"lit":0`. Un tapis de plusieurs cases = une entrée par case, ou un
    sprite plus large (`width`), ancré comme un objet.
  - `"offset": [dx, dy]` : décalage en pixels (de -96 à 96) du DESSIN seulement
    (objet ou décor de sol) ; la case, les cases prises en plus, la solidité
    et la lumière ne bougent pas. Sert aux accroches murales : une lanterne,
    des herbes ou une bannière se posent sur la CASE DE MUR (la case de sol
    devant reste libre pour un meuble) et leur dessin est avancé d'une case
    vers la pièce (`[-32, 16]` au mur nord, `[32, 16]` au mur ouest), puis
    remonté à sa hauteur d'accroche. Tenu par objet (`TavernObjectOffset`,
    remis à zéro à chaque chargement de niveau) et appliqué dans `DrawObject`
    (`RetroHavenObjectOffset`) ; zéro hors des intérieurs.
  - Point d'appui d'un sprite (lu dans le code, 12/12) : `DrawObject` dessine
    le canevas à `targetBufferPosition + getRenderingOffset + offset`, et
    `getRenderingOffset` (objects.h) vaut `{-largeur/2, 0}` : le BAS du canevas
    se pose sur la pointe basse du losange de la case, centré en x. Le point
    (largeur/2, hauteur-16) du canevas tombe donc au centre de la case, quelle
    que soit la place du dessin dans le canevas (l'encodeur CEL garde toutes
    les lignes, aucune marge n'est rognée) ; `width` = largeur du canevas.
    Un sprite dont le pied n'est pas dessiné sur ce point (marges, extrait
    d'une planche, meuble à adosser) prend son `offset` dans la table de
    calibrage du labo (`calibrage.json`, `calibrer_png.py` : pose seul, au
    centre ou contre le mur nord-ouest ou nord-est), jamais un offset à l'œil
    ni celui d'un autre sprite : taverne v2 du 12/12, coffre de l'étage posé
    avec l'offset [-18, -19] d'un autre coffre (pied 15 px au-dessus du sol,
    « en lévitation »), étagère du mur ouest à [-10, -5] au lieu de [-27, -6]
    (20 px du mur, « au milieu du sol »).
  - Murs de devant COUPÉS dans les intérieurs : le moteur dessine en
    transparence tramée (`TransList`) les murs sud et est de la pièce où se
    tient le héros ; ces murs sont dessinés APRÈS les objets de la rangée qui
    les touche, et la trame cachait une moitié des meubles posés contre eux
    (objets « coupés »). Dans un intérieur NelfePlay (`RetroHavenInInterior`),
    `DrawCell` de `scrollrt.cpp` ne dessine plus d'un mur de DEVANT (mur
    transparent dont une case de sol de la pièce active est au nord, à
    l'ouest ou au nord-ouest, `RetroHavenFrontWall`) que sa base (le premier
    étage de micro-tuiles, au ras du sol), et cette base est dessinée AVEC LE
    SOL (passage `DrawFloor`), avant tout objet : le bas d'un meuble qui
    déborde sur la case du mur n'est plus recouvert. Coupe de maison de
    poupée, les meubles restent entiers.
    Les murs du FOND y sont dessinés pleins, sans trame, et EUX AUSSI avec
    le sol (`DrawCell` appelé dans le passage du sol, qui couvre alors les
    `MicroTileLen` rangées sous la vue ; `DrawDungeon` ne redessine aucun
    mur) : un meuble posé sur la case d'un mur du fond n'est jamais
    recouvert par le pilier voisin dessiné après lui. Ville et donjons
    inchangés.
  - PIED DES MURS (mesuré au banc le 06/12) : le plan d'un mur du fond est
    au bord ARRIÈRE de sa case (la case du mur montre du plancher devant le
    mur). Un meuble adossé se pose donc sur la case du mur (la case de sol
    devant reste libre), son dos au bord arrière de cette case ; posé sur la
    première rangée de sol, il reste à une case du mur.
  - `"void": [22]` : mégatuiles de la carte qui sont l'EXTÉRIEUR de la salle
    (le remplissage autour) : dessinées en noir comme le dehors de la carte,
    rien n'y est dessiné (`RetroHavenVoidTile`, crochets de `DrawFloor` et
    `DrawDungeon`). Sans la clé : aucun changement.
  - `"view": [[x, y, pilier, solide], ...]` (branche `feat/interieurs-vue`) :
    salle à VUE GÉNÉRÉE, une image de la salle entière découpée par le labo en
    un pilier par case (64 x 160, dix blocs), rangés dans `"tiles"` (patch NPTM
    à numéros de piliers NEUFS, 1000 et plus, jamais ceux de la cathédrale).
    Chaque case listée montre son pilier et bloque si `solide` vaut 1 ; toute
    autre case est vide (noire). Une salle à vue est dessinée « sol et
    feuillage » pour TOUTES ses cases, solides ou non : les deux blocs du bas
    (losange entier de la case et pied de ce qui y pose) avec le sol, le reste
    (feuillage du bas, blocs 2 à 9) juste avant les objets et les héros de la
    case : un héros derrière un meuble haut est caché, devant lui il est
    dessiné par-dessus. Les objets de la carte qui se cassent (tonneaux)
    restent cassables, sans butin ni squelette ; on les casse en les
    actionnant (pas d'attaque au havre). Sans les tuiles chargées, la salle
    reste vide (journal « view without its tiles »). Le gabarit et l'outil de
    découpe sont des outils de labo, hors de ce dépôt.
  - `"edges": [[x, y, côté], ...]` (branche `feat/interieurs-vue`) : murs
    posés sur les LIGNES de la grille (cloisons, balustrades, rampes, murs
    intérieurs d'un plan), entre deux cases marchables ; `côté` = `"N"`,
    `"E"`, `"S"` ou `"W"` de la case (x vers l'est, y vers le sud du plan ;
    une ligne se donne une fois, par l'une ou l'autre de ses cases). Une
    porte intérieure est une ligne absente. Le pas qui traverse la ligne est
    refusé, et un pas en diagonale l'est dès qu'une de ces lignes touche le
    coin qu'il coupe (`RetroHavenEdgeBlocks`) ; le demandent le pas du héros
    (`PlrDirOK`), la manette (`IsPathBlocked` : jamais de contournement),
    le calcul des chemins (`path_solid_pieces` et la case d'arrivée de
    `GetPath` : clic, marche vers une place, un objet ou un déclencheur) et
    les monstres (`IsRelativeMoveOK`). Table remise à zéro à chaque
    chargement de niveau ; sans la clé, rien ne change. Le labo la tire du
    plan revu (tous les segments de murs sauf les portes).
  - Lumière d'une salle à vue (branche `feat/interieurs-vue`) : 5e valeur
    facultative de `"view"`, `[x, y, pilier, solide, lumière]`, niveau 0
    (clair) à 14 (sombre) tiré par le labo de la luminosité PEINTE de la case.
    La vue reste dessinée telle que peinte (table de lumière 0 pour ses
    blocs, `DrawCell` et `DrawFloor`) ; le héros (sans sa lumière propre ni
    l'éclaircissement natif de 5 niveaux), les fantômes, les habitants et les
    objets prennent la lumière de leur case. Les tables de lumière du jeu
    suivent les rampes de 16 couleurs de ses palettes : dans une salle éclairée
    par sa vue, elles sont refaites d'après la palette de la salle (couleur la
    plus proche de la couleur assombrie ; sans cela un tonneau devenait noir).
  - `"light_floor"` (0 à 14, 4 par défaut) et `"hero_light"` (0 à 15, 2 par
    défaut) d'une salle à vue éclairée (décision du user du 08/12) : héros,
    habitants, fantômes et objets prennent la plus forte de la lumière peinte
    de leur case et de la lumière dynamique du jeu (halo du héros de rayon
    `hero_light`, 0 = aucun ; sorts ; flammes de la vue devenues lumières du
    jeu, rayon = lueur moins une case, qui respire avec la boucle), et ne sont
    jamais plus sombres que `light_floor` (plancher appliqué dans
    `DrawDungeon`). La salle reste dessinée telle que peinte.
  - `"flames": [{"id", "fps", "glow", "at": [x, y], "tiles": [[x, y], ...],
    "frames": [[pilier, ...], ...]}]` : boucle d'une flamme peinte dans la vue.
    Chaque image donne le pilier de chaque case de `tiles` (la vue repeinte à
    la fenêtre de la flamme, redécoupée par le labo : seules les cases dont un
    pixel change ont des piliers neufs) ; le cœur les échange à `fps` images
    par seconde (`UpdateViewLight`, à chaque image du jeu), donc dans l'ordre
    de dessin de la case : un héros devant la cheminée la cache. Autour de
    `at`, dans un rayon de `glow` cases, la lumière des cases respire d'un
    niveau avec la boucle. Les piliers d'une flamme bloquent comme la case
    qu'ils remplacent.
  - `"things": [{"at": [x, y], "type", "sprite", "width"}]` : objets du JEU
    d'une salle à vue (jamais peints dans la vue) : l'objet de la carte posé
    sur la case (tonneau `OBJ_BARREL`, DUN 118, pour un tonneau, un seau ou
    le pot d'Adria ; petit coffre `OBJ_CHEST1`, DUN 77, pour un sac) garde
    son type et son comportement, et prend notre sprite (`sprite` + `.cel`,
    peint dans la palette de la salle, `width` 96) : il faut autant d'images
    que l'objet natif (tonneau : intact puis 8 images d'éclatement ; coffre :
    1 fermé, 2-3 ouvert, 4 fermé, 5-6 ouvert, l'ouverture ajoute 2). Le bas
    du sprite est le bas de la case. Dans une salle à vue, un coffre de la
    carte reste ouvrable (le sac s'ouvre et laisse tomber un objet comme un
    petit coffre) ; un tonneau reste cassable (sans objet ni squelette).
  - Remis à zéro à chaque chargement de niveau (`RetroHavenTavernTiles`) :
    la ville et les donjons ne voient jamais ni décor de sol ni vide.
  - Hors périmètre : une sauvegarde native relue DANS la taverne rendrait aux
    objets l'aspect de leur type (le niveau est reconstruit à chaque visite et
    le havre n'a ni état RetroArch ni sauvegarde dans la taverne).

### Intérieurs du havre : taverne, étage, maisons (branche `feat/maisons`)

La taverne est devenue un cas d'une table d'intérieurs (`InteriorDefs` de
`retro_haven.cpp`), un niveau fixe chacun, après `SL_NELFE_TAVERN` :
`SL_NELFE_UPSTAIRS` (étage de la taverne), `SL_NELFE_FORGE` (forge de
Griswold), `SL_NELFE_HEALER` (maison de Pepin), `SL_NELFE_WITCH` (cabane
d'Adria), `SL_NELFE_GILLIAN` (maison de Gillian) ; `IsNelfeInterior()` les
reconnaît tous (musique de Tristram, image de chargement de la ville, règles
de la ville, allure de la ville, aucun combat).

| id (`place`) | disposition | porte (dans le lieu parent) | retour |
|---|---|---|---|
| `tavern` | `nelfeplay/rising_sun_tavern.json` | ville 54,62 | 54,63 |
| `upstairs` | `nelfeplay/rising_sun_upstairs.json` | taverne 48,20 (haut de l'escalier) | 49,23 |
| `forge` | `nelfeplay/griswold_forge.json` | ville 64,64 | 65,65 |
| `healer` | `nelfeplay/pepin_house.json` | ville 56,79 | 57,80 |
| `witch` | `nelfeplay/adria_shack.json` | ville 80,18 | 81,19 |
| `gillian` | `nelfeplay/gillian_house.json` | ville 43,65 | 44,66 |
| `cellar` | `nelfeplay/rising_sun_cellar.json` | taverne (déclencheur de l'escalier de service) | case de la taverne devant lui |

- Cellier (`SL_NELFE_CELLAR`, 15 dans `dungeon` de la télémétrie, branche
  `feat/interieurs-vue`) : troisième niveau de la taverne, ajouté APRÈS
  Gillian (les numéros d'avant ne changent pas). Taverne à vue générée en trois
  niveaux : la salle (`tavern`, parent la ville), l'étage (`upstairs`) et le
  cellier (`cellar`), tous deux de parent `tavern` ; la `door` de chacun est le
  déclencheur de son escalier DANS la salle, son `return` la case d'arrivée
  dans la salle, son `spawn` la case d'arrivée chez lui, et ses `exits` le
  déclencheur de son propre escalier (cases du plan revu : salle H4 -> étage
  H2, étage H3 -> salle G4, salle B7 -> cellier D7, cellier C7 -> salle A7,
  porte G6 de la salle -> ville). Avec une `view`, les `tables` de la taverne
  ne sont plus obligatoires (places à refaire d'après le plan).
- Disposition : les clés de la taverne, plus `parent` (`"town"` par défaut, ou
  l'id d'un autre intérieur : l'étage a pour parent la taverne), `door` et
  `return` (cases du lieu parent ; la taverne garde `town_door` et
  `town_return`), `talk` (menu de magasin qui propose d'entrer : `smith`,
  `healer`, `witch`, `barmaid`). Les `tables` ne sont obligatoires que pour la
  taverne. Meubles, `light`, `layer`, `void` : le mécanisme de la taverne
  ci-dessus vaut pour tout intérieur (décor de sol et vide remis à zéro à
  chaque niveau). Les maisons et l'étage n'ont aucun porteur dans leur carte :
  tous leurs meubles sont des objets libres, leurs tapis des décors de sol
  (un morceau par case) et la mégatuile 22 leur vide.
- Portes : ce ne sont plus des déclencheurs du niveau (la ville en a déjà
  jusqu'à 6 sur 7) : `RetroHavenCheckDoors`, appelé en tête de `CheckTriggers`
  en havre, fait entrer le héros debout sur la porte d'un intérieur du lieu où
  il est. Un menu de magasin ou un texte de quête ouvert pendant qu'il s'y tient
  (il est venu parler au personnage voisin) retient la porte jusqu'à ce qu'il
  en sorte.
- Sorties (`exits`, déclencheurs du niveau) : retour au lieu parent devant la
  porte ; d'un intérieur à un autre (étage vers taverne), le héros apparaît sur
  le `return` de l'intérieur quitté au lieu du `spawn` du parent.
- Menus des personnages : en ville seulement, et si la maison est ouverte, une
  ligne « Enter the forge » (Griswold), « Enter the house » (Pepin), « Enter
  the shack » (Adria), « Enter her house » (Gillian) ; le menu se ferme et le
  héros entre ; le personnage reste dehors et son commerce ne change pas. Textes
  en anglais, à traduire.
- Export du héros dans un intérieur : en ville devant la porte de la maison qui
  le contient (pour l'étage, celle de la taverne).
- Maisons (07/12) : plan d'origine de Tristram (forme, cloisons, porte, meubles
  clés), réduit de moitié sur chaque axe à la demande du user. Plancher en
  cases (une salle de cathédrale a toujours un nombre impair de cases par
  axe) : forge 9 x 5 et cour 4 x 2 au sud (porte au fond de la cour), Pepin
  5 x 5 (porte à l'est en bas), Gillian 7 x 5 (porte à l'est en haut), Adria
  cabane 5 x 5 ouverte à l'est sur une cour sans mur de 2 x 8 (entrée au bas
  de la cour). Les portes en ville et les retours ne changent pas.
- Action principale de la manette dans un intérieur (08/12) : place assise à
  portée, puis objet du jeu voisin (tonneau, seau, pot, sac : l'action
  ordinaire le casse ou l'ouvre), puis habitant à 3 cases (son menu), fantôme,
  place à deux cases, sinon l'action ordinaire. L'action secondaire reste celle
  du jeu (objet, objet au sol, déclencheur d'escalier).
- `combat` (booléen, défaut faux) : règles du donjon dans cet intérieur
  (attaques, sorts, tonneau cassé d'un coup ; un sac s'ouvre par l'action,
  comme un coffre). Seul le cellier de la taverne l'a. Dans tout intérieur :
  portail de ville refusé, rien de posé au sol par le héros (une visite refait
  la salle).
- `screens` (08/12) : cloisons vues en trame. `[{"tiles": [[x, y], ...],
  "pieces": [p, ...], "when": [[x, y], ...]}]` : tant que le héros local se tient
  sur une case `when` (ou y arrive), les cases `tiles` montrent les piliers
  `pieces` (la cloison en damier sur ce qu'elle cache, préparés à la découpe
  depuis une vue à cloisons hautes et une vue à cloisons basses) ; sinon leurs
  piliers ordinaires. Une flamme attend sur une case tenue par une cloison en
  trame. Les piliers de rechange bloquent comme ceux qu'ils remplacent.
  `when_seated` (12/12) : la trame vaut aussi quand un assis du lieu (le héros
  ou un fantôme attablé) occupe une de ces places ; ainsi l'escalier peint de la
  taverne passe en trame pour qu'on voie les amis attablés en G2 et F2.
- `keep_clear` (12/12, racine) : `[[x, y], ...]` cases où aucun fantôme arrêté
  ne se tient (il est montré sur la case de sol libre la plus proche) ; à
  l'étage de la taverne, le coffre de la cachette et ses cases d'ouverture. Les
  habitants, eux, ont leurs arrêts dans `village.json` (Garda la nuit en 21,25,
  Ogden en 24,21, hors du coffre).

#### Taverne V2 (branche `feat/taverne-v2-9e`, 11/12)

Module `retro_taverne.cpp` (points d'appel courts dans `retro_haven.cpp` et
`scrollrt.cpp`). La grande salle garde sa vue peinte de 8 x 7 cases ; ses
meubles peints sont effacés de la vue (copie de labo) et remplacés par les
sprites du user (bar à 3 tabourets hauts, une table ronde de 3 places, table
principale et sa chaise, table des amis), posés par `furniture`. Clés neuves,
toutes facultatives (une disposition sans elles garde les règles d'avant) :

- meuble `id` : nom stable du meuble ; les calques s'y accrochent.
- table `channel` : `table` (canal privé TABLE, 3 au plus), `bar` (canal BAR) ou
  `friends` (table des amis) ; `fill: "order"` : la place donnée est la
  première libre dans l'ordre des `seats` (places 1, 2, 3 selon l'arrivée),
  jamais la plus proche ; `visible` : places visibles.
- table `service` (une entrée par place) : `{"on": <id du meuble>, "plate",
  "mug", "mug_empty", "width", "offset": [dx, dy]}` ; calques de même canevas et
  de même ancre que le meuble porteur, dessinés juste après lui. Posés 3 s
  après qu'on s'attable, chope vidée en 150 s, nouvelle tournée 30 à 90 s plus
  tard, table débarrassée 6 s après le départ (minuterie en attendant le geste
  de Gillian, point d'appel `RetroTaverneServeurPrend` / `RetroTaverneServed`).
  La chope du bar s'accrochait au tabouret, `offset` [-32, -16] (case du comptoir
  peint, une case à l'ouest) ; depuis le comptoir sans tabourets (12/12, plus
  bas) elle est posée sur la case du comptoir (`"at"`).
- table `seat_offsets` (12/12) : `[[dx, dy], ...]` par place, décalage en
  pixels du personnage assis (héros et fantômes) ; avec l'`offset` du tabouret,
  il écarte les places cachées par la table (table ronde : E1 [16, -8], D2
  [-16, -8]).
- table `free` (une entrée par place) : la PLACE LIBRE qui invite (sprite animé
  `frames`, `fps`), posée à la prochaine place libre tant que la table a moins
  de `visible` personnes.
- bloc `tavern` : `folk_walkthrough` (Ogden et les gens de la salle se
  traversent, décision du 11/12), `zones` (`[{"id", "tiles" | "rect"}]`, zone
  par défaut `hall` ; la zone du héros va dans `me.json` pour le combat par
  zone), `swap` (`[{"furniture", "sprite", "width"}]` : variante d'un meuble,
  la table principale dégagée pendant la danse de Gillian, point d'appel
  `RetroTaverneDegager`, sans appelant tant que la danse n'est pas livrée),
  `dress` (12/12, `[{"on", "sprite", "offset", "width", "frames", "fps"}]` :
  petits objets toujours posés sur un meuble, plateaux et bougie du comptoir).
- RÈGLE UNIQUE de tous les intérieurs (intégration 1249f, décisions du user du
  12/12 : paquet 1249e et taverne v2) : A ou un clic sur une place libre
  (tabouret, chaise) l'occupe, sur un objet voisin (le coffre-cachette, un
  tonneau) agit dessus, AVANT l'habitant d'à côté ; pour parler à l'habitant on
  le VISE : on lui fait face (manette, `FacesFolk`) ou on clique sur lui
  (`RetroHavenClickFolk`). Clic sur une place : `RetroHavenClickSeat` (tout
  intérieur) ; objet à portée : `ObjectAtHand` ; un refus de table (pleine,
  amis seulement, virtuel) vient après la place libre.
  Assis, A parle à l'habitant qu'il a EN FACE (voisin, ou de l'autre côté du
  comptoir : `FacesFolkSeated`), sinon il lève le héros (avant, Gillian venue
  servir à côté prenait le bouton et le héros ne se levait plus).
- Table des amis : vide = libre pour tous ; ensuite réservée aux amis d'au
  moins un convive (`friend` de `ghosts.json`) ; pleine = un ami la rejoint en
  virtuel (`me.json` `virtual`, quittée à plus de 3 cases de la table) ; un
  non-ami est refusé.
- Bar : un modérateur présent dans la salle (`moderator` de `ghosts.json`) est
  signalé au client assis au comptoir.
- Discussion (`retro_havre_ui.cpp`) : un cinquième onglet TABLE, BAR ou AMIS,
  présent seulement à une table v2 (ou en virtuel) ; `chat_out.json` reçoit
  `"ch":"table"`, raccourci `/t` ; l'API relaie au canal (`channel`).
- `me.json` gagne `channel` (`tavern.<table>`), `channel_kind`, `virtual`,
  `zone` ; `ghosts.json` est lu avec `friend`, `moderator`, `virtual` (contrat
  avec l'API : `E:\claude_travail\temp\taverne\v2_recu\CONTRAT_API_TAVERNE.md`).
- Gestes NON livrés, points d'appel seulement : service de Gillian, Ogden qui
  remplit et pose la chope (plateaux `plateau_comptoir_1..3` convertis, non
  posés), danse sur la table, danses des habitants, applaudir ; pose assise du
  héros (il reste debout sur sa place, comme avant).
- Retours du user sur le 1249g (1249h, 12/12, assets du paquet seulement, hors du
  bar) : un sprite posé dans une vue prend la lumière de sa case par les tables
  de `ViewLightTables` (couleur la plus proche du gris assombri) ; il doit donc
  être peint aux couleurs des meubles de la salle à pleine lumière. Les trois
  sprites du pack (étagères, pile de tonneaux) étaient deux fois trop saturés
  (chroma 34 à 41 contre 16 à 23) : ramenés en Lab. Une ombre peinte opaque sous
  un meuble posé au milieu de la salle se lit comme une plaque noire : celle de
  la table ronde est tramée (un pixel sur deux, comme les ombres de Diablo). Les
  tonneaux (20,26) et l'étagère du fond (23,20) bloquent le passage ; l'étagère
  haute (20,25) reste traversable : c'est la case `return` du cellier et le
  passage vers sa trappe (21,26). Tabourets et chaise rapprochés de leur table,
  `offset` du meuble = `seat_offsets` de sa place.

#### Comptoir sans tabourets (branche `feat/comptoir-biere-9e`, 12/12)

Demande du user : « on va enlever les tabourets de bar. Quand on sera sur une
tuile proche du bar, on s'avancera vers le bar et on restera là. La barman nous
servira une petite bière avec une petite phrase. » Modèle : l'auberge de WoW,
sans marqueur « ! » ni « ? ».

- Disposition (`rising_sun_tavern.json`, assets du paquet) : les trois meubles
  `tabouret_bar_1..3` (sprites `tabouret_haut_a/b`) sont RETIRÉS ; la table
  `bar` garde son id, ses trois places 22,22 / 22,23 / 22,24 (numéros 1, 2, 3),
  son canal `bar` et `fill`, et gagne `"stand": true` (places DEBOUT),
  `"face": [-1, 0]` (vers le comptoir, NO) et `"approach"` (cases côté salle :
  22,21, 23,22, 23,23, 23,24, 22,25, 23,25 ; 23,21 est une place de la table
  ronde, exclue). Son `service` passe de `"on": "tabouret_bar_N"` +
  `offset [-32, -16]` à `"at": [22, y]` + `offset [-46, -8]` : calque d'une
  CASE sans meuble porteur (`RetroTaverneDrawTile`, appelé par `DrawDungeon`
  après la case, avant les personnages ; même règle d'appui qu'un objet). Il
  est accroché à la case de la PLACE, pas à celle du comptoir : au banc, posé
  sur la case 21,22, il était caché par le poteau du bout du comptoir et par la
  pièce du comptoir 21,23 dessinée après lui ; (-32, -16) le ramène sur le
  comptoir, (-14, +8) vers l'intérieur du plateau. Une table
  sans `face` reste une table ordinaire ; une disposition avec tabourets
  (`stand` absent) garde `sit_barstool`.
- Approche (`UpdateCounterApproach`, `retro_haven.cpp`) : le héros qui
  S'ARRÊTE (debout, sans chemin ni action, aucun menu, 350 ms) sur une case
  d'approche ou une place libre est mené seul (`Sit`, marche du jeu) à la place
  libre la plus proche (à égalité la plus droite, puis la première) ; une place
  tenue par un fantôme (place ou case) est sautée. Il ne le fait que s'il est
  ARMÉ : armé hors des cases du comptoir, désarmé dès qu'il quitte une place
  (ou reprend la main pendant la marche) : un seul geste le libère et le
  héros n'est jamais repris en passant par les cases voisines (avant, au
  tabouret, A devait être appuyé plusieurs fois). Arrivé : tourné vers le
  comptoir, au repos (aucune feuille « accoudé » livrée), sans message ;
  `me.json` comme avant : `"table":"bar","seat":n,"seated":true`, canal
  `tavern.bar` (identifiants stables du vocal de proximité inchangés ;
  `seated` vrai = à sa place au comptoir). Tout déplacement le libère
  (`UpdateSeat`). A au comptoir : fantôme voisin, habitant en face, sinon qui
  tient le comptoir de l'autre côté (`CounterFolk` : du côté de `face`, deux
  cases au plus, Ogden et son magasin), sinon l'action ordinaire ; le
  survol de la manette vise le même.
- Service (`retro_comptoir.cpp`, une fois par passage) : 600 ms après
  l'arrivée, qui sert s'il est là : Ogden (dans la salle, à 3 cases), sinon
  Gillian (son plateau, `tray`) à 3 cases ; personne (la nuit, Ogden à
  l'étage de 01:00 à 06:30 et en ville jusqu'à 09:00) : pas de service, on
  attend qu'il vienne. Selon `village.json`, Gillian ne passe jamais derrière
  le comptoir et elle est toujours dans la salle avec Ogden : c'est Ogden qui
  sert. Il s'arrête et se tourne vers le héros (`VillageAttend`, 15 s au plus),
  remplit la chope (`ogden_fill_mug`), la tend (`ogden_hand_item`, vers le
  héros) ; aux 3/5 du geste la chope pleine (`chope_comptoir_pleine`, 6 px de
  haut, 0,10 du héros) apparaît sur le comptoir devant le héros
  (`RetroTaverneServed`) et il dit sa petite phrase : BULLE au-dessus de lui
  (texte dans la langue du jeu, 4 à 7 s, `RetroComptoirDrawBubble` depuis
  `RetroHavenDrawNames`) et voix anglaise. Toute bulle de personnage se place
  par `RetroHavenUiPlaceBubble` (`retro_havre_ui.h`, 13/12) : entière dans la
  vue, jamais sur le bloc du haut à gauche (nom du lieu, groupe, mesurés à
  l'image précédente) ni sur les lignes du plan ouvert ; à droite du bloc si
  la pointe vise encore le personnage, sinon dessous ; sans pointe si elle a
  dû couvrir sa tête (fumée 1249h : le nom du lieu, dessiné après, écrasait la
  première ligne). Puis il retourne à sa journée. La
  chope se vide en 150 s (`chope_comptoir_vide`), une tournée revient 30 à 90 s
  plus tard ; elle DISPARAÎT dès que le héros quitte la place. Un fantôme au
  comptoir est servi par la minuterie (3 s), sans phrase, et dessiné DEBOUT.
- Phrases : `havre_saluts.tsv`, genre `d` (`ogden_d1..7`, `gillian_d1..6`),
  colonnes fr, en, es ; tirées au hasard, jamais deux fois de suite la même
  par personne. Voix : `nelfeplay\voices\salut_<cle>_<langue>.wav` puis
  `salut_<cle>.wav` (anglais, mono 16 bits 22 050 Hz) ; sans voix, la bulle
  seule (`counter: <pnj> says <cle> (silent, no voice)`) ; un salut en cours
  n'est pas coupé. Les saluts (genres a, b, c) ignorent le genre d.
- Autres bornes : rien du service ne part sur le réseau (chaque borne a son
  Ogden). Les autres voient le héros par `ghosts.json` (`table`, `seat`,
  `seated`, que l'API ne relaie pas encore) : debout au comptoir avec sa chope
  (minuterie). Un cœur plus ancien (1249g) le dessinerait assis sur un
  tabouret absent (`sit_barstool`).
- Journal : `Haven: counter approach from x,y -> bar n.`, `Haven: at the counter
  (bar n).`, `Haven: counter: ogden turns to the hero.`, `... mug set before
  bar n.`, `... ogden says ogden_dN (voice)`, `Haven: tavern v2: cleared bar n
  (left the counter).`, `Haven: counter approach armed again.`
- API des autres modules : `VillageAttend(id, tile, ms)` et `VillageDrawnAt(id,
  head)` (`retro_village.h`), `RetroAnimSocialeDureeHabitant(habitant, nom)`
  (`retro_anim_sociales.h`), `RetroTaverneDrawTile` (`retro_taverne.h`).
- Un pas vers le comptoir (13/12, retour du user, capture 226 : « quand je suis
  au bar il faudrait que j'avance d'un pas en sa direction car je reste loin
  sinon ») : le bord avant du comptoir peint est à une case environ du centre
  des places (22,y), et les cases 21,y sont le comptoir. La table `bar` reçoit
  donc `"seat_offsets": [[-20, -10], [-20, -10], [-20, -10]]` (vers `face`,
  NO : 0,62 case ; à -24,-12 les pieds mordent déjà le bas du panneau, à
  -32,-16 il entre dedans). Pour une table `stand`, le décalage du héros local
  ne s'applique plus d'un coup (`RetroHavenPlayerOffset`, `H.counterAnchor`,
  `H.counterNudge`, posés par `Sit`) : il se prend le long du DERNIER pas vers
  la place (progression de l'animation de marche, `getAnimationProgress`, comme
  `GetOffsetForWalking`) et se rend le long du PREMIER pas qui la quitte ;
  immobile sur sa place, entier ; ailleurs, rien (la place quittée est oubliée,
  un passage plus tard sur la case ne le reprend pas). Aucun saut à l'arrivée ni
  au départ (au plus un huitième du décalage d'une image à l'autre, la même
  granularité que la marche). Les chaises (tables sans `stand`) gardent le
  décalage d'avant. Un fantôme au comptoir reçoit le même `seat_offsets` (sans
  glissement : sa position vient de `ghosts.json`). La chope (`service` `at`
  22,y, `offset` [-46, -8]) ne change pas : elle reste sur le comptoir devant
  lui. Banc : `NELFEPLAY_BANC_COMPTOIR=1` écrit chaque valeur nouvelle du
  décalage au journal (`Haven: counter nudge dx,dy (mode m, progress p).`).
- Plateau de Gillian à l'arrêt (13/12, même retour : « quand la serveuse attend
  avec son plateau, elle se met en mode attente et lâche son plateau qui vole en
  l'air ») : dans la feuille livrée `gillian_idle_tray` (20 images, une seule
  direction) elle met les mains sur les hanches et le plateau reste dessiné à
  hauteur de taille, détaché d'elle. À l'arrêt avec la tenue `tray` (attente,
  héros qui lui barre le chemin, `VillageAttend`), elle garde une image de SA
  MARCHE au plateau (`gillian_walk_tray`, plateau tenu, 8 directions : elle reste
  tournée vers qui elle attend), l'image aux pieds les plus serrés de chaque
  direction (S 0, SO 0, O 3, NO 3, N 0, NE 2, E 2, SE 4 : table `ArretsTenus`,
  `ArretPorte`, `retro_anim_sociales.cpp`). `gillian_idle_tray` n'est plus
  dessinée ; une attente au plateau tenu, livrée par le user, la remplacerait
  (retirer l'entrée de `ArretsTenus`).

#### Cathédrale (branche `feat/cathedrale`, 08/12)

- `SL_NELFE_CATHEDRAL` (16 dans `dungeon` de la télémétrie), id `cathedral`,
  disposition `nelfeplay/tristram_cathedral.json`, parent la ville : sa `door`
  est la case de l'entrée de l'église (25,29), son `return` 25,30. La porte de
  l'église fait donc ENTRER dans la nef (plus de demande d'Aventure) ; sans la
  disposition ou ses tuiles, elle reste le portail fermé d'avant. Vue générée
  d'après le pack v10 du user (piliers neufs à partir de 460 : `l1.min` en a
  453 ; le haut de la nef, jusqu'à 360 px, porté par des cases hors salle
  derrière les murs nord et ouest, solides).
- `portals` : `[{"id": "west", "level": 1, "tiles": [[x, y], ...], "back":
  [x, y]}]`. Le héros debout sur une case `tiles` déclenche la demande de
  départ du havre (`portal.json`, même contenu que l'ancienne porte de
  l'église : `"portal":"cathedral","level":1`) et repart vers `back`. Les deux
  escaliers de la nef (ouest et est) en sont ; aucune distinction de palier
  dans `portal.json` pour l'instant. Décision du user (08/12) : pas de descente
  visible ni de hauteur sous les pieds.
- `passes` : `[[x0, y0, x1, y1], ...]`, pas en diagonale permis malgré une
  case voisine solide (coin coupé) : le plan de la nef est deux fois plus fin
  que les cases ; le labo n'en pose que si le segment entre les deux centres
  est libre (meubles, grille de navigation). Demandé par `path_solid_pieces`,
  `PlrDirOK` et `IsPathBlocked`, AVANT les bords (le coin d'un bord, au bout
  d'un pilier, ne l'arrête pas).
- Habitant `tremain` (`folk`) : sprite `towners\priest\priest8` du
  `DIABDAT.MPQ` du joueur (jamais livré), 33 images ; nommé (son nom au-dessus
  de lui quand le héros est à 3 cases) ; l'action lui fait dire une phrase
  (aucun magasin). Sa case est solide.
- Le blessé (`TOWN_DEADGUY`) n'est plus sur le parvis dans le havre ; le mode
  campagne le garde.

#### Cellier caché d'Adria (branche `feat/cathedrale`, 09/12)

- `SL_NELFE_ADRIA_CELLAR` (17 dans `dungeon`), id `adria_cellar`, disposition
  `nelfeplay/adria_cellar.json`, parent `witch` : sa `door` est la case 21,21 de
  la cabane (coin nord, au bout du passage), son `return` 21,22 ; on remonte par
  la case de l'échelle (20,23), on arrive en 21,23.
- `states` : `{"bouleverse": "nelfeplay\\adria_cellar_bouleverse.json"}` dans la
  disposition par défaut : autre état COMPLET de la même salle (vue, tuiles,
  marche, examens, flammes). Choisi à chaque entrée par `haven/player.ini`
  `state.adria_cellar=bouleverse` (absent ou inconnu : l'état par défaut), gardé
  pendant la visite (`InteriorState`, `Here()`) ; la porte, le parent et le
  retour sont ceux de la disposition par défaut.
- `examine` : `[{"at": [x, y], "text": "..."}]`, texte anglais traduit par le
  catalogue du jeu ; l'action principale à une case au plus montre le texte
  (message du jeu) ; plusieurs points à portée se succèdent à chaque appui.
- Portail de `level` 0 avec `message` : marches pas encore reliées à un étage
  (grille ouverte du cellier) ; le message s'affiche, rien n'est demandé
  (`portal.json` inchangé), le héros revient sur `back`.

### Village vivant (havre, branche `feat/village-vivant`)

Les habitants qui marchent (Gillian, Ogden, Garda, Griswold) vivent une journée
à l'**heure du jeu**, la même sur toutes les bornes, sans réseau : chaque borne
calcule seule où est chacun à cet instant (`retro_village_core.cpp`, pur, test
`test/nelfeplay/retro_village_test.cpp`).

- Heure du jeu (`GameTimeAt`, `scale` > 1) = (ms UTC depuis 1970 x `scale`)
  modulo 24 h, ancre UTC FIXE : aucun saut au changement d'heure d'été ; à x12,
  une journée de jeu dure 2 h réelles et midi du jeu tombe à 11:00 UTC (midi de
  Paris l'hiver) et à chaque heure impaire d'UTC. La journée de jeu commence à
  l'ancre (04:00 du jeu) et porte la clé `g<n>` (n = numéro de la journée de jeu,
  graine du ±20 %). Avec `scale` 1 : l'heure de Paris (UTC+2 du dernier dimanche
  de mars 01:00 UTC au dernier dimanche d'octobre 01:00 UTC, UTC+1 sinon).
- Données : `assets/nelfeplay/village.json` (`nelfeplay.village/1`), compilé par
  le labo depuis une source lisible : `scale`, pour chaque habitant ses `spans`
  (plages en heures du jeu et routine), ses `routines` (arrêts `[lieu, x, y,
  attente ms, regard]`, attentes déjà divisées par `scale`, `-1` = reste ;
  trajets précalculés `lieu:x,y x,y/ms|...`, `h` = passage de service caché), ses
  `transfers` (trajet de chaque arrêt d'une routine vers le premier de la
  suivante) ; `swaps` (bascules : un endroit par plage d'heures du jeu). Sans le
  fichier, le village reste natif.
- Journée rejouée depuis l'ancre : attentes variées de ±20 % par hachage FNV-1a
  de (jour, habitant, plage, cycle, arrêt), coupées à la fin de leur plage ;
  marche en temps réel, 0,5 s par case (8 images de la marche native), porte 1 s.
  Une boucle plus longue que son cycle à l'échelle du jeu s'enchaîne (1 s de reste).
- En ville, l'habitant garde son entrée `Towners` (son menu natif) et suit sa
  case dans `dMonster` ; ailleurs, il quitte la carte. Dans un intérieur, il est
  dessiné à sa case et bloque la marche du héros (`RetroHavenEdgeBlocks`) ; il
  remplace la copie de la disposition (`folk`). Il ne prend la marche que sur un
  trajet ; arrêté (arrêt, conversation, attente du héros), il prend son animation
  de repos (native en ville).
- Écart local : parler à un habitant l'arrête à la fin de son pas ; un héros sur
  la case où il entre le fait attendre ; il rattrape son retard en écourtant ses
  arrêts suivants (rien ne bouge pendant un arrêt).
- Bascules (`swaps`, personnages sans marche), heures du jeu : Wirt (fontaine
  59,71, croix de Canace 37,23 : hh:00-hh:40 / hh:40-hh:00 de 07:00 à 23:00),
  Pepin (chez lui, `healer` C3, de 22:00 à 07:00), Farnham assis (dehors 71,84 ;
  devant l'auberge 57,60 de 09:00 à 12:00 ; sous l'arbre 46,70 de 15:00 à 18:00 ;
  salle de la taverne H1 de 19:00 à 01:00), Cain (sa place 62,71 ; devant la
  cathédrale 28,31 de 12:00 à 16:00 ; près du foyer de la taverne H4 de 19:00 à
  23:00). Ils changent d'endroit à l'heure dite seulement si le joueur local ne
  voit ni l'endroit quitté ni l'endroit d'arrivée (en ville : l'écran ; un
  intérieur : le héros y est). Dans un intérieur, ils sont dessinés, bloquent et
  ont leur menu. Aucun trajet du labo ne passe sur leurs places.
- Maisons (forge, Pepin, Adria, Gillian) : l'habitant « devant chez lui » = en
  ville à 2 cases au plus de sa porte (`VillageOwnerAtDoor`) : la porte ne s'ouvre
  pas (on lui parle) et son menu propose « Enter... » ; ailleurs ou dedans, la
  porte s'ouvre et le menu ne le propose pas. La taverne ne change pas.
- Parler : Garda (cuisinière, femme d'Ogden ; sprite de Gillian ; cuisine A2/B2,
  cellier 12 min de jeu à 11:00, 15:00, 19:00 par le passage de service caché,
  chambre de l'étage la nuit) et Tremain ont un menu comme ceux du jeu
  (`TalkID::NelfeFolk`, puis `NelfeFolkTalk` : « Gossip ») : la réplique est
  parlée en anglais et son texte défile traduit dans la fenêtre de quête
  (`InitQTextLine`). Voix de Tremain : `Tremain0` du MPQ du joueur ; voix de Garda :
  nos fichiers `nelfeplay\voices\garda_0N.wav` (voix originale créée pour
  NelfePlay, jamais le clone d'un acteur), ajoutés à la table des sons
  (`RetroStreamSfx`) ; sans le fichier, le texte défile seul. Les potins des
  habitants du jeu sont tirés à nouveau à chaque « Gossip », jamais deux fois la
  même réplique de suite, hors du hasard du jeu (`RetroNextGossip`).
- Gens des intérieurs (Tremain, Garda, Ogden, Cain au foyer...) : comme les habitants
  du jeu, aucun nom flottant ; leur nom au panneau du bas et leur contour (166) quand
  le curseur est sur eux (cases que le jeu regarde pour un habitant) ou, à la manette,
  quand ils sont la personne à qui l'action parlera ; un clic leur parle (à 3 cases)
  ou y mène. Seuls les autres héros gardent leur nom flottant.
- Parler (v16) : à une case comme `TalkToTowner`, ou juste en face à travers un comptoir ;
  plus loin, le héros marche jusqu'à une case d'où il peut parler et parle en arrivant.
  Les habitants du jeu parlent en intérieur par leur `talk()` (quêtes comprises), leur
  position posée sur leur case de l'intérieur le temps de l'appel.
- Portes des maisons (v16) : la case juste devant la porte dessinée (taverne 55,62,
  Pepin 55,79, Gillian 43,66, Adria 80,20, forge 64,64). Une place de bascule n'est
  jamais une porte, une sortie ni une place assise (contrôle du labo).
- Couleurs propres (v16) : clé `recolor` d'un habitant (rampes de 16 couleurs, comme
  les monstres uniques) ; Garda : corsage gris, jupe rousse.
- Un habitant bloqué 1,5 s par le héros passe à son point suivant ; à côté d'un héros
  enfermé, il libère la place. La ville est placée avant sa première image
  (`VillageTownLoaded`).
- Jour et nuit de la ville : la ville native est la NUIT ; le jour (07:30-18:30
  du jeu, aube 06:00-07:30, crépuscule 18:30-20:00, en douceur) éclaircit et
  réchauffe les couleurs 1-127 de `town.pal` (celles des tuiles de la ville),
  posé sur `orig_palette` dès son chargement (`LoadRndLvlPal`, crochet
  `VillageTownPalette`) puis suivi à chaque pas. Le panneau et l'interface
  (128-255) ne changent pas ; les habitants, les héros et les objets au sol de la
  ville sont dessinés par une table (`VillageDayTrn`) qui envoie chaque couleur
  128-255 vers la couleur de la ville éclairée la plus proche de sa couleur au
  soleil (courbe de la ville à 3/4), ou la garde quand rien n'est plus proche.
  La nuit, flaques de lumière chaude au sol devant les maisons dont l'habitant
  est chez lui (Gillian, forge, Pepin), dessinées dans la passe du sol
  (`VillageDrawTownGlow`) ; la porte de la taverne a déjà sa lumière peinte. Les
  intérieurs gardent leur propre lumière.
- Bancs : `NELFEPLAY_VILLAGE_HEURE=HH:MM[:SS]` (heure du JEU au départ, posée
  dans le premier cycle du jour), `NELFEPLAY_VILLAGE_VITESSE=n` (horloge n fois
  plus rapide). Journal : `Village: <id> in <lieu> x,y`, `waits for the hero`,
  `stops to talk`, `<id> goes to the <endroit>`, `talk to <id>`, `<id> says "..."`,
  `Haven: door of the <maison> held (its owner is in front of it)`.

### Événements du village (havre, lot L5, branche `feat/evenements-l5-9e`)

- Module à part (`retro_evenements_core.{h,cpp}` pur et testé seul par
  `test/nelfeplay/retro_evenements_test.cpp`, `retro_evenements.{h,cpp}` pour le
  moteur), points d'appel d'une ligne sous `DEVILUTIONX_LIBRETRO`.
- Calendrier tiré de l'horloge commune du village (`VillageGameMs`, heure du
  jeu x12) : la même attaque aux mêmes heures de jeu sur toutes les bornes, sans
  message réseau. Seul HAV-EVT-02 est codé (« Le démon du tombeau », J1 et J5 à
  21:00 de jeu, 90 min de jeu = 7 min 30 réelles).
- Zone de combat temporaire (brique B11) : un rectangle de la ville (x 42 à 64,
  y 10 à 26 : le mausolée et le pâturage), de vrais monstres du jeu dans la ville
  (index de `Monsters` à partir de 32, au-dessus des habitants que `dMonster`
  porte en ville), `ProcessMonsters` en ville tant qu'ils y sont, laisse de zone
  par `DirOK`, héros armé (allure de combat, sorts de combat permis), mort permise
  en ville (réveil à la taverne, rien perdu), aucun butin. À la fin, les monstres
  restants s'effacent (15 crans de lumière), les cadavres partent, les vaches
  reviennent, le village redevient paisible.
- Chaque héros vit sa copie : l'état et les récompenses sont PAR HÉROS dans
  `state.out.json` : `state.evt.evt02.fait` (clé de l'occurrence jouée,
  `g<jour>`), `state.evt.evt02.reussites`, `state.evt.evt02.echecs`,
  `state.evt.reussites` (toutes, pour le rang), `state.evt.rang` (1, 2, 3 aux
  réussites 1, 5, 10), `state.evt.evt02.vaches_perdues` (`<masque>@<seconde de
  jeu>` : les vaches perdues manquent au pâturage de ce héros jusqu'à 6:00).
- Banc seulement : `NELFEPLAY_EVENEMENT=evt02[:delai_s[:duree_s]]` ouvre
  l'événement `delai_s` secondes réelles après l'arrivée du héros en ville.
  Journal : `Events: HAV-EVT-02 (evt02) opens`, `monsters in the town`, `cow k
  bitten`, `the demon is slain`, `ends: victory|cows saved at the end|failure`,
  `reward: ...`, `the zone closes, the village is peaceful again.`

### Musique des lieux du havre (`retro_musique.cpp`, branche `feat/musique-havre-9e`)

Table du user (11/12) ; un lieu absent de la table joue Tristram plus douce.

| Lieu (`place`) | Morceau | Humeur |
|---|---|---|
| `town` de jour / de nuit | Tristram (`music\dtowne.wav` du MPQ) | normale / plus douce avec le vent |
| `town` pendant un événement du village | Cavernes (`dlvlc`), Enfer (`dlvld`) pour un grand | normale |
| `tavern` (salle) ; près de la cuisine (cases 20-22, 20-22) | `nelfeplay\music\l03.wav` | normale ; lointaine |
| `tavern` pendant la fête | `nelfeplay\music\m10.wav` | normale (lointaine près de la cuisine) |
| `upstairs` | L03 (M10 pendant la fête) | plus douce et lointaine |
| `cellar` | Cathédrale (`dlvla`) | très basse |
| `gillian`, `healer`, `forge` | Tristram | plus douce |
| `witch`, `adria_cellar` | Cavernes | très basse |
| `cathedral` (nef) | Cathédrale | normale |
| `galerie` | Catacombes (`dlvlb`) | normale |
| `crypte` | Crypte de Hellfire (`dlvle` de `hfmusic.mpq`, lu même en Diablo), sinon Cavernes | normale |
| moment (mort de Tremain, Lightforge donnée, histoire de Gillian rendue) | Introduction (`dintro`), une fois | normale |

- Humeurs (gain en centièmes de dB, passe-bas) : normale 0 ; plus douce -500, 5 kHz ;
  nuit -500, 4 kHz et vent (bruit filtré à rafales lentes, synthétisé) ; lointaine
  -500, 1,1 kHz ; plus douce et lointaine -900, 1,4 kHz ; très basse -1400, 3 kHz.
- Une voix = un flux Aulib dont le décodeur enveloppe le décodeur WAV (ou MP3 du même
  nom) du jeu : boucle sans trou, fondu de la voix (puissance égale), gain et filtre
  de l'humeur, vent. Changement de morceau : fondu croisé de 2,5 s (1,2 s au premier) ;
  même morceau, autre humeur : glissement de 1,5 s, sans redémarrage. Le volume est
  celui de la musique du jeu ; musique coupée dans le menu = silence.
- Aucun morceau plus fort que Tristram : niveau propre de chaque piste (sonie moyenne
  ramenée à celle de `dtowne`, mesurée au labo : `dlvla` -2,1 dB, `dlvlb` -0,9,
  `dlvlc` -0,7, `dlvld` +2,6, `dlvle` -4,7, `dintro` -4,4), puis un niveleur lent
  (sonie courte du mélange mono tenue sous -18,5 dBFS, attaque 0,5 s, relâche 2 s)
  et un limiteur de crête (0,6, attaque immédiate, relâche 0,25 s). Au labo, sur les
  morceaux entiers : sonie des 6 s les plus fortes entre -19,8 et -21,1 dBFS, crête
  0,584 au plus (la nef sortait à -10,2 dBFS sur ses 6 s les plus fortes, crête 0,963).
- `music_start` ne joue rien tant que le havre tient sa musique et que le niveau chargé
  est un de ses lieux (`RetroMusiqueReplacesNative`) ; dans un donjon du havre
  (expédition), la musique du havre s'éteint en fondu sous la piste native.
- Nuit : lumière du village (`VillageHourLevel`) sous 24, jour au-dessus de 40.
- Fichiers fournis : `l03.wav` et `m10.wav` (PCM 16 bits stéréo 22 050 Hz, comme les
  musiques du MPQ ; préparés au labo : boucle en fondu calée sur les mesures pour L03,
  morceau entier suivi de 2,5 s de silence pour M10 ; sonie EBU R128 de Tristram).
  Absents : Tristram à leur place. Les musiques d'origine ne sont lues que dans le MPQ
  du joueur.
- Appels : `RetroMusiqueUpdate` (chaque tour du havre), `RetroMusiqueFete(bool)` (la
  fête de la taverne, pas encore codée), `RetroMusiqueEvenement(0|1|2)`,
  `RetroMusiqueMoment()`, `RetroMusiqueGameEnded()`.
- Banc : `NELFEPLAY_MUSIQUE_ESSAI` (jamais posée par RetroArch) fait lire
  `haven\musique_essai.txt` deux fois par seconde (`fete=0|1`, `evt=0|1|2`,
  `moment=<n>`). Journal : `Music: <lieu> -> <morceau> [<humeur>] (crossfade N ms
  from <morceau>)`, `Music: <lieu>: <morceau> <humeur> -> <humeur> (glide 1500 ms)`,
  `Music: <morceau> faded out in N ms`, `Music: night|day (light N/64)`.

### Animations sociales (havre, branche `feat/anim-sociales-9e`, 11/12)

- Module `retro_anim_sociales.{h,cpp}` : poses et gestes dessinés PAR-DESSUS
  l'allure native. Aucun état du jeu ne change : le héros reste en `PM_STAND`,
  rien ne part sur le réseau, rien n'entre dans la sauvegarde ; seule l'image
  choisie au dessin change (`DrawPlayer`, fantômes, habitants du village vivant,
  habitants natifs, figurants). Une pose s'arrête d'elle-même dès que le héros
  n'est plus debout et immobile, change de niveau ou d'apparence.
- Feuilles : fichiers CLX des assets (`nelfeplay\social\heros\<classe>_<armure>_<nom>.clx`,
  classe `guerrier|voleur|sorcier|moine`, armure `legere|moyenne|lourde` = `_pgfxnum >> 4` ;
  `nelfeplay\social\habitants\<habitant>_<nom>.clx`), lus tels quels à la demande
  (`LoadOptionalClxListOrSheet`) et gardés ; une feuille absente = l'allure native.
  Directions : 8 (S, SO, O, NO, N, NE, E, SE), 4 (SO, NO, NE, SE), 2 (SO, O) ou une
  seule, déduites du nombre de listes. Barde = feuilles du Voleur, Barbare = du
  Guerrier (même règle que `GetPlayerSpriteClass`, recopiée) ; `lute_play` réservé au Voleur et au Barde,
  `hammer_anvil` au Guerrier et au Barbare (par `_pClass`). Les feuilles des héros
  sont dessinées sans arme : l'arme disparaît pendant la pose.
- Fabriquées au labo depuis les PNG du user par
  `temp\interieurs\anim_sociales\outils\feuilles_clx.py` (palette de la ville,
  0 et 128-255 ; seules les planches BON du contrôle des héros) ; art dérivé de
  Blizzard : jamais dans ce dépôt, livré avec les assets du paquet.
- Branché : s'asseoir (`sit_chair` : entrée, attente, sortie quand le héros se
  lève par le bouton d'action ; coupé sans transition quand il part en marchant)
  sur toute place d'une table d'intérieur, une gorgée `sit_drink` toutes les 20 à
  35 s ; gestes des messages rapides (Bonjour, « je dois y aller » = `wave_hello`,
  « On part ? » et « Je peux rejoindre » = `beckon`, Un instant = `palm_stop`,
  Besoin d'aide = `call_help`, Bien joué = `clap`, Merci = `bow`) ; Gillian porte
  son plateau (`gillian_walk_tray`, `gillian_idle_tray`) quand elle sert dans la
  taverne ; fantômes assis (`seated`) et `anim` facultatif de `ghosts.json` ;
  `me.json` gagne `anim` (pose en cours, absent sinon).
- API pour les autres modules : `RetroAnimSociale`, `RetroAnimSocialeFin`,
  `RetroAnimSocialeHabitant`, `RetroAnimSocialeFigurant` (voir l'en-tête).
- Banc seulement : `NELFEPLAY_ANIM_BANC=1` lit `haven\anim_banc.json`
  (`{"seq":n,"cmds":[{"hero":"dance_a","loop":true},{"hero_end":true},{"gfx":34},
  {"folk":"gillian","anim":"tray"},{"figurant":"celia","feuille":"celia_walk","lieu":"town","de":[x,y],"a":[x,y]}]}`),
  exécuté quand `seq` change. Journal : `Social: <feuille> (n images, d directions)`,
  `Social: banc ...`, `Haven UI: gesture ...`.
- Livraison du 11/12 (12/12) : place du bar (`table.id == "bar"`, table SANS `stand` :
  depuis le comptoir sans tabourets du 12/12 le bar du paquet est debout et
  n'emploie plus ces feuilles) = tabouret haut
  `sit_barstool` (une direction, NO, le héros est tourné vers le comptoir ; à
  défaut `sit_chair`), aussi pour les fantômes assis au bar. Assis, un geste debout
  est traduit : `clap` -> `sit_clap` / `sit_barstool_clap`, `toast` et
  `drink_stand` -> `sit_drink` / `sit_barstool_drink`. Habitants : le geste
  `<h>_<nom>` passe avant la tenue du même nom (`gillian_serve` et
  `gillian_serve_walk`) ; une tenue se nomme aussi `<t>_walk` / `<t>_idle`.
  `RetroAnimSocialeImageHabitant` donne l'image en cours (à partir de 1) pour les
  événements de la livraison (Gillian `serve` image 5 : assiette posée ; Ogden
  `set_mug_table` image 5 : chope posée), à poser par l'appelant ;
  `RetroAnimSocialeHauteurHabitant` = 25 px pendant `dance_table` et `bow_table`
  (Gillian sur la table), appliqué au dessin de l'habitant et des figurants.

### Écran de fin d'expédition et de quête (`retro_recap_ui.cpp`, branche `feat/recap-havre-9e`, 12/12)

Le récapitulatif montré au retour au havre (`recap.json` de l'API, ou celui du
cœur après une expédition sur place) et, depuis le 12/12, à la fin d'une quête du
havre rendue (`Rendre` de `retro_quetes.cpp`, après la réplique du donneur) prend
le PANNEAU GAUCHE, au gabarit du journal de quêtes : cadre de pierre natif
(`data\quest.cel`), colonne de 257 pixels à partir de x 32, titre à y 28, aide
finie à y 322, intertitres de 22 pixels (police 12 dorée, filet 3 pixels sous les
lettres). Le jeu reste visible à droite. De haut en bas : titre (« Fin de
l'expédition » ou « Quête accomplie : <nom> », le nom à la couleur de son genre
sur une seconde ligne s'il ne tient pas), sous-titre (étage atteint ou chute,
durée, « En groupe » ; « Rendue à <donneur> »), EXPÉRIENCE (gagnée à droite ;
niveau et niveaux gagnés, barre du niveau atteint : l'avant en or sombre, le gagné
en or vif), OR, OBJETS (8 cases du sac natif `data\inv\inv.cel`, deux cellules de
haut, teintées par rareté comme l'inventaire par `InvDrawSlotBack`, icône réduite
de moitié au-delà d'une case comme dans les boutiques, « +N » dans la dernière
case ; le nom dans sa couleur au survol de la souris ou à la croix), MONSTRES TUÉS
(nombre ; « Uniques : » et leurs noms), QUÊTES (losange et couleur du genre, état
ou compte à droite, récompense reçue dessous), DÉSORMAIS (fin de quête : ce que la
quête change). Une section vide ne s'affiche pas ; quand tout ne tient pas, les
lignes se resserrent dans cet ordre : note, récompenses des quêtes, uniques sur
une ligne (noms entiers puis « et N de plus », ou leur nombre seul), quêtes
jusqu'à une (« et N de plus »), et en dernier les noms des uniques disparaissent
(« 137 dont 6 uniques » dans l'intertitre) pour rendre la place aux quêtes.
Jamais un nom coupé : un nom de quête trop long va à la ligne, son état passe
dessous ; l'étiquette d'un objet peut déborder du panneau sur le jeu. Budget :
une expédition riche (2 niveaux, 10 objets, 3 uniques, 3 quêtes) tient entière
sans les récompenses ; au-delà, le panneau résume. A, B, ENTRÉE, ÉCHAP, ESPACE ou un
clic hors des objets ferment ; la croix et les flèches parcourent les objets.

`recap.json` et `expedition.json` (`recap`) gagnent des champs facultatifs,
ignorés d'un cœur plus ancien : `curs` d'un objet (icône de l'inventaire,
`item_cursor_graphic` ; sans lui, l'icône est retrouvée par le nom : unique, puis
le nom de base le plus long qu'il contient), `uniques` (noms des uniques tués),
`kind`, `progress`, `reward` d'une quête, et pour une fin de quête `source`
`quest`, `quest_title`, `quest_kind`, `giver`, `note`. Le `hero.json` de
l'aventure solo relancée porte aussi `curs` et `uniques` ; l'API (1.9.249) ne
recopie encore que `name` et `quality` des objets. La lecture de `recap.json`
vit dans `retro_expedition.cpp` (`RetroRecapParse`), à côté de son écriture.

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

### États solo et politique de rembobinage

La release `.3` implémente `retro_serialize` et `retro_unserialize` pour le solo.
Les états capturent le monde courant en mémoire : joueurs, monstres, missiles,
collisions, objets, animations, quêtes, inventaires, coffre, marchands, niveaux
visités, générateur aléatoire et files de commandes du mode solo. La restauration
peut changer de niveau et démarrer une partie depuis le menu d'accueil, après
l'initialisation du core. Elle ne demande pas de sauvegarde native préexistante.
Un emplacement de héros existant n'est réutilisé que si son identité correspond ;
sinon un emplacement libre est réservé, sans écrasement arbitraire.

**NelfePlay interdit le rembobinage.** Ce choix appartient au lanceur : appliquer
[`nelfeplay-policy.cfg`](../Packaging/libretro/nelfeplay-policy.cfg), qui désactive
le rewind et ses raccourcis. Le core conserve la sérialisation pour les usages
solo hors NelfePlay. La déclaration `savestate_features = "serialized"` autorise
le mécanisme de rembobinage du frontend ; elle ne promet pas une simulation
reproductible à l'identique pour le runahead ou des films BSV déterministes.

Pour le rewind solo hors NelfePlay, prévoir un tampon RetroArch suffisamment grand :
`rewind_buffer_size = "256"` (Mo) est un point de départ. Le buffer sérialisé du
core a une taille fixe de 32 Mio + 112 octets ; le petit tampon par défaut peut
être insuffisant. Ce réglage n'active pas le rewind dans le profil NelfePlay.

Les états interactifs se prennent à une frontière de rendu stable, y compris
pendant un combat, un déplacement, la mort ou avec inventaire/fiche/livre de sorts/
carte ouverts. Ils sont refusés pendant un chargement de niveau ou une opération
modale : boutique, coffre, saisie d'or, chat, menu interne, narration, aide ou
Doom. Fermer cette interface pour sauvegarder. Un état chargé ferme les
transactions futures avant de rétablir les fenêtres compatibles enregistrées.
Les files de commandes solo sont restaurées pour ne pas rejouer les commandes
de la chronologie abandonnée.

L'API directe refuse **toute partie native multijoueur** et les lecteurs passifs.
Une restauration en réseau doit suivre le protocole de groupe ci-dessous.
Les fichiers d'état sont liés à la release, à l'édition et aux empreintes des
données de jeu ; une erreur de format, de checksum ou de contenu est refusée
avant modification du monde. Le son du mixeur n'est pas rembobiné avec les états
interactifs ; les replays et spectateurs reçoivent leur propre piste PCM.

### Sauvegarde de groupe coordonnée

Le core propose une sauvegarde de groupe pour **deux à quatre joueurs**, avec
l'hôte en première place et les autres places occupées sans trou. Le format 3
utilise les snapshots complets du moteur. Il peut capturer le donjon, les combats,
les déplacements et les personnages morts ; il ne se limite plus à la ville.
Chaque borne conserve son monde local, ses répliques de joueurs, son exploration
et ses deltas multijoueurs.

**Conditions :** la composition du groupe doit être stable, tous les participants
connectés, les changements de niveau terminés et les interfaces modales ci-dessus
fermées. La barrière bloque les nouvelles entrées, termine les commandes réseau
en attente et arrête les moteurs au même tour. La restauration ne réinjecte pas
les paquets d'une ancienne connexion réseau.

Pour enregistrer :

1. Attendre la fin des transitions et fermer les interfaces modales sur les bornes.
2. Sur l'hôte, choisir `save` pour `devilutionx_nelfeplay_checkpoint`, puis fermer
   le menu rapide de RetroArch.
3. Attendre la confirmation collective. Chaque moteur écrit son snapshot et
   vérifie son empreinte avant la validation du manifeste commun.
4. Replacer l'option sur `none` avant de redemander `save` : l'action est
   déclenchée par le **changement de valeur**.

Pour reprendre :

1. Recréer la session Netplay avec la **même release, les mêmes fichiers de jeu et
   le même mode de quêtes**.
2. Sélectionner les mêmes personnages dans les **mêmes places**. L'hôte crée une
   partie native, les invités la rejoignent ; attendre le groupe et fermer les
   interfaces modales. La reprise peut partir de cette nouvelle ville.
3. Sur l'hôte, choisir `resume`, fermer le menu rapide et attendre la confirmation.
   Chaque invité doit posséder sa partie du dernier checkpoint confirmé de l'hôte.
4. Replacer l'option sur `none` avant une autre demande identique.

L'identité du groupe repose sur les places, noms et classes ; elle ne remplace pas
l'identification des comptes NelfePlay. La reprise vérifie également l'édition,
le contenu, la release, le manifeste et les fichiers de chaque place. Un fichier
manquant, modifié ou issu d'une autre sauvegarde provoque un refus collectif.

### Fichiers et comportement en cas d’échec

Chaque borne écrit sous son dossier de sauvegardes de l’édition active :

```text
checkpoints/<identifiant>/seat-N/engine.bin
checkpoints/<identifiant>/seat-N/metadata.bin
checkpoints/<identifiant>/seat-N/manifest.bin
checkpoints/latest-seat-N
```

`N` va de `0` à `3`. `engine.bin` contient l'archive native en mémoire, les
champs complets supplémentaires, les deltas et l'exploration locale.
`metadata.bin` contient l'identité de la campagne et le tour commun. Le manifeste
associe les SHA-256 des fichiers de chaque place. Un nouveau checkpoint utilise
un nouvel identifiant ; la préparation ne remplace pas le checkpoint précédent.

Le format actuel est **3**. Les formats 1 et 2 des alphas précédentes sont refusés ;
créer un nouveau checkpoint avec cette release. `engine.bin` n'est pas une
sauvegarde native `.sv` et ne doit pas être renommé en fichier de personnage.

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

### Replay de la vue locale

Dans une session `play`, passer `devilutionx_nelfeplay_recording` sur `on`.
L'enregistrement commence à la prochaine scène capturable. Le fichier est
`replays/latest.npr`, sous le dossier de sauvegardes de l'édition. Repasser sur
`off` ferme le journal ; une fermeture normale de RetroArch le ferme également.
Un enregistrement précédent est conservé sous `recording-<identifiant>.npr`
avant la création d'un nouveau `latest.npr`.

Pour lire, relancer le core avec les mêmes données et
`devilutionx_nelfeplay_session = "replay"`. Le core lit `replays/latest.npr`
sans rejoindre une partie. Pour choisir une archive plus ancienne, en copier
le fichier vers `latest.npr` après avoir conservé le dernier enregistrement.
La vue ne contrôle pas de personnage et n'écrit pas de héros ou de coffre.

Le format `.npr` est un **journal compressé de la vue d'un joueur**, avec états
moteur successifs et son PCM 44,1 kHz stéréo. Les passages non restaurables
(menus, transactions, chargements) utilisent des images XRGB8888 avec le son ;
la lecture revient aux états moteur dès la prochaine frontière sûre. La capture
ne commence pas dans les menus précédant la première scène de jeu. Le format
est hybride et propre au core : ce n'est pas un film BSV ni une resimulation
des entrées réseau. Il n'offre pas de montage, de recherche temporelle ni de
mosaïque de quatre caméras. L'édition, la release et le contenu doivent correspondre.
Un fichier tronqué ou corrompu est rejeté ; ne pas le présenter comme complet.

### Spectateur sans place Diablo

Le spectateur est un client Netpacket supplémentaire, avec :

```ini
devilutionx_nelfeplay_session = "observer"
devilutionx_nelfeplay_view = "player2"
devilutionx_nelfeplay_netplay = "enabled"
```

Il rejoint la session RetroArch comme un client Netpacket ordinaire. Le rôle
`observer` doit être configuré **avant le chargement du core**. Il ne passe pas
par les menus de création/rejoindre de Diablo et ne réserve aucun des quatre
personnages. `player1` à `player4` désignent les places natives, pas les identifiants
des connexions du frontend. Le choix de vue s'applique au prochain lancement.

Le transport autorise au plus **quatre acteurs et quatre observateurs**. Chaque
observateur reçoit la vue et le son de la place choisie, directement ou via l'hôte.
Les données sont contrôlées, découpées et acquittées avec une fenêtre bornée ; un
spectateur lent ne doit pas bloquer les commandes de la partie. Il reçoit alors
des états plus espacés. Le tampon audio est limité à 200 ms par frame publiée,
ce qui peut produire des coupures sur une liaison trop lente.

Ce rôle est fourni par le core et utilise le Netpacket existant. Ce n'est pas le
mode « Watch »/spectateur standard de RetroArch. Le lanceur NelfePlay doit fournir
ces options au client caché et laisser la cinquième connexion atteindre le core.
La recette du relais réellement utilisé par NelfePlay reste distincte des tests
du transport et du frontend de validation.

### Limites générales

Les fonctions suivantes ne sont pas annoncées :

- runahead ou replay BSV déterministe des quatre joueurs ;
- rembobinage dans NelfePlay ou restauration unilatérale en multijoueur ;
- mosaïque de quatre écrans ou caméra libre hors de la vue enregistrée ;
- migration d'hôte et reprise transparente après une déconnexion.

**Une seule exécution du moteur est admise par chargement du module du core.**
Après avoir démarré le jeu, fermer complètement RetroArch et le relancer pour une
nouvelle session. Le moteur amont conserve certains objets globaux et sa
configuration en cache. Le frontend refuse un second chargement après cette
première exécution et demande un redémarrage lors d'un reset.

Sur une fermeture normale, le worker du jeu arrête son thread réseau, sauvegarde
le personnage multijoueur actif, libère la partie et rend le contrôle au frontend.
Le SDL privé ne voit que la manette virtuelle alimentée par RetroArch :
les manettes physiques de la machine ne sont jamais ouvertes par le core.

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
- les identifiants des acteurs sont associés à au plus quatre personnages ;
- les observateurs utilisent un rôle distinct et ne rejoignent pas le fournisseur natif ;
- le protocole et les tailles des messages doivent être validés à la réception.

Le rendu, le son et les entrées sont adaptés au frontend libretro. Une SDL statique
privée fournit les services attendus par le moteur ; elle ne doit pas exporter ses
symboles ou partager son état avec la SDL de RetroArch. Cela est particulièrement
important pour que son nettoyage SDL ne ferme pas la vidéo ou l'audio du frontend.

## Télémétrie APIExpose — ABI 3

Un instantané **en lecture seule**, de 512 octets, est déclaré dans la carte mémoire
libretro à l'adresse `0x00000000`. Il sert à lire l'état de la partie ; écrire dans
cette copie ne modifie pas le jeu. Les entiers sont little-endian.

| Décalage | Type / taille | Signification |
|---:|---|---|
| `0` | 4 octets | Signature ASCII `NPDX` |
| `4` | `u16` | Version d’ABI : `3` |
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
| `340` | `u32` | Mode : jeu `0`, replay `1`, observateur `2` |
| `344` | `u32` | Enregistrement : inactif `0`, actif `1`, fermé `2`, erreur `3` |
| `348` | `u32` | Lecture : initial `0`, attente/ouverture `1`, active `2`, fin `3`, erreur `4` |
| `352` | `u32` | Nombre de frames capturées ou appliquées |
| `356` | `u32` | Taille du dernier snapshot moteur ou insert vidéo |
| `360` | `u32` | Nombre de restaurations solo réussies |
| `364` | `u32` | Nombre de monstres actifs |
| `368` | `u32` | Nombre de monstres actifs ayant encore des points de vie |
| `372` | `u32` | Empreinte de diagnostic FNV-32 des monstres |
| `376` | `u32` | Nombre de missiles actifs |
| `380` | `u32` | Empreinte de diagnostic FNV-32 des missiles |
| `384` | `u32` | Niveau courant |
| `388` | `u32` | Phase de l'entrée automatique : `0` inactive, `1` attente des joueurs, `2` remise des places, `3` jonction, `4` en jeu, `5` reprise, `6` erreur |
| `392` | `u32` | Drapeaux : entrée automatique `1`, aventure `2`, hôte `4` |
| `396` | `u32` | Génération de `group.npa` |
| `400` | `u32` | Reprise : partie neuve `0`, monde exact `1`, héros seuls `2` |
| `404` | `u32` | Sauvegardes de groupe écrites depuis le lancement |
| `408` | `u32` | Place de la machine (`seat`) |
| `412` | 100 octets | Réservés |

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

Le lancement normal utilise `session=play`. Le client caché de spectateur doit
utiliser `session=observer` et une `view` explicite avant chargement, pour ne pas
occuper une place Diablo. La politique de lancement conserve le rewind désactivé,
y compris en Adventure. Les checkpoints multijoueurs passent par l'option
coordonnée du core, jamais par un chargement de state local sur un seul client.
La télémétrie reste une interface de lecture, sans certification de résultat.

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

Les résultats et limites de la release `.3` (et de l'incrément `.4`) sont consignés dans
[VALIDATION_NELFEPLAY.md](VALIDATION_NELFEPLAY.md). Une compilation Windows réussie
et une inspection PE ne constituent pas une recette d'exécution sous Windows.
Les scénarios de jeu utilisent les données de démonstration autorisées ; la
campagne complète, Hellfire et le relais de production demandent leur propre recette.

Historique : la release `1.6.0-dev-nelfeplay.2` a réussi le scénario complet de checkpoint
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
