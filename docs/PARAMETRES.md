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
| Photos et textes du PDF | `SUBENCH_GRAINE ^ 0x9DF` |
| Signal audio | `SUBENCH_GRAINE ^ 0xA0D10` |
| Page OCR n° n (0 à 5) | `SUBENCH_GRAINE ^ (0x0C40 + n)` |
| Invocations GPU vérifiées | `SUBENCH_GRAINE ^ 0x6B0` |
| Données des transferts GPU | `SUBENCH_GRAINE ^ 0x7C1E` |
| Clip vidéo | `SUBENCH_GRAINE ^ 0x51DE0` |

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
| Endurance CPU | 60 s en Express et avec `--test`, 300 s en Standard, 600 s en Complet |
| Endurance GPU | 300 s en Complet, 60 s avec `--test` |
| Profils | Express ⊂ Standard ⊂ Complet ; « endurance-ssd » est un profil séparé, jamais lancé par défaut |
| Test « 1 cœur » | Le cœur le plus rapide que le système laisse utiliser : classement par capacité déclarée par le noyau (`cpu_capacity`), puis fréquence maximale, puis numéro ; chaque candidat est essayé (placement puis vérification du cœur réellement utilisé). Sur une machine aux cœurs identiques, le CPU 0. `--cpu N` l'impose. Choix noté dans `conditions.cpu_un_coeur_choix` |
| Mémoire | Avant un test qui réserve beaucoup de mémoire, SUBench compare son besoin + 512 Mio de marge à la mémoire disponible (`MemAvailable`). S'il manque de la place, le test est « non disponible » avec les deux valeurs, au lieu de risquer l'arrêt du programme par le système (Android tue le programme sans prévenir). Besoins comptés : empreintes 3 814 Mio, RAM 1 Gio, escalier 282 Mio, ZIP 768 Mio, accélérations 512 Mio, transferts GPU 512 Mio, vidéo 1 Gio, OCR 768 Mio (1 cœur) ou 1,5 Gio (tous cœurs) |
| Test « tous les cœurs » | Un thread par CPU logique utilisable, chacun fixé sur son CPU |

## 4. Compilation de référence

| Paramètre | Valeur |
| --- | --- |
| Compilateur | Clang de préférence, sinon GCC (noté dans le JSON) |
| Options | `-O2 -std=c11 -ffp-contract=off`, cible de base de l'architecture (pas de `-march=native`) |
| Accélérations (`t_accel.c`) | Même interdiction pour les références C ; les versions accélérées sont écrites à la main (intrinsèques) et compilées avec un attribut `target` par fonction, puis choisies à l'exécution selon ce que le processeur annonce (CPUID sur x86, `getauxval(AT_HWCAP)` sur ARM64). Le binaire de base tourne donc partout |
| Calcul pur (`t_cpu.c`) | Vectorisation automatique interdite : `-fno-vectorize -fno-slp-vectorize` (Clang) ou `-fno-tree-vectorize` (GCC) |
| Compression | miniz 3.0.2 (MIT), intégrée au programme |
| JPEG et rendu de police | stb_image_write et stb_truetype (domaine public), intégrés |
| MP3 | Shine (LGPL 2), intégré, calcul en virgule fixe |
| Vulkan | En-têtes Khronos 1.3.275 (Apache 2.0 ou MIT) fournis ; bibliothèque `libvulkan.so.1` chargée à l'exécution. Programme de calcul SPIR-V compilé depuis `shaders/calcul.comp` |
| Vidéo | Bibliothèques FFmpeg du système (libavcodec, version notée) : libx264, libx265, libsvtav1, VA-API |
| OCR | Tesseract et Leptonica du système (version notée dans le JSON), modèle `fra.traineddata` de tessdata_fast fourni dans `data/` (SHA-256 `ced03756…45ca`) |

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

### Threads, SMT et familles de cœurs

| Test | Charge canonique | Validation |
| --- | --- | --- |
| `smt.gain` | `cpu.chaine` puis `cpu.indep`, un thread par cœur physique puis un par CPU logique (chaque thread fait la charge complète) ; gain = débit tous threads / débit cœurs physiques − 1 | Exacte |
| `smt.montee` | `cpu.crible` jusqu'à 10⁹ avec 1 à N threads (tous les points jusqu'à 16 threads, sinon 1, 2, 4, 1re famille, cœurs physiques, maximum), cœurs physiques remplis d'abord | Exacte |
| `smt.partage` | `cpu.indep` sur 2 threads : les deux threads d'un même cœur, puis deux cœurs | Exacte |
| `famille.un` | `cpu.indep` sur le premier CPU de chaque famille | Exacte |
| `famille.entiere` | `cpu.indep` sur tous les CPU d'une famille | Exacte |

