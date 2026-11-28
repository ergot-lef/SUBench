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

## Status: phases 1 to 5 (Linux, Android, PS Vita)

| Family | Tests |
| --- | --- |
| Compute | dependent addition chain, independent additions, sieve of Eratosthenes (fixed work and 30 s counter), 2,000-equation linear system, text file generation and write |
| Threads | SMT (hyper-threading) gain, scaling from 1 to N threads, core sharing, big / little cores (speed and energy) |
| Memory | L1/L2/L3/RAM cache staircase, 80 MiB working set, RAM read, write and copy bandwidth |
| Storage | sequential write and read (direct I/O verified), small files, SSD fast cache |
| Everyday | SHA-256, CRC32 and xxHash64 in memory, ZIP compression, file checksum from disk, 50-page PDF export, MP3 encoding, OCR of 6 scanned pages at 600 DPI |
| Acceleration | AES, SHA-256, CRC32C, integer and floating-point vector code, int8 AI dot product: C reference then CPU instructions (AES-NI, SHA-NI, AVX2, FMA, VNNI; ARMv8 AES/SHA2/CRC, NEON, dotprod), with the speed-up |
| GPU | Vulkan compute, CPU ↔ GPU transfers (PCIe bandwidth on a discrete card), endurance |
| Video | H.264, H.265 and AV1 in software (x264, x265, SVT-AV1) and hardware (VA-API, MediaCodec on Android), with PSNR |
| Endurance | full CPU and GPU load, second-by-second curves (throttling); SSD in a separate profile |

Compute and memory tests run on **1 core** and on **all cores**. Planned next: Windows, and the GPU test on the Vita (GXM interface).

## Build and run

```
git clone https://github.com/ergot-lef/SUBench.git
cd SUBench
make
./subench
```

You need a C compiler (`clang` or `gcc`) and `make`. For the OCR module, also install Tesseract and Leptonica with their headers (`tesseract` and `leptonica` on Arch/CachyOS, `libtesseract-dev` on Debian/Ubuntu); without them SUBench still builds and reports OCR as "non disponible". Keep the `data/` folder next to the program (French Tesseract model).

The GPU goes through Vulkan, loaded at run time: no headers to install, a Vulkan driver is enough (Mesa, NVIDIA…). Video uses the FFmpeg libraries (`ffmpeg` package on Arch/CachyOS, `libavcodec-dev` on Debian/Ubuntu); hardware encoding goes through VA-API.

### On Android (Termux)

Install [Termux](https://f-droid.org/packages/com.termux/) from F-Droid (the Play Store build is outdated), then:

```
pkg update
pkg install clang make git pkg-config
pkg install tesseract ffmpeg       # optional: OCR and video
git clone https://github.com/ergot-lef/SUBench.git
cd SUBench
make
./subench
```

Leave the phone on a table with the screen on during the run (`termux-wake-lock` prevents sleep). Unplug it to measure energy: the reading comes from the battery. Differences: no idle wait (Android hides CPU load), hardware encoding through MediaCodec, GPU through the phone's Vulkan driver. Keep Termux in the foreground: in the background Android takes cores away from the program ("placement refuse" in the results). Single-core tests use the fastest core Android allows. A test that needs more memory than the phone has free is marked "non disponible" (in-memory hashes need 3.8 GiB). Optional: install the **Termux:API** app (F-Droid) and `pkg install termux-api` to record battery state and temperature at the start and end, since Android closes those sensors to apps.

### On PS Vita

You need a modded Vita (HENkaku / Ensō) with VitaShell.

1. Get `SUBench.vpk` from the [releases](https://github.com/ergot-lef/SUBench/releases).
2. Copy it to the Vita (VitaShell, USB or FTP) and install it from VitaShell.
3. Start SUBench from the home screen and pick a profile with the buttons: ✕ Express, □ Standard, △ Complet, ○ Quit.

SUBench sets the console to its maximum clocks (CPU 444 MHz, bus 222 MHz, GPU 222 MHz) and records them in the report. Test files, the log and the results go to `ux0:data/SUBench/`: copy `subench-resultats/` to a PC to open the HTML report or drop the JSON into another report.

What the Vita does not do: OCR, video and the GPU test (no Tesseract, FFmpeg or Vulkan: "non disponible"); tests that need more memory than the console has (hashes over 3.8 GiB, RAM bandwidth over 1 GiB, ZIP, AES/SHA/CRC over 256 MiB) are "non disponible", never scaled down. The cache staircase goes as high as memory allows. Storage depends on the card (SD2Vita or Sony card): writing 3.8 GB takes several minutes, 24 GB in Standard.

Building it yourself: install [VitaSDK](https://vitasdk.org), then `make -f Makefile.vita` (produces `build-vita/SUBench.vpk`).

Without options, a menu offers the profiles:

| Profile | Indicative duration (i7-4770K) | Content |
| --- | --- | --- |
| Express | about 5 to 10 min | compute on 1 and all cores, cache staircase, RAM bandwidth, sequential storage, hashes, ZIP, 60 s endurance |
| Standard | 30 to 45 min | everything: threads and SMT, hardware acceleration, GPU, PDF, MP3, OCR, 300 s endurance, SSD cache test (20 GiB written) |
| Complet | about 1 h 30 | Standard + video, each core one by one, 10 min CPU and 5 min GPU endurance |
| Endurance SSD | 10 min | separate profile: pre-test, estimated written volume (often several hundred GB), confirmation, then write/read loop with SSD temperature |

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

MIT, see [LICENSE](LICENSE). Bundled third-party code and data, each with its license in its folder: [miniz](https://github.com/richgel999/miniz) (MIT), [stb](https://github.com/nothings/stb) (public domain), [Shine](https://github.com/toots/shine) (LGPL 2), [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) (Apache 2.0 or MIT), French [tessdata_fast](https://github.com/tesseract-ocr/tessdata_fast) model (Apache 2.0), DejaVu Serif font (Bitstream Vera free license).
