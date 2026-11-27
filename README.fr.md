# SUBench — Standard Universal Bench

*[English version](README.md)*

> **SU = Standard Universal.** Rien à voir avec la commande `su` : SUBench tourne sans droits administrateur.

SUBench mesure ce qu'une machine fait vraiment, **en secondes, en Go/s et en joules**, sans score global. Le but : comparer deux machines test par test et voir le bond (« la compression prend 5 fois moins de temps qu'avant »).

- **Même charge partout** : mêmes données (générées par graine), même travail, jamais réduit pour une machine lente.
- **Résultat vérifié** : chaque test contrôle son résultat (empreinte exacte, ou tolérance mathématique pour les calculs à virgule).
- **Transparent** : chaque test a une fiche qui dit ce qu'il fait, ce qu'il mesure, comment il valide et ce qui l'influence.
- **3 passes** par test, médiane mise en avant, alerte claire si les passes diffèrent de plus de 5 %.
- **Léger** : un exécutable de quelques centaines de Ko, sans installation, écrit en C.

## État : phases 1 et 2 (Linux)

| Famille | Tests |
| --- | --- |
| Calcul | chaîne d'additions dépendantes, additions indépendantes, crible d'Ératosthène (Chrono et Compteur 30 s), système de 2 000 équations, génération et écriture d'un fichier texte |
| Threads | gain du SMT (hyperthreading), montée en charge de 1 à N threads, partage d'un cœur, gros / petits cœurs (vitesse et énergie) |
| Mémoire | escalier des caches L1/L2/L3/RAM, structure de 80 Mio, débit RAM en lecture, écriture et copie |
| Stockage | écriture et lecture séquentielles (accès direct vérifié), petits fichiers, cache rapide du SSD |
| Quotidien | SHA-256, CRC32 et xxHash64 en mémoire, compression ZIP, checksum d'un fichier depuis le disque, export PDF de 50 pages, encodage MP3, OCR de 6 pages numérisées à 600 DPI (comme l'outil Numeriser) |
| Endurance | CPU à pleine charge, courbe seconde par seconde (throttle) |

Les tests de calcul et de mémoire tournent sur **1 cœur** et sur **tous les cœurs**. Prévu ensuite : Android (Termux), accélérations matérielles (AES, SHA, vectoriel, IA), GPU Vulkan, encodage vidéo, endurance SSD, PS Vita.

## Compiler et lancer

```
git clone https://github.com/ergot-lef/SUBench.git
cd SUBench
make
./subench
```

Il faut un compilateur C (`clang` ou `gcc`) et `make`. Pour le module OCR, installer aussi Tesseract et Leptonica avec leurs en-têtes (`tesseract` et `leptonica` sur Arch/CachyOS, `libtesseract-dev` sur Debian/Ubuntu) ; sans eux, SUBench compile quand même et indique « non disponible » pour l'OCR. Le dossier `data/` doit rester à côté du programme (modèle français de Tesseract).

Sans option, un menu propose les profils :

| Profil | Durée indicative (i7-4770K) | Contenu |
| --- | --- | --- |
| Express | environ 5 à 10 min | calcul 1 cœur et tous cœurs, escalier des caches, débit RAM, stockage séquentiel, empreintes, ZIP, endurance 60 s |
| Standard | 30 à 45 min | tout : threads et SMT, PDF, MP3, OCR, endurance 300 s, cache SSD (20 Gio écrits) |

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

MIT, voir [LICENSE](LICENSE). Code et données tiers inclus, avec leur licence dans leur dossier : [miniz](https://github.com/richgel999/miniz) (MIT), [stb](https://github.com/nothings/stb) (domaine public), [Shine](https://github.com/toots/shine) (LGPL 2), modèle [tessdata_fast](https://github.com/tesseract-ocr/tessdata_fast) français (Apache 2.0), police DejaVu Serif (licence libre Bitstream Vera).
