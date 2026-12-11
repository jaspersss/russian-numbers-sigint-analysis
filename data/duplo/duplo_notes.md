# Inventory: Duplo, Duplicate, Null, and Test Traffic on Priyom.org

## 1. Stations and Operators with Duplo / Duplicate / Null / Test Traffic
On Priyom.org, the explicit term **"duplo"** does not appear as a standalone station title on the `/number-stations/` index pages, but the concept of **repeated/duplicate traffic, null messages, and test transmissions** is documented for the following operators and stations:
- **Russian 7 (`E07`, `M12`, `V07`, `XPA`, `XPA2`, `XPB`)**:
  - **Test transmissions**: Priyom notes for *Russian 7* that this operator occasionally broadcasts continuous, linear test sessions on a known test frequency (e.g., the female E07 voice heard during test transmissions on October 2, 2021).
  - **Duplicate / repeated traffic**: In the collected `E07` and `M12` schedules, 1 message (`duplo_or_duplicate`) was found to occur twice identically.
- **Russian 6 (`M14`, `F06`, `S06`, `F01`)**:
  - **Null messages**: Both `M14` (`<3-digit ID> 00000`) and `F06` (`11166 <schedule> 00000 00000 00000`) have explicit null formats when no traffic is present.
  - **Fake Traffic Network (`m14/fake-messages`)**: Repeated/recycled dummy traffic from Smolensk over many years (active until March 2021).

---

## 2. Summary of Harvested Messages in `data/duplo/duplo_messages.tsv`
In total, **1,277** unique messages (≥ 50 digits) were harvested from the `E07` and `M12` schedules on Priyom.org:
- **By `category`**:
  - `regular_reference`: **1,276**
  - `duplo_or_duplicate`: **1**
  - `null_or_test`: **0** (null messages on Priyom are shorter than 50 digits and fall below the length threshold)
- **By `net`**:
  - `E07`: **764**
  - `M12`: **513**
- **Years covered**: `2013`, `2016`, `2017`, `2018`, `2019`, `2020`, `2023` (and `unknown` for older/undated archive tables).
