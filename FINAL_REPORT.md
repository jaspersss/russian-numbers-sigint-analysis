# Cryptographic & Forensic SIGINT Analysis: Russian 6 (`M14`, `F06`, `S06`, `F01`)

**Date:** December 2, 2026  
**Analyzed Corpus:** 2,460 unique number-station messages (`corpus_flat.txt`, `extra_m14_f06.txt`, `extra_s06_f01.txt`)  
**Objective:** Identification of key reuse (*Depth of 2*), linear/additive key combinations across stations and schedules, and operational anomalies in dummy traffic.

---

## 1. Executive Summary

Through large-scale multi-threaded C scans and statistical metadata analysis on the *Russian 6* archive (Priyom.org, 2014–2025), three core mechanisms have been demonstrated that break the classical assumption of a strict *One-Time Pad* (OTP):

1. **Multi-year key recycling with decimal carry (`F06/60146` $\leftrightarrow$ `M14/952`):** Key tapes broadcast in 2017 on the digital station `F06/60146` were reused four years later (summer 2021) when constructing Morse broadcasts on sister station `M14/952` (Khabarovsk *Pacific Weekdays* network). The combination does not operate digit-by-digit modulo 10, but via **5-digit decimal addition and subtraction with carry/borrow**.
2. **Post-encryption digit substitutions and *Gambler's Fallacy* dummy traffic (`F06`):** Several long `F06` schedules exhibit statistically demonstrable dummy traffic (`dbl < 2.6%` vs. `10.0%` expected by chance), while five specific broadcasts contain exact 1-to-1 digit substitutions introduced **after encryption** in the message body.
3. **Modular block assembly on fixed calendar weekends (`S06/480`):** Voice station `S06/480` does not exhibit true key reuse (*Depth of 2*), but annually splices identical pre-fabricated digit blocks together behind a new 8-digit header on the same calendar weekends (2018–2023).

---

## 2. Evidence 1: Time Reversal & Decimal Carry (`F06/60146` $\leftrightarrow$ `M14/952`)

### 2.1 Network Context (Khabarovsk *Pacific Weekdays*)
Within the *Russian 6* operator, the Khabarovsk transmitter site broadcasts hour after hour on weekdays across four linked schedules:
* `00:00` / `01:00` UTC: `F01 Pacific Weekdays` (digital)
* `02:00` / `03:00` UTC: `F06 / 60146` (digital)
* `04:00` UTC: `S06 / 480` (voice)
* `05:00` UTC: `M14 / 952` (Morse)

### 2.2 Mathematical Relationships (5-digit integers $\bmod 100{,}000$)
In `F06/60146`, the unencrypted routing header spans exactly the first 4 groups (`pos 0..19`, format `11166 60146 <ID> 02459`). Starting at **Group 4 (`pos 20`)**, the fixed group frame locks in. When 5-digit groups are combined not digit-by-digit modulo 10, but as **standard 5-digit decimal integers (with carry/borrow)**, all payload groups collapse around a single sharp constant:

| Target Message (`F06/60146`, 2017) | Linked `M14/952` Messages (Summer 2021) | Formula (5-digit groups $\bmod 100{,}000$) | Span & Precision |
| :--- | :--- | :--- | :--- |
| `orig#875` (`len=1240`, offset `+0`) | `orig#811` (2021-07-13, `+5`)<br>`orig#821` (2021-06-25, `+42`) | $G_{811} + G_{821} - G_{875} \equiv \mathbf{11210 \pm 60}$ | **38 / 38 groups** (`pos 20..209`, 190 digits) |
| `orig#878` (`len=1240`, offset `+0`) | `orig#780` (2021-08-25, `+61`)<br>`orig#838` (2021-06-01, `+25`) | $G_{780} - G_{838} - G_{878} \equiv \mathbf{20898 \pm 12}$ | **34 / 34 groups** (`pos 20..189`, 170 digits)* |

*\*Except for two single-digit Morse reception errors (`+19998` = $+20000 - 2$ and `-104` = $-100 - 4$).*

### 2.3 Implications for the Key System
* **Carry proof:** Without decimal carry, apparent `-1` deviations (`9 mod 10`) appeared in columns `0..2`. Once carry is accounted for, those deviations vanish completely (correlation without carry: `0/26` in column 0 and `0/20` in column 1).
* **Limited overlap length (~170–190 digits):** Both tail scans and a Meet-in-the-Middle scan across `pos 200..1100` confirm that the coupling ends as soon as the corresponding `M14` broadcast concludes.
* **Fixed prefixes:** Because the difference across all groups stays within $\pm 12$ (`#878`) and $\pm 60$ (`#875`) out of $100{,}000$, the leading 3 to 4 digits of each 5-digit group in this series carry no independent plaintext; only the last 1–2 digits vary.

---

## 3. Evidence 2: Operational Anomalies & Dummy Traffic in `F06`

### 3.1 Exact 1-to-1 Post-Encryption Digit Substitutions
In five `F06` broadcasts, one specific digit is completely absent from the encrypted body (`pos 25..end-20`), while exactly one other digit doubles in frequency — uniformly across all 5 group columns:

