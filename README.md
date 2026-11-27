# SUBench — Standard Universal Bench

*[Version française](README.fr.md)*

> **SU = Standard Universal.** Nothing to do with the `su` command: SUBench runs without administrator rights.

SUBench measures what a machine actually does, **in seconds, GB/s and joules**, with no overall score. The goal: compare two machines test by test and see the leap ("compression now takes 5 times less time").

- **Same workload everywhere**: same data (generated from a fixed seed), same work, never reduced for a slow machine.
- **Verified result**: every test checks its output (exact hash, or a mathematical tolerance for floating-point work).
- **Transparent**: every test has a sheet saying what it does, what it measures, how it validates and what influences it.
- **3 passes** per test, median shown, clear warning when passes differ by more than 5 %.
- **Lightweight**: a single executable of a few hundred KB, no installation, written in C.

The program interface and reports are in French; test IDs are stable identifiers.

## Status: phases 1 and 2 (Linux)

| Family | Tests |
| --- | --- |
| Compute | dependent addition chain, independent additions, sieve of Eratosthenes (fixed work and 30 s counter), 2,000-equation linear system, text file generation and write |
| Threads | SMT (hyper-threading) gain, scaling from 1 to N threads, core sharing, big / little cores (speed and energy) |
| Memory | L1/L2/L3/RAM cache staircase, 80 MiB working set, RAM read, write and copy bandwidth |
| Storage | sequential write and read (direct I/O verified), small files, SSD fast cache |
| Everyday | SHA-256, CRC32 and xxHash64 in memory, ZIP compression, file checksum from disk, 50-page PDF export, MP3 encoding, OCR of 6 scanned pages at 600 DPI |
| Endurance | full CPU load, second-by-second curve (throttling) |

Compute and memory tests run on **1 core** and on **all cores**. Planned next: Android (Termux), hardware acceleration (AES, SHA, vector, AI), Vulkan GPU, video encoding, SSD endurance, PS Vita.

## Build and run

```
git clone https://github.com/ergot-lef/SUBench.git
cd SUBench
make
./subench
```

You need a C compiler (`clang` or `gcc`) and `make`. For the OCR module, also install Tesseract and Leptonica with their headers (`tesseract` and `leptonica` on Arch/CachyOS, `libtesseract-dev` on Debian/Ubuntu); without them SUBench still builds and reports OCR as "non disponible". Keep the `data/` folder next to the program (French Tesseract model).

Without options, a menu offers the profiles:

| Profile | Indicative duration (i7-4770K) | Content |
| --- | --- | --- |
| Express | about 5 to 10 min | compute on 1 and all cores, cache staircase, RAM bandwidth, sequential storage, hashes, ZIP, 60 s endurance |
| Standard | 30 to 45 min | everything: threads and SMT, PDF, MP3, OCR, 300 s endurance, SSD cache test (20 GiB written) |

Useful options:

```
./subench --profil express --oui            # no questions
./subench --dossier /mnt/ssd2                # test another drive
./subench --test cpu.crible.1t,zip           # selected tests only
./subench --liste                            # all test sheets
```

Storage tests write up to 20 GiB of temporary files in the test folder; they are deleted at the end, even after Ctrl+C.

## Results

Each run creates in `subench-resultats/`:

- a **JSON** file with all raw data (format described in [docs/PARAMETRES.md](docs/PARAMETRES.md), in French);
- a **standalone HTML page** that displays it. Drop other JSON files on it to compare machines side by side, with a ×N ratio per test and curves (cache staircase, endurance, SSD cache).

## Measurements that need rights

The program never makes them up: it states the reason.

- **CPU energy (RAPL)**: readable by root only on most distributions. To allow it until reboot: `sudo chmod o+r /sys/class/powercap/intel-rapl:0/energy_uj`.
- **RAM module details** (slot, size, type, speed, maker, part number): DMI tables are root-only. Running `sudo ./subench` makes them readable.

## Documentation

- [Parameter annex](docs/PARAMETRES.md): seeds, sizes, thresholds, expected results, JSON format.
- `src/references.h`: expected results, recomputable with `make references`.

## License

MIT, see [LICENSE](LICENSE). Bundled third-party code and data, each with its license in its folder: [miniz](https://github.com/richgel999/miniz) (MIT), [stb](https://github.com/nothings/stb) (public domain), [Shine](https://github.com/toots/shine) (LGPL 2), French [tessdata_fast](https://github.com/tesseract-ocr/tessdata_fast) model (Apache 2.0), DejaVu Serif font (Bitstream Vera free license).
