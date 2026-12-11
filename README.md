# SIGINT & Cryptanalysis Research Project (Russian 6 / Priyom.org)

This repository contains the datasets, multi-threaded C scanners, Python analysis scripts, working notes, and final report from the forensic and cryptanalytic investigation of Russian numbers stations (**M14**, **F06**, **F01**, **S06**).

## Repository Structure

- `README.md` — Project overview and reproduction instructions.
- `FINAL_REPORT.md` — Full final report detailing all verified findings and negative results.
- `post.md` — Concise research note summarizing the key discoveries.
- `verify_findings.py` — Standalone Python verification script (standard library only).
- `data/` — Datasets, metadata tables, and harvested message corpora (`corpus_flat.txt`, `extra_m14_f06.txt`, `m14_f06_metadata.tsv`, `extra_s06_f01.txt`, `s06_f01_metadata.tsv`, `m14_fake_samples.txt`, `.csv`, `.json`).
- `scanners/` — C source files (`*.c`) for large-scale multi-threaded correlation and cryptanalytic scans.
- `scripts/` — Python scripts for data collection, metadata construction, and forensic analysis (`*.py`).
- `notes/` — Working notes, scanner state files (`*.state`), hit logs (`*hits*.txt`), and technical summaries (`khabarovsk_and_fake_notes.md`, `protocol_f06_m14.md`).
- `scraper/` — Data harvesting and corpus filtering scripts for Priyom.org and Bluesky.

## Running Verification

Run the master verification script from the repository root:

```bash
python3 verify_findings.py
```

## Compiling the C Scanners (Apple Silicon)

The C scanners in `scanners/` are optimized for Apple Silicon (or any modern Clang/GCC with pthreads) and can be compiled into `bin/` as follows:

```bash
mkdir -p bin
clang -O3 -mcpu=native -pthread scanners/scan_m14_f06_carry.c -o bin/scan_m14_f06_carry
clang -O3 -mcpu=native -pthread scanners/scan_s06_f01_3way.c -o bin/scan_s06_f01_3way
clang -O3 -mcpu=native -pthread scanners/scan_extra_f06.c -o bin/scan_extra_f06
clang -O3 -mcpu=native -pthread scanners/deep_campaign.c -o bin/deep_campaign
```

## License & Attribution

This project is dual-licensed:

- **Own Source Code** (`scanners/`, `scripts/`, `scraper/`, `verify_findings.py`): Licensed under the [MIT License](LICENSE).
- **Own Results, Reports & Notes** (`FINAL_REPORT.md`, `post.md`, `notes/`, and derived analysis outputs): Licensed under the [Creative Commons Attribution 4.0 International (CC BY 4.0)](LICENSE-DATA) license.
- **Third-Party Source Data**: Underlying raw reception logs and archival tables in `data/` and `scraper/` are sourced from [Priyom.org](https://priyom.org/) and [Numbers & Oddities](https://www.numbersoddities.nl/). They are **not** covered by this repository's MIT or CC BY 4.0 licenses and remain subject to their respective licenses and terms.
