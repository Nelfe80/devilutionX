# Validation de DevilutionX NelfePlay 1.6.0-dev-nelfeplay.3

La recette de la version 3 utilise le **vrai moteur**, ses menus et ses commandes
ordinaires, avec la démonstration officielle `spawn.mpq`. Elle a vérifié des
états solo en ville et en combat, des retours successifs par l’API libretro,
le rechargement d’un combat dans un processus neuf, des checkpoints coordonnés à
quatre, ainsi qu’un cinquième client observateur et la relecture indépendante
d’un enregistrement. Les manipulations sont faites par un frontend de test
ctypes ; les tests ne modifient pas directement la mémoire du jeu.

Les rapports indiquent le SHA-256 exact du binaire exécuté. Plusieurs candidats
ont servi aux scénarios complets ; la compilation livrée reçoit en plus les
régressions ciblées de fin de recette. Une compilation et une inspection des
exports Windows ne sont pas assimilées à une exécution sous Windows.

## Rapports conservés

| Rapport | Preuve principale |
|---|---|
| [Démarrage, commandes et audio](validation/smoke-v3.json) | Vrai core candidat 6, 174 frames vidéo, audio non nul et 25 exports publics |
| [États solo, niveaux et combat](validation/solo-state-v3.json) | Captures/restaurations réelles, six états restaurés dans l’ordre inverse, changement de niveau et combat |
| [Chargement depuis un menu neuf](validation/bootstrap-v3.json) | Binaire livré, candidat 7 : rechargement d’un état de combat dans un nouveau processus avec un dossier de personnages vide |
| [Checkpoint de ville à quatre](validation/checkpoint-town-v3.json) | Arrêt des quatre processus, nouveaux identifiants réseau, fichier invité corrompu refusé, reprise et poursuite du jeu |
| [Checkpoint de donjon à quatre](validation/checkpoint-dungeon-v3.json) | Hôte au niveau 1, trois invités en ville ; quatre processus neufs, restauration des quatre mondes et poursuite des tours |
| [Replay et observateur](validation/replay-observer-v3.json) | Quatre joueurs, observateur sans place native, audio, menus enregistrés et relecture dans un processus indépendant |
| [Inspection des binaires livrés](validation/binaries-v3.json) | SHA-256, tailles, exports et dépendances des candidats 7 Linux et Windows |

Ces fichiers ne contiennent ni MPQ, ni personnages, ni bandes `.npr`, ni états
`.state`. Les chemins absolus qu’ils mentionnent sont ceux de la machine de
recette ; ils ne sont pas des chemins à recréer sur la machine du lecteur.
Les anciens rapports `checkpoint-report.json` et `smoke-report.json` concernent
la version 2 et restent uniquement des pièces historiques.

## Binaires livrés et dernier incrément

| Plateforme | SHA-256 du core livré, candidat 7 |
|---|---|
| Linux x64 | `d235107df8efa1ed88ee8451dc1b9071120aea5fa7e06ae44bcb3df5ec7815a7` |
| Windows x64 | `b7c7120a22101112b29bc74af32bcc2f70d702b0000139e44cf10fd616151c21` |

Les scénarios de démarrage, reprise de donjon à quatre, replay et observateur
ont réussi sur le candidat 6 Linux, de SHA-256
`f01dc9378cdc68066161ddf63326f193262fb9ec2abd5d94ed79d91d41b9bc69`.
Le candidat 7 ajoute uniquement l’appel `ClearPanBtn()` dans la remise à zéro
des entrées après une restauration : il vide aussi les boutons privés du panneau
pour éviter qu’un relâchement ultérieur déclenche une ancienne action.
L’incrément a recompilé `controls/plrctrls.cpp` et relié chaque core ; il ne
modifie ni le codec, ni le protocole, ni le format des états.

Après cet incrément, le chargement du combat depuis un nouveau processus a été
réexécuté avec succès sur le **fichier Linux livré**. Les deux fichiers livrés
ont chacun exactement 25 exports `retro_*`, sans symbole SDL ou moteur public.
La DLL de 13 426 843 octets n’importe que 13 DLL système Windows ; le core Linux
fait 7 737 840 octets. Aucun retrait de symboles n’a été effectué après ces
vérifications. Les scénarios complets antérieurs ne sont pas présentés comme
ayant tous été réexécutés sur le candidat 7.