**Détection des familles**, dans cet ordre : PMU `cpu_core` / `cpu_atom` (Intel hybride), `cpu_capacity` du noyau, modèle de cœur (`CPU part`), fréquence maximale. La méthode retenue est écrite dans `topologie_coeurs.methode`. Sans SMT ou avec une seule famille, ces tests sont « non disponible ».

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
| `pdf` | 50 pages A4, PDF 1.4 : photo 1240 × 877 en JPEG qualité 85 (stb_image_write), environ 3 000 caractères par page en lignes de 95 caractères, Flate niveau 6 ; police Helvetica standard non embarquée ; aucune date | Exacte | `0x74eb275f82fee72d`, 7 295 345 octets |
| `audio.mp3` | 600 s de signal stéréo 44,1 kHz 16 bits généré en entiers (3 oscillateurs, accord changé toutes les 0,5 s, bruit), MP3 128 kbit/s stéréo avec Shine | Exacte | `0x204030c11c95e097`, 9 600 523 octets |
| `ocr.1t`, `ocr.nt` | 6 pages A4 à 600 DPI en niveaux de gris (2 texte seul, 2 mixtes, 2 photo + légende), DejaVu Serif 11 pt, inclinaisons 0,6 / −0,8 / 0,4 / −0,5 / 0,7 / −0,3°, grain ±3 ; redressement Leptonica `pixDeskew` puis Tesseract LSTM, segmentation automatique, 600 DPI déclarés | Qualité : caractères corrects ≥ 98 % valide, ≥ 90 % dégradé ; pages contrôlées par empreinte | pages `0x4d09285b8f9eb3c6` ; 99,97 % sur la machine de référence |
| `zip` | 16 binaires de 4 Mio, 24 images PPM 1024 × 1024, 24 textes de 4 Mio ; Deflate niveau 6, 1 thread, ordre alphabétique, date 1980-01-01 00:00 UTC | Exacte : empreinte de l'archive + chaque fichier décompressé | `0xe1d9d3aa4a6eb70d`, 156 968 513 octets (archive vérifiée avec Python `zipfile`) |

### Carte graphique (Vulkan)

| Test | Charge canonique | Validation |
| --- | --- | --- |
| `gpu.calcul` | 1 048 576 invocations (groupes de 256) × 65 536 itérations de x = x·a + b (a = 0,9999 − (i mod 7)·10⁻⁵, b = 10⁻⁴, x₀ = i/n, simple précision) et h = xorshift32(h) (h₀ = i·2654435761 + 1) ; 16 appels de 4 096 itérations | Exacte sur l'entier, tolérance relative 2·10⁻³ sur la virgule (erreur d'arrondi attendue ≈ 6·10⁻⁴), 1 024 invocations recalculées sur le CPU |
| `gpu.transferts` | 256 Mio, 4 copies CPU → GPU puis 4 copies GPU → CPU, après une copie de préchauffage dans chaque sens | Exacte |
| `gpu.endurance` | Appels de `gpu.calcul` enchaînés, débit et température chaque seconde | Sans erreur du pilote |

