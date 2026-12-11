#!/usr/bin/env python3
msgs = []
with open("data/corpus_flat.txt", encoding="utf-8", errors="replace") as f:
    for idx, line in enumerate(f):
        if "/m01/" not in line or "\t" not in line:
            continue
        url, dig = line.rstrip("\r\n").split("\t", 1)
        dig = dig.strip()
        if len(dig) >= 30:
            msgs.append((idx, url, dig))

within_grp_dbl = within_grp_tot = bound_dbl = bound_tot = 0
no_repeat_groups = total_groups = 0
msg_stats = []

for idx, url, dig in msgs:
    body = dig[10:]
    for g_start in range(0, len(body) - 4, 5):
        grp = body[g_start:g_start+5]
        total_groups += 1
        if len(set(grp)) == 5:
            no_repeat_groups += 1
        for k in range(4):
            within_grp_tot += 1
            if grp[k] == grp[k+1]:
                within_grp_dbl += 1
        if g_start + 5 < len(body):
            bound_tot += 1
            if grp[4] == body[g_start+5]:
                bound_dbl += 1

    pairs = len(body) - 1
    dbl = sum(body[i] == body[i+1] for i in range(pairs))
    adj1 = sum((int(body[i]) - int(body[i+1])) % 10 in (1, 9) for i in range(pairs))
    msg_stats.append((dbl / pairs, adj1 / pairs, idx, len(dig), dig[:15]))

print(f"Totaal M01 berichten: {len(msgs)}")
print(f"5-cijfergroepen met 5 UNIEKE cijfers: {no_repeat_groups}/{total_groups} ({no_repeat_groups/total_groups*100:.2f}% | verwacht bij random: 30.24%)")
print(f"Dubbele cijfers BINNEN 5-cijfergroep (pos 1-4): {within_grp_dbl}/{within_grp_tot} ({within_grp_dbl/within_grp_tot*100:.3f}% | verwacht: 10.000%)")
print(f"Dubbele cijfers OP GROEPSGRENS (pos 5->1)   : {bound_dbl}/{bound_tot} ({bound_dbl/bound_tot*100:.3f}% | verwacht: 10.000%)")

low_dbl = [x for x in msg_stats if x[0] < 0.04]
norm_dbl = [x for x in msg_stats if x[0] >= 0.07]
print(f"\nVerdeling M01 berichten:")
print(f"  - Berichten met < 4% dubbels (niet-OTP / handmatig): {len(low_dbl)}/{len(msgs)}")
print(f"  - Berichten met >=7% dubbels (echt OTP-gedrag)     : {len(norm_dbl)}/{len(msgs)}")
print("\nVoorbeelden sterk niet-random M01 berichten:")
for d_r, a_r, idx, ln, head in sorted(msg_stats)[:10]:
    print(f"  #{idx:3d} (len={ln:3d}) | dbl={d_r*100:5.2f}% | step±1={a_r*100:5.2f}% | {head}...")
