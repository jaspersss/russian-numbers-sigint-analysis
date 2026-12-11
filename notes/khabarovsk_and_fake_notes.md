# Technical Notes: Khabarovsk / Pacific Weekdays (S06 & F01) and the Smolensk Fake Traffic Network

## 1. Harvested S06 and F01 Schedules and Years (2017–2021)
From the Priyom.org archives, **1,653** new unique messages (≥ 50 digits, not present in `corpus_flat.txt` or `extra_m14_f06.txt`) were collected:
- **S06**: **1,299** messages (years 2014–2025, plus older/undated logs).
  - `s06/480` and `s06/480-weekdays` **both** contain substantial traffic from 2017–2021, including **5** from 2017, **34** from 2018, **27** from 2019, and **89** from 2021 (as well as 206 from 2022 and 232 from 2023).
- **F01**: **354** messages (years 2016–2025).
  - `f01/pacific-weekdays` contains **6** messages from **2017** and **52** messages from **2021**.

---

## 2. The Smolensk Fake Traffic Network (`m14/fake-messages`)
According to Priyom.org, the *Fake Traffic Network* operated from the **Smolensk** transmitter site (from the early 2000s until permanent shutdown in March 2021, following a reduction in late 2019 and a brief resumption in February 2021).
- **Identification features & error patterns**:
  - The same messages were often repeated **unchanged for years**.
  - Messages were occasionally shared verbatim or reused across different schedules (or partially reused and extended).
  - Until the mid-2010s, messages had fixed group counts and exhibited **non-random digit sequences** indicative of manual keypad entry.
  - **Null messages** were rare; after a null message, subsequent broadcasts typically resumed transmitting the old traffic.
  - `m14/fake-messages` itself no longer contains individual message logs (it is an overview page listing affected schedules such as M14 ID `523` and `617`, hence 0 extracted sequences in `m14_fake_samples.txt`).

---

## 3. Relationship Between `F01`, `F06/60146`, `S06/480`, and `M14/952`
- All four belong to the **Russian 6 operator**, which transmits the same underlying messages/schedules across multiple modes:
  - **F01** and **F06** (such as `F06/60146` and `F01 Pacific Weekdays`): digital FSK modes.
  - **S06** (such as `S06/480`): voice mode (Slavic/Russian).
  - **M14** (such as `M14/952`): Morse mode (CW).
- The Pacific Weekdays / Khabarovsk schedules (`S06/480`, `F01/pacific-weekdays`, `F06/60146`, `M14/952`) form a parallel multi-mode broadcast structure operated by the same entity, active during the same periods (including 2017 and 2021).
