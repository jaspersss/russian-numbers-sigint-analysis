**Research note: Cross-network key recycling with decimal carry (`F06/60146` ↔ `M14/952`) & post-encryption digit substitutions in `F06`**

While running automated cross-correlation scans across the Priyom *Russian 6* archive (`M14`, `F06`, `S06`, `F01`), we found two verifiable structural patterns that deviate from standard digit-wise mod-10 One-Time Pad behavior:

### 1. 2017 → 2021 Key Recycling with 5-Digit Decimal Carry (`F06/60146` ↔ `M14/952`)

Two 2017 transmissions on `F06/60146` share an additive linear relationship with four summer 2021 transmissions on sister schedule `M14/952` (Khabarovsk Pacific Weekdays network). Crucially, the relationship only aligns cleanly when 5-digit groups are added/subtracted as **base-10 integers with carry/borrow ($\bmod 100{,}000$)** rather than digit-by-digit $\bmod 10$:

* **`F06/60146` (2017, msg ID `63038`, 244 groups)** ↔ **`M14/952` (2021-07-13, ID `140`) & `M14/952` (2021-06-25, ID `772`)**
  * Alignment: `M14_2021-07-13` (offset `+5` digits) + `M14_2021-06-25` (offset `+42` digits) − `F06_63038` (offset `+0`)
  * Result: All **38 payload groups** (groups 4..41, after the 20-digit header) collapse to **`11210 ± 60`** ($\bmod 100{,}000$).

* **`F06/60146` (2017, msg ID `73245`, 244 groups)** ↔ **`M14/952` (2021-08-25, ID `523`) & `M14/952` (2021-06-01, ID `666`)**
  * Alignment: `M14_2021-08-25` (offset `+61` digits) − `M14_2021-06-01` (offset `+25` digits) − `F06_73245` (offset `+0`)
  * Result: All **34 payload groups** (groups 4..37) collapse to **`20898 ± 12`** ($\bmod 100{,}000$), with only two single-digit Morse reception errors (`+20000` and `-100`).

In both cases, the coupling spans one full `M14` message length (~170–190 digits), leaving only the last 1–2 digits of each 5-digit group varying.

### 2. Post-Encryption 1-to-1 Digit Substitutions in `F06` Anomalies

For the known `F06` messages with missing payload digits, frequency analysis across all 5 group columns shows that the missing digit is not merely dropped, but **1-to-1 substituted** into a single doubled digit:

* `f06/00052-1500z` (ID `96412`): `1` → `3` ($\chi^2 = 102.2$)
* `f06/10064` (ID `32147`): `7` → `0` ($\chi^2 = 96.4$)
* `f06/20218` (ID `60183`): `3` → `2` ($\chi^2 = 89.6$)
* `f06/30132` (ID `34952`): `1, 7` → `8, 9` ($\chi^2 = 116.9$)
* `f06/70048` (ID `57138`): `2` → `1` ($\chi^2 = 48.8$)

Because the 20-digit header (`11166 ...`) remains completely intact in all five broadcasts (including `1`s in `11166`), the substitution occurs in payload preparation/entry *after* encryption rather than in the transmitter modulator. Several long `F06` schedules (`90017`, `40034`, `30132`, `30011`) also exhibit a strong *Gambler's Fallacy* doublet deficit (`1.4%–2.3%` adjacent identical digits vs. `10.0%` expected), matching known manual dummy-traffic signatures.
