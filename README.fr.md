# SUBench — Standard Universal Bench

*[English version](README.md)*

> **SU = Standard Universal.** Rien à voir avec la commande `su` : SUBench tourne sans droits administrateur.

SUBench mesure ce qu'une machine fait vraiment, **en secondes, en Go/s et en joules**, sans score global. Le but : comparer deux machines test par test et voir le bond (« la compression prend 5 fois moins de temps qu'avant »).

- **Même charge partout** : mêmes données (générées par graine), même travail, jamais réduit pour une machine lente.
- **Résultat vérifié** : chaque test contrôle son résultat (empreinte exacte, ou tolérance mathématique pour les calculs à virgule).
- **Transparent** : chaque test a une fiche qui dit ce qu'il fait, ce qu'il mesure, comment il valide et ce qui l'influence.
- **3 passes** par test, médiane mise en avant, alerte claire si les passes diffèrent de plus de 5 %.
- **Léger** : un exécutable de quelques centaines de Ko, sans installation, écrit en C.

## État : phases 1 à 5 (Linux, Android, PS Vita)

| Famille | Tests |
| --- | --- |
| Calcul | chaîne d'additions dépendantes, additions indépendantes, crible d'Ératosthène (Chrono et Compteur 30 s), système de 2 000 équations, génération et écriture d'un fichier texte |
| Threads | gain du SMT (hyperthreading), montée en charge de 1 à N threads, partage d'un cœur, gros / petits cœurs (vitesse et énergie) |
| Mémoire | escalier des caches L1/L2/L3/RAM, structure de 80 Mio, débit RAM en lecture, écriture et copie |
| Stockage | écriture et lecture séquentielles (accès direct vérifié), petits fichiers, cache rapide du SSD |
| Quotidien | SHA-256, CRC32 et xxHash64 en mémoire, compression ZIP, checksum d'un fichier depuis le disque, export PDF de 50 pages, encodage MP3, OCR de 6 pages numérisées à 600 DPI (comme l'outil Numeriser) |
| Accélérations | AES, SHA-256, CRC32C, calcul vectoriel entier et à virgule, calcul IA int8 : référence C puis instructions du processeur (AES-NI, SHA-NI, AVX2, FMA, VNNI ; ARMv8 AES/SHA2/CRC, NEON, dotprod), avec le gain |
| GPU | calcul Vulkan, transferts CPU ↔ GPU (débit PCIe pour une carte séparée), endurance |
| Vidéo | H.264, H.265 et AV1 en logiciel (x264, x265, SVT-AV1) et en matériel (VA-API, MediaCodec sous Android), avec PSNR |
| Endurance | CPU et GPU à pleine charge, courbe seconde par seconde (throttle) ; SSD dans un profil séparé |

Les tests de calcul et de mémoire tournent sur **1 cœur** et sur **tous les cœurs**. Prévu ensuite : Windows, et le test GPU sur la Vita (interface GXM).

## Compiler et lancer

```
git clone https://github.com/ergot-lef/SUBench.git
cd SUBench
make
./subench
```

Il faut un compilateur C (`clang` ou `gcc`) et `make`. Pour le module OCR, installer aussi Tesseract et Leptonica avec leurs en-têtes (`tesseract` et `leptonica` sur Arch/CachyOS, `libtesseract-dev` sur Debian/Ubuntu) ; sans eux, SUBench compile quand même et indique « non disponible » pour l'OCR. Le dossier `data/` doit rester à côté du programme (modèle français de Tesseract).

Le GPU passe par Vulkan, chargé au lancement : pas d'en-tête à installer, il suffit d'un pilote Vulkan (Mesa, NVIDIA…). La vidéo utilise les bibliothèques FFmpeg (paquet `ffmpeg` sur Arch/CachyOS, `libavcodec-dev` sur Debian/Ubuntu) ; l'encodage matériel passe par VA-API.

### Sur Android (Termux)

