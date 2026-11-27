# SUBench — annexe des paramètres (format `subench-1`)

Cette annexe fige tout ce qu'il faut pour que deux machines fassent **exactement le même travail** : graines, tailles, seuils de validation, résultats attendus. Elle complète le cahier des charges.

**Règle :** si une valeur de cette annexe change, le résultat n'est plus comparable aux anciens JSON. Il faut alors changer le nom du format (`subench-2`), recalculer `src/references.h` avec `make references` et le noter dans le journal des versions.

## 1. Conventions

| Élément | Valeur |
| --- | --- |
| Tailles | Unités binaires : 1 Kio = 1 024 o, 1 Mio = 1 048 576 o, 1 Gio = 1 073 741 824 o |
| Débits mémoire et calcul | Go/s décimaux (10⁹ octets par seconde) |
| Débits de stockage | Mo/s décimaux (10⁶ octets par seconde) |
| Temps | Horloge monotone du système (`CLOCK_MONOTONIC`) |
| Ordre des octets | Petit-boutiste (x86-64, ARM64, ARMv7 de la Vita) |
| Fuseau horaire | Forcé à UTC par le programme (dates de l'archive ZIP) |

## 2. Générateur pseudo-aléatoire

Toutes les données générées viennent de **xoshiro256\*\***, amorcé par **splitmix64**. Le tirage dans [0, n) se fait par rejet, donc sans biais et identique partout.

Graine globale : `SUBENCH_GRAINE = 0x5355424E43480001`. Chaque usage la combine par OU exclusif avec sa propre constante :

| Usage | Graine |
| --- | --- |
| Matrice du système d'équations | `SUBENCH_GRAINE ^ 0x6A055` |
| Contre-vérification du crible (blocs tirés au sort) | `SUBENCH_GRAINE ^ 0xC1B1E` |
| Permutation de l'escalier des caches | `SUBENCH_GRAINE ^ taille_de_la_zone` |
| Structure de 80 Mio | `SUBENCH_GRAINE ^ 0x80` |
| Réserve de 64 Mio pour le stockage | `SUBENCH_GRAINE ^ 0x5707` |
| Fichier n° i des petits fichiers | `SUBENCH_GRAINE ^ (0x50E717 + i)` |
| Données des empreintes en mémoire | `SUBENCH_GRAINE ^ 0x4A54` |
| Dossier de référence du ZIP | `SUBENCH_GRAINE ^ 0x21F` |

## 3. Protocole

| Paramètre | Valeur |
| --- | --- |
| Repos avant départ | Charge CPU sous 10 % pendant 10 s d'affilée, 90 s d'attente au maximum (dépassement noté) |
| Passes | 3 par test ; 1 pour les courbes (endurance CPU, cache rapide du SSD) |
| Valeur mise en avant | Médiane des passes |
| Écart | (max − min) / min × 100, sur chaque métrique |
| Seuil « non similaire » | Écart de la métrique principale supérieur à 5 % |
| Pause entre familles | Jusqu'à température de départ + 5 °C, 120 s au maximum |
| Capteurs | Relevés toutes les 0,5 s pendant chaque passe (température max., fréquence moyenne) ; énergie RAPL avant/après |
| Endurance CPU | 60 s en Express et avec `--test`, 300 s en Standard |
| Test « 1 cœur » | Premier CPU utilisable, ou celui donné par `--cpu` |
| Test « tous les cœurs » | Un thread par CPU logique utilisable, chacun fixé sur son CPU |

## 4. Compilation de référence

| Paramètre | Valeur |
| --- | --- |
| Compilateur | Clang de préférence, sinon GCC (noté dans le JSON) |
| Options | `-O2 -std=c11 -ffp-contract=off`, cible de base de l'architecture (pas de `-march=native`) |
| Calcul pur (`t_cpu.c`) | Vectorisation automatique interdite : `-fno-vectorize -fno-slp-vectorize` (Clang) ou `-fno-tree-vectorize` (GCC) |
| Compression | miniz 3.0.2 (MIT), intégrée au programme |

## 5. Charges et validations

### Calcul

| Test | Charge canonique | Validation | Résultat attendu |
| --- | --- | --- | --- |
| `cpu.chaine` | 10⁹ itérations de `x = x + ((x >> 3) XOR 0x9E3779B97F4A7C15)`, 64 bits non signé, x = 1 au départ | Exacte | `0x02bb6b25dbd36f31` |
| `cpu.indep` | 4 accumulateurs (1, 2, 3, 4) × 10⁹ itérations, constantes `0x9E3779B97F4A7C15`, `0xBF58476D1CE4E5B9`, `0x94D049BB133111EB`, `0xD6E8FEB86659FD93` | Exacte (xxHash64 des 4 valeurs) | `0x7d69c15710c6f234` |
| `cpu.crible` (Chrono) | Crible segmenté, 1 octet par impair, blocs de 256 Kio (524 288 entiers), de 2 à 10⁹ | Exacte | 50 847 534 premiers |
| `cpu.crible.compteur` | Même crible pendant 30 s sur un cœur ; bloc terminé après l'échéance ignoré | Exacte : 3 blocs tirés au sort recomptés par Miller-Rabin déterministe (12 premières bases) | — |
| `cpu.gauss` | Matrice 2 000 × 2 000 double, valeurs uniformes dans [−1, 1], diagonale + 2 000 ; second membre b = A·x avec xᵢ = 1 + (i mod 7) × 0,125 ; Gauss avec pivot partiel, stockage par lignes | Tolérance : résidu ‖Ax − b‖∞ / (‖A‖∞ ‖x‖∞) < 10⁻¹² | — |
| `cpu.texte` | Entiers 0 à 99 999 999 en décimal, un par ligne, blocs de 1 Mio, xxHash64 calculé au fil de l'eau | Exacte | `0xb30c61d671ab666f`, 888 888 890 octets |

### Mémoire

| Test | Charge canonique | Validation | Résultat attendu |
| --- | --- | --- | --- |
| `mem.escalier` | Zones de 4 Kio à 256 Mio (puissances de 2), nœuds de 64 octets, permutation de Sattolo (cycle unique) ; un tour de préchauffage puis 16 777 216 accès | Exacte : position finale = `ordre[16 777 216 mod n]` | — |
| `mem.structure80` | 10 485 760 mots de 64 bits ; 67 108 864 lectures-modifications, position = ((état >> 32) × n) >> 32 avec état = état × 6364136223846793005 + 1442695040888963407, état initial `0x853C49E6748FEA9B` | Exacte | `0xa4b44cf280d908cc` |
| `mem.lecture` | Tampon de 1 Gio, mot i = i × `0x9E3779B97F4A7C15`, lu 4 fois | Exacte : somme = 4 × K × n(n−1)/2 mod 2⁶⁴ | `0x728b583eb0000000` |
| `mem.ecriture` | Tampon de 1 Gio écrit 4 fois, mot i = i × K + répétition | Exacte : contenu vérifié | — |
| `mem.copie` | 512 Mio copiés vers l'autre moitié du tampon, 4 fois, `memcpy` | Exacte : copie identique | — |

### Stockage

| Test | Charge canonique | Validation | Résultat attendu |
| --- | --- | --- | --- |
| `sto.ecriture` | 3 814 blocs de 1 Mio (3 999 268 864 octets) ; bloc b = bloc (b mod 64) de la réserve, ses 8 premiers octets remplacés par b ; accès direct tenté ; `fsync` mesuré à part | Exacte : taille ; contenu vérifié par `sto.lecture` | — |
| `sto.lecture` | Même fichier, cache vidé (`posix_fadvise`), lecture par blocs de 1 Mio | Exacte : chaque bloc comparé | — |
| `sto.checksum_disque` | SHA-256 du même fichier lu sur le support | Exacte | `3fcfe752…7bc5` |
| `sto.petits` | 10 000 fichiers de 4 096 octets, `syncfs` après création et suppression | Exacte : xxHash64 de chaque fichier | — |
| `sto.cache_ssd` | 20 Gio écrits d'affilée, débit chaque seconde ; chute = 3 secondes de suite sous 50 % de la médiane des 3 premières | Exacte : écriture sans erreur | — |

**Vérification de l'accès direct :** après écriture, la part du fichier présente dans le cache du système est mesurée avec `mincore`. Sous 1 % : « accès direct confirmé ». Sinon le rapport dit pourquoi il ne l'est pas.

### Quotidien

| Test | Charge canonique | Validation | Résultat attendu |
| --- | --- | --- | --- |
| `hash.sha256` | 3 814 Mio pseudo-aléatoires en mémoire | Exacte | `966e61a3…d5fc` (vérifié avec `sha256sum`) |
| `hash.crc32` | Mêmes données, CRC32 IEEE | Exacte | `96c6ad42` (vérifié avec zlib) |
| `hash.xxh64` | Mêmes données, xxHash64 graine 0 | Exacte | `38dfaea78dea1746` |
| `zip` | 16 binaires de 4 Mio, 24 images PPM 1024 × 1024, 24 textes de 4 Mio ; Deflate niveau 6, 1 thread, ordre alphabétique, date 1980-01-01 00:00 UTC | Exacte : empreinte de l'archive + chaque fichier décompressé | `0xe1d9d3aa4a6eb70d`, 156 968 513 octets (archive vérifiée avec Python `zipfile`) |

### Endurance

| Test | Charge canonique | Validation | Résultat attendu |
| --- | --- | --- | --- |
| `endurance.cpu` | Blocs de 4 194 304 itérations de `cpu.indep` sur tous les CPU logiques | Exacte : chaque bloc doit donner la même empreinte | `0x925c910d94b99eff` |

Perte de performance : moyenne des 10 premières secondes contre les 10 dernières en Express ; première minute contre dernière minute en Standard.

## 6. Écarts avec le cahier des charges

- **Crible en mode Compteur :** la validation par table de référence est remplacée par un recomptage de 3 blocs tirés au sort avec un test de primalité indépendant (Miller-Rabin). Une table aurait dû grandir avec la vitesse des futures machines.
- **Empreintes en mémoire :** 3 814 Mio au lieu de 4 000 000 000 octets, pour utiliser la même taille que le fichier de stockage.
- **Gros fichier :** 3 814 Mio, un nombre entier de blocs de 1 Mio, indispensable pour l'accès direct.
- **`sto.checksum_disque`** est lancé avec les tests du quotidien, après `hash.sha256`, pour pouvoir dire si le goulot est le disque ou le CPU.

## 7. Format JSON (`subench-1`)

```
{
  "format": "subench-1", "version", "profil", "date",
  "compilation": { "compilateur", "options", "miniz" },
  "machine": { "nom_hote", "os", "noyau", "architecture", "fabricant", "produit", "carte_mere",
               "cpu": { "modele", "cpus_logiques", "topologie": [...], "coeurs_physiques", "threads_par_coeur",
                        "freq_max_mhz", "freq_min_mhz", "gouverneur", "caches": [...], "jeux_instructions": [...] },
               "ram": { "totale_octets", "barrettes" }, "gpu": [...],
               "stockage": { "dossier_test", "systeme_fichiers", "disque", "modele", "lien_pcie_actuel", ... } },
  "conditions": { "repos_atteint", "attente_repos_s", "temperature_depart_c", "alimentation", "gouverneur",
                  "energie", "cpu_un_coeur", "endurance_s" },
  "tests": [ { "id", "nom", "famille", "methode", "mode", "threads",
               "fiche": { "charge", "mesure", "validation", "influence", "implementation" },
               "statut", "raison", "passes_prevues", "passes_faites", "similaire",
               "validation": { "ok", "detail" },
               "metriques": [ { "nom", "libelle", "unite", "mieux", "principale", "mediane", "ecart_pct", "valeurs" } ],
               "placement": { "demandes", "utilises", "statut" },
               "capteurs": [ { "temp_max_c", "freq_moy_mhz", "energie_j" } ],
               "infos": { ... }, "series": [ { "nom", "libelle", "x_unite", "y_unite", "points": [[x, y], ...] } ] } ],
  "duree_totale_s"
}
```

Une valeur inconnue vaut `null` (jamais estimée). Statuts possibles : `valide`, `degrade`, `invalide`, `non_disponible`, `echec`.