Choix du périphérique : GPU séparé, puis intégré, puis virtuel, puis pilote logiciel (signalé : « c'est le CPU qui calcule »). Débit de transfert = 256 Mio × 4 / temps, en Go/s décimaux.

### Vidéo

| Paramètre | Valeur |
| --- | --- |
| Clip | 150 images 1920 × 1080, 30 images/s, YUV 4:2:0, généré en entiers |
| Réglages communs | Débit visé 8 Mbit/s, GOP 60, pas de B-frames |
| Logiciel | libx264 preset medium, libx265 preset medium, libsvtav1 preset 8 en prédiction faible latence (si la version de SVT-AV1 la refuse avec un débit variable : structure par défaut, notée dans le JSON) ; tous les cœurs |
| Matériel | Linux : h264_vaapi, hevc_vaapi, av1_vaapi ; surfaces NV12 ; envoi des images au GPU compris dans la mesure. Android : h264_mediacodec, hevc_mediacodec, av1_mediacodec (mêmes identifiants de test), images NV12 en mémoire |
| Mesure | Temps des appels d'encodage seulement (préparation des images hors mesure) |
| Validation | Décodage hors mesure : 150 images et PSNR moyen de la luminance ≥ 20 dB (la vidéo est correcte). La qualité (PSNR moyen et minimal) est un **résultat** à comparer entre encodeurs, pas un critère : un encodeur matériel ancien est souvent plus rapide mais moins bon au même débit. Les octets dépendent de la version de l'encodeur : pas d'empreinte exacte |

Un encodeur absent ou refusé par le matériel donne « non disponible » avec le message de FFmpeg.

### Accélérations matérielles (profil Standard)

Chaque test exécute d'abord l'implémentation de **référence** (C simple, sans vectorisation), puis chaque **version accélérée** que le processeur sait faire. Toutes doivent donner le résultat de la référence ; une variante absente est notée « non disponible sur ce processeur ». Résultats : temps de la référence, temps de chaque variante, **gain** = référence / meilleure variante, et nom de l'instruction retenue. 1 cœur.

| Test | Charge canonique | Variantes | Validation | Résultat attendu |
| --- | --- | --- | --- | --- |
| `acc.aes` | AES-128 ECB, clé de l'annexe A.1 de FIPS-197, sur 256 Mio pseudo-aléatoires (graine `SUBENCH_GRAINE ^ 0xACC`) | AES-NI (8 blocs en vol) ; ARMv8 AES (4 blocs) | Exacte : xxHash64 du texte chiffré ; la référence est d'abord contrôlée sur le vecteur FIPS-197 annexe C.1 | `0xb0d552bae6b9433f` |
| `acc.sha256` | SHA-256 des mêmes 256 Mio | SHA-NI ; ARMv8 SHA2 | Exacte : xxHash64 de l'empreinte | `0x2f83197bdce7cff4` |
| `acc.crc32c` | CRC32C (Castagnoli) des mêmes 256 Mio | SSE4.2 `crc32` ; ARMv8 `crc32cx` | Exacte | `0x7e487c8d` |
| `acc.vec_entier` | Σ (a[i] × b[i] + r), 2 × 16 384 entiers 32 bits, 131 072 répétitions, débordement modulo 2³² | AVX2 ; NEON | Exacte | `0xd8c60000` |
| `acc.vec_virgule` | y[i] = y[i] × 0,5 + x[i], 8 192 floats, 327 680 répétitions ; somme finale | AVX2 ; AVX2 + FMA ; NEON (FMA) | Tolérance relative 10⁻⁵ (le FMA arrondit une fois au lieu de deux) | — |
| `acc.ia_int8` | Σ a[i] × b[i], a ∈ [0, 127] non signé, b signé, 65 536 octets, 49 152 répétitions, accumulation 32 bits modulo 2³² | AVX2 (`vpmaddubsw`) ; AVX-VNNI et AVX-512 VNNI (`vpdpbusd`) ; NEON (`smull`) ; dotprod (`sdot`) | Exacte | `0x21470000` |

Les valeurs attendues sont identiques sur x86-64 et ARM64 (vérifié par compilation croisée et émulation `qemu-aarch64 -cpu max` et `-cpu cortex-a53`).

### Endurance du SSD (profil séparé)

| Paramètre | Valeur |
| --- | --- |
| Prétest | 10 s d'écriture ; volume estimé = débit × 400 s, affiché avant confirmation |
| Cycle | 60 s d'écriture (fichier de 20 Gio réécrit en boucle, blocs de 1 Mio) puis 30 s de lecture, pendant 600 s |
| Capteur | Température du disque testé (hwmon NVMe ou drivetemp SATA), écrite dans `conditions.capteur_disque` |
| Mesures | Débit chaque seconde, perte en écriture (3 premières secondes contre 10 dernières), température maximale, volume écrit |

### Endurance

| Test | Charge canonique | Validation | Résultat attendu |
| --- | --- | --- | --- |
| `cpu.chaque` (Complet) | `cpu.indep` sur chaque CPU logique l'un après l'autre | Exacte | — |
| `endurance.cpu` | Blocs de 4 194 304 itérations de `cpu.indep` sur tous les CPU logiques | Exacte : chaque bloc doit donner la même empreinte | `0x925c910d94b99eff` |

Perte de performance : moyenne des 10 premières secondes contre les 10 dernières en Express ; première minute contre dernière minute en Standard.

### PS Vita

| Paramètre | Valeur |
| --- | --- |
| Compilation | VitaSDK (`arm-vita-eabi-gcc`) : armv7-a, Cortex-A9, NEON, flottants en registres, Thumb-2, `char` signé ; mêmes options que la référence (`-O2 -ffp-contract=off`, vectorisation automatique interdite pour le calcul pur) |
| Fréquences | Fixées par SUBench au maximum : processeur 444 MHz, bus 222 MHz, GPU 222 MHz, crossbar GPU 166 MHz ; relues et notées dans `machine.cpu.gouverneur` |
| Cœurs | 3 cœurs Cortex-A9 utilisables par les applications (le quatrième est réservé au système) ; placement par masque d'affinité, cœur courant déduit du masque |
| Mémoire | Le tas de SUBench prend toute la mémoire libre au lancement moins 24 Mio (piles, fichiers) ; marge des contrôles de mémoire : 16 Mio (mesure exacte du tas libre) ; mode mémoire étendue (`ATTRIBUTE2=12`) |
| Repos | Charge du processeur non lisible : pause fixe de 10 s, `repos_atteint` = `null` |
| Capteurs | Température de la batterie (seul capteur ouvert aux applications), fréquence du processeur ; énergie non disponible |
| Stockage | Dossier `ux0:data/SUBench` ; pas d'accès direct ni de vidage de cache ; synchronisation par `sceIoSync` ; tailles de fichier lues en 64 bits par le système (la newlib de la Vita a un `off_t` de 32 bits) |
| Tests absents | OCR, vidéo, GPU ; tests dont la mémoire dépasse ce qui reste (voir « Mémoire » dans le protocole) |

Les valeurs attendues ont été vérifiées sur un Cortex-A9 émulé (`qemu-arm -cpu cortex-a9`, même code compilé en armv7 + NEON, `char` signé) : calcul, crible, Gauss, texte, structure 80 Mio, ZIP, PDF, MP3, stockage et variantes NEON des accélérations donnent exactement les valeurs de la référence.

## 6. Écarts avec le cahier des charges

- **Crible en mode Compteur :** la validation par table de référence est remplacée par un recomptage de 3 blocs tirés au sort avec un test de primalité indépendant (Miller-Rabin). Une table aurait dû grandir avec la vitesse des futures machines.
- **Empreintes en mémoire :** 3 814 Mio au lieu de 4 000 000 000 octets, pour utiliser la même taille que le fichier de stockage.
- **Gros fichier :** 3 814 Mio, un nombre entier de blocs de 1 Mio, indispensable pour l'accès direct.
- **PDF :** police Helvetica standard non embarquée (une police embarquée demanderait un sous-ensemble TrueType ; prévu plus tard).
- **OCR :** pas de détection d'orientation (les pages sont droites, seulement inclinées), contrairement à `--rotate-pages` d'OCRmyPDF dans Numeriser. Les pages sont générées plutôt que fournies dans un pack, ce qui garantit des pages identiques et un texte de référence exact.
- **Transferts GPU :** 256 Mio au lieu de 1 Gio, pour tenir dans les cartes de 1 Go comme la Radeon HD 7850.
- **Vidéo sur la Vita :** non prévue (pas de VA-API).
- **GPU sur la Vita :** pas de Vulkan ; un test équivalent en GXM est à écrire.
- **Escalier des caches :** monte jusqu'à la plus grande taille que la mémoire libre permet (chaque taille garde sa charge) ; les tailles absentes sont signalées.
- **Android (Termux) :** la charge du CPU n'est pas lisible (`/proc/stat` interdit aux applications) : pas d'attente du repos mais une pause fixe de 10 s, et `conditions.repos_atteint` vaut `null`. L'énergie vient de la batterie (tension × courant toutes les 0,5 s), seulement débranché, et elle compte l'appareil entier, écran compris. L'encodage matériel passe par MediaCodec. Si le système de fichiers accepte l'accès direct puis le refuse (EINVAL), les tests de stockage continuent à travers le cache et le signalent.
- **`sto.checksum_disque`** est lancé avec les tests du quotidien, après `hash.sha256`, pour pouvoir dire si le goulot est le disque ou le CPU.

## 7. Format JSON (`subench-1`)

```
{
  "format": "subench-1", "version", "profil", "date",
  "compilation": { "compilateur", "options", "miniz" },
  "machine": { "nom_hote", "os", "noyau", "architecture", "fabricant", "produit", "carte_mere",
               "cpu": { "modele", "cpus_logiques", "topologie": [...], "coeurs_physiques", "threads_par_coeur",
                        "freq_max_mhz", "freq_min_mhz", "gouverneur", "caches": [...], "jeux_instructions": [...] },
               "ram": { "totale_octets", "barrettes", "barrettes_detail": [ { "emplacement", "banque", "taille_mio", "type",
                        "vitesse_mts", "vitesse_configuree_mts", "fabricant", "reference" } ] }, "gpu": [...],
               "stockage": { "dossier_test", "systeme_fichiers", "disque", "modele", "lien_pcie_actuel", ... } },
  "topologie_coeurs": { "smt", "coeurs_physiques", "methode", "familles": [ { "nom", "cpus", "freq_max_mhz" } ] },
  "conditions": { "repos_atteint", "attente_repos_s", "temperature_depart_c", "alimentation", "gouverneur",
                  "energie", "cpu_un_coeur", "cpu_un_coeur_choix", "memoire_disponible_octets", "endurance_s",
                  "temperature_batterie_depart_c" (Termux:API, si présent) },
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
