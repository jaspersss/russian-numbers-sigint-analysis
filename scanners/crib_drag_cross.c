#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define CRIB_LEN 18
#define HASH_SIZE (1 << 21) // 2M buckets

typedef struct {
    int id;
    int len;
    uint8_t *digits;
    char label[256];
} Message;

typedef struct Node {
    uint64_t key_packed;
    int msg_id;
    int offset;
    int crib_id;
    struct Node *next;
} Node;

static Node **table;

static inline uint64_t pack18(const uint8_t *k) {
    uint64_t v = 0;
    for (int i = 0; i < CRIB_LEN; i++) v = v * 10ULL + k[i];
    return v;
}

int main(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : "data/corpus_flat.txt";
    FILE *f = fopen(path, "r");
    if (!f) { perror("fopen"); return 1; }

    int cap = 4096, num_msgs = 0;
    Message *msgs = malloc(sizeof(Message) * cap);
    char line[65536];
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char *dig = tab + 1;
        int len = (int)strcspn(dig, "\r\n");
        if (len < 50) continue;
        if (num_msgs >= cap) { cap *= 2; msgs = realloc(msgs, sizeof(Message) * cap); }
        Message *m = &msgs[num_msgs];
        m->id = num_msgs;
        m->len = len;
        m->digits = malloc(len);
        for (int k = 0; k < len; k++) m->digits[k] = (uint8_t)(dig[k] - '0');
        strncpy(m->label, line, sizeof(m->label) - 1);
        m->label[sizeof(m->label) - 1] = '\0';
        num_msgs++;
    }
    fclose(f);

    // Russische Straddling Checkerboard & protocol-cribs (18 cijfers per crib)
    // 0: Null-padding eindblok (veelgebruikt in Russische OTP om laatste 5-groep te vullen)
    // 1: Cijfer-escape blok (99 / 88 herhaling voor coördinaten/tijdstempels)
    // 2: Checkerboard "ПРИНЯТО" (ontvangen) + spatie/eindmarker
    // 3: Checkerboard "СРОЧНО" (spoed) + nummer-escape
    // 4: Checkerboard "ЗДРАВИЯ ЖЕЛАЮ" (standaard maritieme/militaire groet)
    // 5: Checkerboard "КООРДИНАТЫ" (coördinaten)
    const char *crib_names[] = {
        "NULL_PADDING_00000",
        "FIG_ESCAPE_99_88",
        "CB_PRINYATO_RECV",
        "CB_SROCHNO_URGENT",
        "CB_ZDRAVIYA_GREET",
        "CB_KOORDINATY_POS"
    };
    const char *crib_strs[] = {
        "000000000000000000",
        "990001122334455990",
        "847358918629100000",
        "672918529199001200",
        "828170803589048305",
        "832278135800991122"
    };
    int num_cribs = 6;
    uint8_t cribs[6][CRIB_LEN];
    for (int c = 0; c < num_cribs; c++) {
        for (int k = 0; k < CRIB_LEN; k++) cribs[c][k] = (uint8_t)(crib_strs[c][k] - '0');
    }

    table = calloc(HASH_SIZE, sizeof(Node *));
    long long inserted = 0, collisions = 0;
    int shown = 0;

    printf("=== SAMENVATTING STAP 3 (Straddling Checkerboard Crib-Dragger) ===\n");

    for (int i = 0; i < num_msgs; i++) {
        const Message *m = &msgs[i];
        // Sla bekende test/keyboard-walk berichten over
        int adj = 0;
        for (int k = 0; k < m->len - 1; k++) {
            int d = (m->digits[k+1] - m->digits[k] + 10) % 10;
            if (d == 1 || d == 9) adj++;
        }
        if ((double)adj / (m->len - 1) > 0.30) continue;

        for (int c = 0; c < num_cribs; c++) {
            for (int pos = 0; pos <= m->len - CRIB_LEN; pos++) {
                uint8_t cand_key[CRIB_LEN];
                for (int k = 0; k < CRIB_LEN; k++) {
                    cand_key[k] = (m->digits[pos + k] - cribs[c][k] + 10) % 10;
                }
                uint64_t packed = pack18(cand_key);
                uint32_t h = (uint32_t)((packed * 11400714819323198485ULL) >> (64 - 21));

                for (Node *cur = table[h]; cur != NULL; cur = cur->next) {
                    if (cur->key_packed == packed && cur->msg_id != i && cur->crib_id != c) {
                        if (strcmp(msgs[cur->msg_id].label, m->label) != 0) {
                            collisions++;
                            if (shown < 8) {
                                shown++;
                                printf("  #%d: sleutel-match (18 cijfers) | msgA=%d @+%d (%s) <-> msgB=%d @+%d (%s)\n",
                                       shown, cur->msg_id, cur->offset, crib_names[cur->crib_id],
                                       i, pos, crib_names[c]);
                            }
                        }
                    }
                }

                Node *nd = malloc(sizeof(Node));
                nd->key_packed = packed;
                nd->msg_id = i;
                nd->offset = pos;
                nd->crib_id = c;
                nd->next = table[h];
                table[h] = nd;
                inserted++;
            }
        }
    }

    printf("Geteste crib-posities : %lld\n", inserted);
    printf("Gevonden key-matches  : %lld (verwacht bij pure random ~%.2f)\n",
           collisions, (double)inserted * (double)inserted / (2.0 * 1e18));
    return 0;
}
