# Validation de DevilutionX NelfePlay

La release **1.6.0-dev-nelfeplay.2**, au format de checkpoint **2**, a réussi une
sauvegarde coordonnée suivie d’un arrêt complet et d’une reprise dans **quatre
processus réels du core Linux**. Le scénario utilise `spawn.mpq`, la ville et un
frontend de test libretro avec un relais fiable en mémoire. La validation du
2 décembre 2026 ne couvre pas encore une session dans RetroArch/RetroBat, son
relais Internet, l’exécution Windows, Hellfire ou une campagne complète.

Rapports bruts conservés avec le dépôt :

- [Checkpoint à quatre processus](validation/checkpoint-report.json)
- [Chargement, interface libretro et cycle de vie](validation/smoke-report.json)

Les chemins absolus figurant dans ces rapports sont ceux de l’environnement de
recette d’origine ; les fichiers JSON sont les preuves conservées, les chemins
ne désignent pas des ressources installées sur la machine du lecteur.

## Compilations concernées

| Artefact | SHA-256 |
|---|---|
| `devilutionx_nelfeplay_libretro.so` | `b076632ab97fec0461a8949ccd43bef68c72852013d5cc7f0fbfbb7f787426e7` |
| `devilutionx_nelfeplay_libretro.dll` | `618444954d59919d09242e5b6af312702ea98032972446c8377e07901c489352` |

Le core Linux ci-dessus est celui exécuté dans les deux rapports. La DLL Windows
x64 a été compilée et ses imports/exports inspectés ; son exécution sous Windows
reste à valider. Une nouvelle compilation peut avoir une empreinte différente,
même si le numéro de release est conservé.

## Résultat de la reprise à quatre

Le harness crée les personnages par les menus ordinaires et envoie les entrées
manette/clavier. Il ne modifie pas la mémoire du moteur et ne contourne pas les
conditions d’admission au checkpoint. Chaque processus utilise son propre
dossier de sauvegardes. Les échanges réseau traversent l’interface Netpacket du
core et le relais du harness.

| Étape vérifiée | Résultat observé |
|---|---|
| Première session | Quatre joueurs dans une partie commune ; identifiants de transport `0`, `7`, `222`, `50000` associés aux quatre places Diablo |
| Déplacements avant sauvegarde | Chaque joueur se déplace indépendamment ; les quatre moteurs convergent vers les mêmes positions |
| Objet au sol | Le premier joueur pose sa massue de départ ; les quatre vues détectent un objet supplémentaire et la même empreinte des objets au sol |
| Sauvegarde coordonnée | Les quatre participants confirment le même identifiant et le **tour 376** ; durée mesurée : **4,828 s** |
| Modification après sauvegarde | La massue est ramassée, l’inventaire et le sol changent, puis les personnages se déplacent |
| Arrêt complet | Les quatre processus se ferment avec le code `0`, sans terminaison forcée ; **2,035 s** pour le groupe |
| Nouvelle session | Quatre nouveaux processus, mêmes personnages et places ; identifiants de transport renouvelés : `0`, `1024`, `23`, `65534` |
| Fichier invité corrompu | Le groupe refuse la reprise ; états des joueurs et du monde, compteurs de réussite et marqueurs du dernier checkpoint restent inchangés |
| Réparation puis reprise | Après restauration du fichier de test, les quatre participants reprennent le même checkpoint au tour **376** ; durée mesurée : **4,983 s** |
| Comparaison après reprise | Les champs de personnages et les empreintes d’inventaire, sol, coffre, marchands et quêtes correspondent aux valeurs sauvegardées ; or et expérience correspondent également |
| Reprise du jeu | Les quatre moteurs avancent au-delà du tour sauvegardé ; la massue restaurée peut être ramassée et les quatre déplacements indépendants convergent |
| Second arrêt complet | Les quatre processus se ferment avec le code `0`, sans terminaison forcée ; **2,043 s** pour le groupe |

Les durées sont celles de cette recette, avec les barrières et attentes de
coordination. Elles ne constituent pas une mesure de performances sur Internet
ou sur une borne donnée.