## États solo, retours successifs et combat

Le scénario complet du candidat 4 a créé un héros neuf, attendu le début de la
simulation, puis utilisé uniquement les boutons et le clavier ordinaires.
La navigation contourne les obstacles de la ville et utilise l’entrée de la
cathédrale. Le test attend que le niveau soit chargé **et que les tours du moteur
reprennent** avant de demander une capture ; le numéro de destination d’un
personnage peut changer pendant l’écran de chargement.

| Étape | Résultat observé |
|---|---|
| État initial | Capture en ville au tour 11, position `(75, 68)`, puis restauration exacte |
| Données invalides | Trois cas rejetés sans modifier l’état courant : données vides, préfixe tronqué et en-tête altéré |
| Déplacement | Déplacement réel suivi d’un retour aux positions et aux champs sauvegardés |
| Séquence de rewind | Six états restaurés dans l’ordre inverse aux tours `57, 49, 39, 31, 24, 17` ; projections publiques identiques à chaque capture |
| Changement de niveau | Entrée réelle au niveau 1, capture au tour 956, retour à l’état de ville puis restauration du donjon |
| Avant le combat sauvegardé | Tour 1125, vie brute 3956, expérience 88, 120 monstres vivants |
| Après le combat | Un ennemi supplémentaire vaincu : vie brute 3708, expérience 187, 119 monstres vivants |
| Restauration du combat | Retour exact aux positions, vie, mana, inventaire, expérience et empreintes des monstres de la capture ; la simulation recommence ensuite à avancer |

Les valeurs de vie sont les entiers internes du moteur, pas le nombre de points
présenté par l’interface. Les empreintes diagnostiques des monstres couvrent les
identifiants, positions, points de vie et modes. La scène de combat choisie ne
contenait pas de missile actif ; elle ne prouve donc pas à elle seule une
restauration visuelle de tous les sorts.

Le candidat 7 livré a chargé cet état de combat **depuis le menu d’un nouveau
processus**, sans héros préexistant. La demande faite avant l’initialisation a
été refusée proprement. Une fois au menu, le chargement a pris 0,209 s sur la
machine de recette, a rétabli la projection exacte au tour 1125, puis le jeu a
continué jusqu’au tour 1135. Cette durée décrit cette exécution, pas une garantie de performance
pour une borne.

Le test de rewind reproduit les appels publics `retro_serialize`, `retro_run`
et `retro_unserialize` dans l’ordre inverse. Il ne valide pas l’interface de
rewind de RetroArch sur un poste utilisateur. RetroArch 1.20 a pu charger et
exécuter le core dans une session Linux sans affichage ; l’interface graphique
et ses raccourcis n’ont pas été testés dans cet environnement.

Le buffer libretro a une taille fixe de **33 554 544 octets**. La configuration
conseillée pour essayer le rewind solo hors NelfePlay réserve 256 Mio. La
politique fournie `nelfeplay-policy.cfg` désactive le rewind dans NelfePlay ; elle
ne retire pas l’API de sauvegarde du core pour son utilisation solo séparée.
Les appels directs d’état sont refusés pendant une partie native multijoueur :
la sauvegarde réseau utilise le coordinateur du groupe.

## Checkpoints de groupe

Le scénario de ville au format 3 a réussi avec quatre moteurs et des dossiers
de personnages distincts. Il vérifie les quatre places natives avec des
identifiants réseau non contigus, les mouvements indépendants, une massue posée
au sol, un checkpoint commun, puis le ramassage et de nouveaux déplacements.

Les quatre processus sont fermés, puis recréés avec d’autres identifiants de
transport et les mêmes héros. L’altération de `engine.bin` chez un invité fait
refuser la reprise par le groupe : les états courants, les compteurs de réussite
et les marqueurs du dernier checkpoint restent inchangés. Après réparation du
fichier de test, la reprise rétablit les personnages et les empreintes
d’inventaire, sol, coffre, marchands et quêtes. Les quatre moteurs avancent, la
massue restaurée peut être ramassée et chacun peut se déplacer de nouveau.