| Corpus ID | Schedule | Body Length | $\chi^2$ | Missing Digit (body) | Doubled Digit | Inferred Substitution |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `extra#102` | `f06/00052-1500z` | 560 | `102.2` | `1` (4×) | `3` (110×) | `1` $\rightarrow$ `3` |
| `extra#118` | `f06/10064` | 376 | `96.4` | `7` (1×) | `0` (82×) | `7` $\rightarrow$ `0` |
| `extra#121` | `f06/20218` | 496 | `89.6` | `3` (0×) | `2` (93×) | `3` $\rightarrow$ `2` |
| `extra#131` | `f06/30132` | 297 | `116.9` | `1` (0×) & `7` (0×) | `8` (60×) & `9` (55×) | `1, 7` $\rightarrow$ `8, 9` |
| `extra#499` | `f06/70048` | 301 | `48.8` | `2` (1×) | `1` (53×) | `2` $\rightarrow$ `1` |

* **Forensic localization:** In all five messages, the 20-digit header (`11166 ...`) is completely intact (including the digit `1` in `11166`). Thus, the substitution occurs **after encryption** during payload preparation at the transmitter, rather than in the BFSK modulator.

### 3.2 *Gambler's Fallacy* Dummy Traffic in `F06`
As previously demonstrated for Morse station `M01`, several long `F06` messages exhibit a uniform digit distribution ($\chi^2 < 18$) while avoiding nearly all consecutive identical digits (expected by chance: `10.0%`):
* `orig#882` (`f06/90017`, 810 digits): **`1.4%`** double digits
* `extra#137` (`f06/40034`, 1,320 digits): **`1.7%`** double digits
* `extra#133` (`f06/30132`, 1,030 digits): **`1.8%`** double digits
* `extra#128` (`f06/30011`, 1,280 digits): **`2.3%`** double digits

### 3.3 Pure Retransmissions
Within `f06/00052` (`extra#16` vs. `extra#44`) and `f06/70202` (`#571/#624`, `#572/#625`, `#575/#620`, `#588/#660`), encrypted messages are repeated **99.0%–100.0%** unchanged, with only 4 to 7 digits modified in the header.

---

## 4. Evidence 3: Modular Block Assembly in `S06/480`

Weekend broadcasts of `S06/480` (2018–2023) show high mutual similarity (`43%` to `99.5%`), but this turns out not to be key reuse (*Depth of 2*) on new plaintext. Instead, on recurring calendar weekends, existing pre-fabricated blocks are spliced together behind a new 8-digit header (`480 <ID> <groups>`):

* `#146` (Apr 13, 2019, `480 195 42`): `[Block A] + [Block B] + [Block C]`
* `#116` (Apr 10, 2021, `480 156 42`): `[Block X] + [Block B] + [Block C]` (100% identical to `#146` from group 12 to the end)
* `#114` (Apr 24, 2021, `480 136 44`): `[Block A] + [Block B] + [Block Y]` (100% identical to `#146` from the start through group 25)

---

## 5. Excluded Hypotheses (Negative Results)

To rule out blind spots, the following exhaustive scans were executed on Apple Silicon M5 (10 threads):

| Campaign / Script | Scope | Hypothesis Tested | Outcome |
| :--- | :--- | :--- | :--- |
| `deep_campaign.c` | Full main corpus (~750 messages, 12.46B combinations) | 4-message linear relations ($A \pm B \pm C - D \bmod 10$) & shuffled 30-digit key blocks | **0 hits** (100% completed) |
| `scan_f06_internal.py` & `check_f06_depths.py` | All 686 `F06` messages (incl. offsets `0, 5, 10`) | Internal autocorrelation within `#875`/`#878`, *Depth of 2*, and 3-way relations within `f06/60146` | **0 hits** |
| `scan_s06_f01_3way.c` | 714 `S06`/`F01` messages (2017–2021, 44,105 slices) vs. 93 `F06/60146` targets | Decimal carry 3-way relations ($\pm 200$ over 24 groups) within Khabarovsk | **0 hits** |
| `scan_m14_f06_carry.c` | All 122 `M14` messages (offsets `0..69`) vs. 681 `F06` messages | Carry 3-way relations on **every** possible constant (`00000..99999`) | **Only the 2 proven `F06/60146` couplings (`24/24` and `23/24`)** |

---

## 6. Overview of Analysis Artifacts

* **Datasets:** `corpus_flat.txt`, `extra_m14_f06.txt`, `m14_f06_metadata.tsv`, `extra_s06_f01.txt`, `s06_f01_metadata.tsv`
* **C Scanners:** `deep_campaign.c`, `scan_extra_f06.c`, `scan_s06_f01_3way.c`, `scan_m14_f06_carry.c`
* **Forensic Python Scripts:** `step1_mystery_cols.py`, `step1b_and_step3.py`, `step2_f06_deepdive.py`, `scan_f06_internal.py`, `check_f06_depths.py`, `inspect_f06_anomalies.py`, `scan_chabarovsk.py`