Les champs de personnage comparés sont le nom, l’activité, la classe, le niveau,
le niveau de donjon, la position, les points de vie et le mana avec leurs maxima.
Les comparaisons d’inventaire, sol, coffre, marchands et quêtes utilisent les
empreintes de diagnostic de l’ABI 2. Le test exerce un changement réel
inventaire/sol avec la massue, ainsi que des déplacements. Les personnages sont
encore au niveau 1, avec zéro expérience, et leurs coffres sont vides ; cette
recette ne démontre donc pas une reprise après des dépôts dans le coffre ou une
progression avancée des quêtes.

### Défaut découvert et corrigé pendant la recette

La conversion historique des identifiants d’objets dans les sauvegardes de la
démonstration transformait le parchemin de Phasing en un autre identifiant au
retour de lecture. Ce défaut a été identifié dans les stocks des marchands :
leurs empreintes différaient après la première reprise.

Les archives internes de checkpoint conservent désormais les identifiants
actuels du moteur pour **tous** les enregistrements d’objets : joueurs,
inventaires, objets au sol, coffre et marchands. Un marqueur obligatoire protège
ce format, et les prototypes au format 1 sont refusés. Les sauvegardes natives
ordinaires conservent leur conversion historique. La recette finale conserve
exactement les empreintes de marchands des quatre joueurs.

## Vérifications complémentaires

| Vérification | Portée et résultat |
|---|---|
| Smoke test Linux du core final | Réussi : 25 exports libretro, 174 images dont 169 non noires, 127 890 frames audio et 45 lots audio non nuls, télémétrie ABI 2, refus d’un fichier MPQ endommagé et déchargement propre |
| Codec des deltas | Réussi : aller-retour canonique, ordre des tables de hachage sans effet, capture sans mutation du monde, objets/monstres/portails/quêtes/cartes, rejet de 3 507 préfixes tronqués et de données incohérentes sans installation partielle |
| Codec des objets | Réussi : fonctions réelles de sérialisation et chiffrement, régression Phasing, 168 identifiants dans quatre profils jeu complet/démonstration × Diablo/Hellfire ; comportement des sauvegardes natives ordinaires inchangé |
| AddressSanitizer et UndefinedBehaviorSanitizer | Réussis pour les harnesses des codecs de deltas et d’objets ; LeakSanitizer désactivé car indisponible sous ptrace dans cet environnement |
| Windows x64 | Compilation et inspection des imports/exports réussies ; exécution non réalisée |

Les tests de codec Hellfire couvrent les formats et identifiants, pas une partie
Hellfire chargée avec ses ressources. Le test de chargement dans le menu ne
remplace pas le scénario multijoueur ; les deux rapports sont séparés pour
conserver cette distinction.

## Reproduire et compléter

Depuis une compilation Linux configurée avec `compile_commands.json` :

```sh
python3 test/nelfeplay/run_delta_test.py --build-dir build-nelfeplay-linux
python3 test/nelfeplay/run_item_test.py --build-dir build-nelfeplay-linux
python3 test/nelfeplay/libretro_checkpoint.py --core build-nelfeplay-linux/devilutionx_nelfeplay_libretro.so --content /path/to/spawn.mpq --assets build-nelfeplay-linux/assets --output checkpoint-results --test-rejection
```

Les instructions de compilation et les autres harnesses figurent dans
[Packaging/libretro/BUILD.md](../Packaging/libretro/BUILD.md). Les données
commerciales du jeu ne sont pas incluses.

Les validations restantes portent sur l’exécution de la DLL dans RetroArch sous
Windows, le lobby et le relais effectivement utilisés par NelfePlay, les
coupures pendant chaque phase de coordination, et une campagne Diablo/Hellfire
avec combats, niveaux visités, quêtes avancées et coffres remplis. Cette release
reste une **alpha de développement** ; son checkpoint de ville a une preuve de
reprise à quatre processus dans le périmètre décrit ci-dessus.