Une seconde recette a utilisé un **checkpoint réellement créé avec l’hôte dans
le premier donjon et les trois invités en ville**. La sauvegarde du candidat 5
contient le monde chargé de l’hôte, avec 194 monstres, au tour commun 1176. Les
quatre processus ont été fermés ; quatre nouveaux processus du candidat 6,
avec les identifiants réseau `0`, `1001`, `2002`, `3003`, démarrent d’abord tous
en ville, puis reprennent le checkpoint.

Les positions, attributs des quatre personnages, empreintes d’inventaire, sol,
coffre, marchands, quêtes et champs des monstres correspondent aux quatre vues
locales sauvegardées. Les quatre simulations avancent après la libération de la
barrière ; les quatre processus se ferment avec le code `0`, sans terminaison
forcée. La reprise a pris 1,821 s lors de cette exécution.

La première collecte du checkpoint avait attendu à tort de voir le statut
« sauvegardé » au tour exact de la barrière ; ce statut peut être présenté au
tour suivant. La recette de reprise utilise les mesures publiques du statut
« préparé » au tour exact, ainsi que les quatre lots déjà validés et enregistrés.
Elle démontre une reprise avec des joueurs sur deux niveaux différents ; elle
ne constitue pas un combat multijoueur exécuté et annulé. Le combat annulé est
celui de la recette solo ci-dessus.

Les checkpoints sont des lots coordonnés et vérifiés, conservés localement pour
chaque place. Ces tests ne remplacent pas une campagne complète avec toutes les
quêtes, tous les changements de niveau et des coffres remplis.

## Replay et cinquième client observateur

Le scénario complet du candidat 6 enregistre une courte partie de ville à quatre
avec mouvements et ouverture/fermeture du menu. Un client supplémentaire suit
la vue du deuxième joueur, puis la bande est relue hors ligne dans un nouveau
processus.

| Vérification | Résultat observé |
|---|---|
| Bande | 133 frames : 102 états moteur, 31 inserts vidéo de menu et 4 images clés |
| Taille et durée | 956 734 octets pour 87 910 832 octets décompressés ; 5,500 s enregistrées |
| Audio enregistré | 27 frames contiennent du PCM non nul |
| Intégrité | Décompression de toutes les frames, vérification des deltas XOR et des CRC |
| Observateur | Endpoint supplémentaire `65534`, vue du joueur 2 ; le masque des quatre places Diablo reste `15` |
| Fidélité de l’observation | 32 snapshots appliqués ; joueurs, empreintes du monde et champs de combat identiques à la vue source comparée après déplacement ; 20 lots audio non nuls |
| Lecture seule | Actions de jeu ignorées, création directe d’un nouvel état refusée, fichiers natifs de personnage/coffre inchangés octet pour octet |
| Fermeture | Cinq codes de sortie `0`, aucune terminaison forcée |
| Relecture indépendante | 133 frames consommées dans un processus neuf, réseau désactivé ; état final identique à la source, 50 lots audio non nuls et fichiers natifs inchangés |

La bande représente **une vue de joueur** et les répliques présentes dans ce
moteur. Elle associe états, son et inserts vidéo pour les passages non
sérialisables ; elle ne resimule pas quatre joueurs à partir de leurs entrées.
L’observateur suit une vue choisie, sans caméra libre ni mosaïque de quatre vues.
Ces mesures de taille concernent ce scénario court et ne prédisent pas le débit
nécessaire sur Internet ou dans une longue bataille.

## Vérifications automatiques complémentaires

Les bancs de transport, de fournisseur natif et de file solo loopback ont réussi
respectivement **3 207**, **13 785** et **4 280** assertions. Le banc de replay et
d’observation a réussi **9 706** assertions avec **6 191** paquets relayés. Les
exécutions AddressSanitizer et UndefinedBehaviorSanitizer ont réussi ;
LeakSanitizer est désactivé dans cet environnement où ptrace n’est pas disponible.

Le stockage vérifie notamment les empreintes SHA-256, les limites de fichiers,
les manifestes tronqués, les identifiants de chemin, les marqueurs atomiques et
le refus des lots altérés. Son banc a réussi **427 vérifications** et **28 jeux
de données SHA-256** comparés à `hashlib` de Python.