Installer [Termux](https://f-droid.org/packages/com.termux/) depuis F-Droid (la version du Play Store n'est plus à jour), puis :

```
pkg update
pkg install clang make git pkg-config
pkg install tesseract ffmpeg       # facultatif : OCR et vidéo
git clone https://github.com/ergot-lef/SUBench.git
cd SUBench
make
./subench
```

Laisser le téléphone sur la table, écran allumé, pendant le test (`termux-wake-lock` évite la mise en veille). Pour mesurer l'énergie, le débrancher : la mesure vient de la batterie. Particularités : pas d'attente du repos (Android cache la charge du CPU), encodage matériel par MediaCodec, GPU par le Vulkan du téléphone. Garder Termux au premier plan : en arrière-plan, Android retire des cœurs au programme (« placement refusé » dans les résultats). Les tests « 1 cœur » prennent le cœur le plus rapide qu'Android autorise. Un test qui demande plus de mémoire que le téléphone n'en a de libre est marqué « non disponible » (les empreintes en mémoire demandent 3,8 Gio). Facultatif : installer l'appli **Termux:API** (F-Droid) et `pkg install termux-api` pour noter l'état et la température de la batterie au début et à la fin, puisqu'Android ferme ces capteurs aux applications.

### Sur PS Vita

Il faut une Vita modifiée (HENkaku / Ensō) avec VitaShell.

1. Récupérer `SUBench.vpk` dans les [versions publiées](https://github.com/ergot-lef/SUBench/releases).
2. Le copier sur la Vita (VitaShell, USB ou FTP) et l'installer depuis VitaShell.
3. Lancer SUBench depuis l'écran d'accueil, choisir le profil à la manette : ✕ Express, □ Standard, △ Complet, ○ Quitter.

SUBench règle la console au maximum (processeur 444 MHz, bus 222 MHz, GPU 222 MHz) et le note dans le rapport. Les fichiers de test, le journal et les résultats vont dans `ux0:data/SUBench/` : copier `subench-resultats/` sur le PC pour ouvrir le rapport HTML ou glisser le JSON dans un autre rapport.

Ce que la Vita ne fait pas : OCR, vidéo et test GPU (pas de Tesseract, FFmpeg ni Vulkan : « non disponible ») ; les tests qui demandent plus de mémoire que la console n'en a (empreintes sur 3,8 Gio, débit RAM sur 1 Gio, ZIP, AES/SHA/CRC sur 256 Mio) sont « non disponibles », jamais allégés. L'escalier des caches monte aussi haut que la mémoire le permet. Le stockage dépend de la carte (SD2Vita ou carte Sony) : écrire 3,8 Go prend plusieurs minutes, 24 Go en Standard.

Compiler soi-même : installer [VitaSDK](https://vitasdk.org), puis `make -f Makefile.vita` (donne `build-vita/SUBench.vpk`).

Sans option, un menu propose les profils :

| Profil | Durée indicative (i7-4770K) | Contenu |
| --- | --- | --- |
| Express | environ 5 à 10 min | calcul 1 cœur et tous cœurs, escalier des caches, débit RAM, stockage séquentiel, empreintes, ZIP, endurance 60 s |
| Standard | 30 à 45 min | tout : threads et SMT, accélérations, GPU, PDF, MP3, OCR, endurance 300 s, cache SSD (20 Gio écrits) |
| Complet | environ 1 h 30 | Standard + vidéo, chaque cœur un par un, endurance CPU 10 min et GPU 5 min |
| Endurance SSD | 10 min | profil séparé : prétest, estimation du volume écrit (souvent plusieurs centaines de Go), confirmation, puis écriture et lecture en boucle avec la température du SSD |

Options utiles :

```
./subench --profil express --oui            # sans questions
./subench --dossier /mnt/ssd2                # tester un autre disque
./subench --test cpu.crible.1t,zip           # seulement certains tests
./subench --liste                            # toutes les fiches
```

Le stockage écrit jusqu'à 20 Gio de fichiers temporaires dans le dossier de test ; ils sont effacés à la fin, même après Ctrl+C.

## Résultats

Chaque lancement crée dans `subench-resultats/` :

- un **JSON** avec toutes les données brutes (format décrit dans [docs/PARAMETRES.md](docs/PARAMETRES.md)) ;
- une **page HTML autonome** qui l'affiche. On peut y glisser d'autres JSON pour comparer des machines côte à côte, avec le rapport ×N par test et les courbes (escalier des caches, endurance, cache SSD).

## Mesures qui demandent des droits

Le programme ne les invente jamais : il écrit la raison.

- **Énergie du CPU (RAPL)** : lisible seulement par root sur la plupart des distributions. Pour l'autoriser jusqu'au redémarrage : `sudo chmod o+r /sys/class/powercap/intel-rapl:0/energy_uj`.
- **Détail des barrettes de RAM** (emplacement, taille, type, vitesse, fabricant, référence) : tables DMI réservées à root. Lancer `sudo ./subench` les rend lisibles.

## Documentation

- [Annexe des paramètres](docs/PARAMETRES.md) : graines, tailles, seuils, résultats attendus, format JSON.
- `src/references.h` : résultats attendus, recalculables avec `make references`.

## Licence

MIT, voir [LICENSE](LICENSE). Code et données tiers inclus, avec leur licence dans leur dossier : [miniz](https://github.com/richgel999/miniz) (MIT), [stb](https://github.com/nothings/stb) (domaine public), [Shine](https://github.com/toots/shine) (LGPL 2), [en-têtes Vulkan](https://github.com/KhronosGroup/Vulkan-Headers) (Apache 2.0 ou MIT), modèle [tessdata_fast](https://github.com/tesseract-ocr/tessdata_fast) français (Apache 2.0), police DejaVu Serif (licence libre Bitstream Vera).
