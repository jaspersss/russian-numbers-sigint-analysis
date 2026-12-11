# Technical Summary: F06 and M14 Protocols (Priyom.org)

## 1. Relationship Between M14 and F06 (SIGINT Analysis)
According to public SIGINT analysis (Priyom.org / ENIGMA 2000), both **M14** and **F06** belong to the same Russian network, designated as the **"Russian 6 operator"** (also associated with counterpart stations E06, E17, G06, S06, V06, V23, and F01):
- **M14** is the **Morse (CW) variant** of this operator. Digits are transmitted using cut numbers (short zero `T`, a single dash).
- **F06** is the **digital FSK variant** of the same operator. The 5-group headers of F06 use the same link identifiers as two-way communications with Russian diplomatic missions, indicating diplomatic/intelligence posts as recipients.

---

## 2. Structure of Headers, Callsigns, and Synchronization Markers

### M14 (Morse)
- **Null message**: 4-minute repetition of the 3-digit ID (callsign), followed by `00000` (e.g., `382 382 382 00000`).
- **Single-part traffic message**:
  1. **Preamble / Header**: 3-digit ID (callsign), followed by a 3-digit message group (twice) and the **group count** (twice), terminated with `= =` (e.g., `381 642 642 108 108 = =`).
  2. **Body**: 5-digit groups, each sent twice (paired).
  3. **Postamble**: `= =`, repetition of the 3-digit group (twice), the group count (twice), and `00000`.
- **Two-part traffic message**: Two consecutive messages separated by a 1-minute pause, each with its own 3-digit ID, message group, and group count.

### F06 (FSK / Digital)
- **Physical layer & synchronization**: Custom BFSK (mark +500 Hz, space -500 Hz, big-endian). Each transmission is divided into **288-bit blocks** starting with a fixed **32-bit synchronization marker `0x7d12b0e6`**, followed by an 11-bit block index + 5-bit Hamming ECC and an interleaved 144-bit payload (128-bit data + 16-bit CRC-16-CCITT) with 96-bit ECC. Block indices divisible by 16 (`#0, #16, #32, ...`) are metadata blocks.
- **Message header**: Consists of **5 groups of 5 digits**. Most messages begin with `11166` (indicating a text message with urgent priority), followed by the 5-digit schedule/callsign ID (such as `60146`), `00000` (omitted in normalized sequences in some logs), a 5-digit sequence/identification number, and a length/group indicator.
- **Null message**: The 5-group header followed by `00000` three times.
- **Postamble**: The message ends with a 5-digit group consisting of a **2-digit serial number** (`01`–`99`, incrementing per new message) followed by the **3-digit group count**.
- **Repeat schedule**: Regular F06 broadcasts consist of 3 identical transmissions spaced 10 minutes apart (each 1–3 MHz higher or lower), often repeated the following day when carrying actual traffic. 10 minutes before the first broadcast, a test string (`464646` in ASCII) is transmitted.

---

## 3. Known Encryption
- Both M14 and F06 transmit **5-digit number groups** considered in public SIGINT sources to be **One-Time Pad (OTP)** ciphertext.
- Unlike some other stations (such as M08 or Cuban/Asian networks), no publicly confirmed Straddling Checkerboard tables or fixed 2-digit codebook groups are known for M14/F06; the 5-digit groups form the encrypted payload on top of the plaintext headers and postambles described above.