## Reproduire

Les ressources commerciales ne sont pas fournies. Après compilation, indiquer
son propre `DIABDAT.MPQ`, ou la démonstration officielle `spawn.mpq`, ainsi que les
assets construits avec le même core :

```sh
python3 test/nelfeplay/libretro_smoke.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output smoke-results
python3 test/nelfeplay/libretro_solo_state.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output solo-results
python3 test/nelfeplay/libretro_state_bootstrap.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --state solo-results/combat.state --output bootstrap-results
python3 test/nelfeplay/libretro_checkpoint.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output checkpoint-results --test-rejection
python3 test/nelfeplay/libretro_group_adventure.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output dungeon-group-results
```

La recette replay/observateur prend un dossier contenant `saves-0` à `saves-3`
créés par une recette multijoueur précédente :

```sh
python3 test/nelfeplay/libretro_replay_observer.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --heroes /path/to/four-player-hero-directories --output replay-observer-results
```

Les instructions de build et le contenu du paquet figurent dans
[Packaging/libretro/BUILD.md](../Packaging/libretro/BUILD.md). Les packages
Windows contiennent le manifeste des imports/exports ; les empreintes des
fichiers livrés sont dans `SHA256SUMS`.

## Limites de cette recette

La DLL Windows x64 est compilée et inspectée, mais n’a pas été exécutée sous
Windows. Wine a échoué pendant sa propre initialisation, avant le chargement du
core. Le lobby et les relais Internet utilisés par RetroArch/NelfePlay, RetroBat,
les variations de réseau et une campagne Diablo/Hellfire complète restent à
valider sur les postes concernés. Les tests de démonstration et les tests de
codecs ne sont pas présentés comme une partie Hellfire exécutée.

Le `.so` Linux livré référence `GLIBC_2.38` et `libz.so.1`. Une distribution
plus ancienne peut nécessiter une recompilation sur sa propre base système.

## Incrément `.4` : entrée automatique et sauvegarde d'aventure

Recette sous **RetroArch 1.22.2** pour Windows (et non un frontend de test),
avec le DLL Windows de la CI du commit `55f8da0b` (SHA-256
`1e2281543a8658c7499568bde257cdf60edfc3c13a6e5d17af82ae6a5d57a384`), le jeu
complet chargé par son **dossier** `diablo.game`, trois instances sur une même
machine (un hôte et deux invités Netplay), sans aucune pression dans les menus
de Diablo.

| Phase | Résultat observé |
|---|---|
| Entrée automatique à 3 | Les trois instances sont en jeu 20 à 41 s après le lancement : places natives 0, 1, 2 selon les places 1, 2, 3, héros nommés d'après le nom d'utilisateur, classes de l'option |
| Sauvegarde de départ | `group.npa` écrit par l'hôte avec les trois parts environ 10 s après l'entrée |
| Sauvegarde demandée par fichier | `save.request` traité en 2 à 3 s ; fichier d'environ 470 Ko pour trois places en ville |
| Arrêt et relance, dossiers des invités effacés | Reprise exacte : positions, classes, niveaux et vie identiques sur les trois vues, statut de checkpoint 6, en 1 à 7 s après l'entrée |
| Relance à deux joueurs | Partie neuve avec les héros des places 1 et 2 ; le héros de la place 3 reste dans le fichier |
| Retour à trois joueurs puis reprise | Héros de l'aventure dans une partie neuve, puis reprise exacte après une nouvelle sauvegarde |
| Fermeture | Les trois RetroArch se ferment avec le code 0 en moins de 3 s |

Les dossiers `.netplay` créés par RetroArch chez les invités restent vides.
Une première demande de reprise automatique peut être annulée pendant que les
invités finissent de rejoindre ; elle est retentée seule et réussit.

**Limite de RetroArch découverte par cette recette.** RetroArch 1.22 dimensionne
les tampons réseau d'un core déclarant `RETRO_SERIALIZATION_QUIRK_MUST_INITIALIZE`
à `NETPLAY_MAX_STALL_FRAMES × 16` octets (960). Un paquet Netpacket plus gros
bloque la connexion : des morceaux de 8 Kio coupent les tours natifs et les
joueurs sont exclus par le délai réseau du jeu ; 32 Kio provoquent une
déconnexion. Les transferts de l'entrée automatique utilisent donc des morceaux
de 640 octets. Le canal du spectateur, qui emploie des morceaux de 8 Kio, n'a
pas été recetté sous RetroArch et doit l'être avant usage.

Non couvert par cette recette : un donjon sauvegardé puis repris par ce
chemin (couvert pour le checkpoint lui-même par la recette de la version `.3`),
le choix de classe par la liste seule (`class = ask`), une manette physique
branchée sur la machine de recette, le relais RetroArch et deux machines
distinctes.

## Incrément `.5` : reprise exacte quel que soit l'hôte

Recette sous **RetroArch 1.22.2** pour Windows avec le DLL de la CI du commit
`35022048` (SHA-256
`d49845d8086b9938e882b6f6c436850705614ad46f9dbc71f475332d38222bad`). Trois
joueurs A, B et C ont chacun leur dossier de sauvegardes et leur identité
(`adventure/player.ini`). Le fichier de groupe de la dernière sauvegarde est
copié chez le nouvel hôte avant son lancement, comme le fera le lanceur.

| Phase | Hôte, ordre de connexion, places de salle | Résultat |
|---|---|---|
| H1 | A, puis B, puis C ; places A1 B2 C3 | Places natives A0 B1 C2, sauvegarde |
| H2 | B, puis C, puis A ; places B1 C2 A3 | Places natives retrouvées (B1, C2, A0), l'hôte coordonne depuis la place 1 ; les trois vues montrent les héros, positions et vies de la sauvegarde |
| H3 | C, puis A, puis B ; places C1 A2 B3 | Places natives C2, A0, B1, reprise exacte depuis la sauvegarde faite sous l'hôte B |
| H4 | B, puis A (deux joueurs) ; places B1 A2 ; classe imposée « sorcerer » | Partie neuve ; B garde sa voleuse, A son guerrier (retrouvés par identité malgré l'échange des places) ; le héros de C reste dans le fichier |

Défaut corrigé par cette recette : un hôte sur une autre place native que 0
se déclarait connecté sur la place 0. Un invité attendait alors les données
de niveau d'une place vide et les joueurs étaient exclus par le délai réseau.
Les données de niveau d'un nouvel arrivant sont désormais toujours servies
par l'hôte.

## Incrément `.6` : branches d'aventure et fichier de groupe partagé

Recette sous **RetroArch 1.22.2** pour Windows avec le DLL de la CI du commit
`23fecf59` (SHA-256
`97adca943e2d0e0f250378329002aed07eb5c49d3df0197fc2648d099c532bd1`). Joueurs
A, B, C et D, chacun avec son dossier et son `player.ini` (places, branche,
reprise d'un héros) ; le lanceur est simulé : `roster.json` chez l'hôte et
fichier de tête de la branche (ou copie de la tête de la branche parente)
posé chez l'hôte.

| Phase | Groupe | Résultat |
|---|---|---|
| H1 | branche 1 : A (hôte), B, C | partie neuve, deux sauvegardes |
| H5 | branche 2 depuis la 1 : D remplace C à la place 3 | monde exact, D joue le héros de C ; le nouveau fichier attribue ce héros à D (héritage C) ; la tête de la branche 1 est intacte |
| H6 | branche 1 : C revient, hôte B | monde et héros de la branche 1 (pas ceux de la branche 2) |
| H7 | branche 3 depuis la 1 : A et B seuls | partie neuve, héros gardés malgré une classe imposée différente ; le héros de C reste dans le fichier |
| H8 | branche 1 : hôte C, connexion C, A, B | monde exact (non-régression `.5`) |
| H9 | quatre joueurs, partie neuve | sauvegardes à quatre |

Après chaque sauvegarde, tous les joueurs ont le même `group.npa` (même
empreinte). Réception mesurée : 470 Ko (trois places) en 2,7 à 12 s par
invité ; 637 Ko (quatre places) en 9,5 à 30 s pour trois invités servis
ensemble (environ 60 Ko/s au total). Aucun joueur n'a été exclu pendant ces
envois ; l'effet sur la fluidité n'a pas été mesuré image par image.
