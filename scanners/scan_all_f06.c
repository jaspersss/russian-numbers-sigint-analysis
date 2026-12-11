#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define MAX_MSGS 2048
#define MAX_LEN  4096
#define MAX_OFF  80

typedef struct {
    int id;
    int len;
    char net[32];
    uint8_t d[MAX_LEN];
} Msg;

static Msg msgs[MAX_MSGS];
static int n_msgs = 0;

void get_net(const char *url, char *out) {
    const char *p = strstr(url, "number-stations/");
    if (!p) { strcpy(out, "unk"); return; }
    p += 16;
    const char *s = strchr(p, '/');
    if (!s) { strcpy(out, "unk"); return; }
    p = s + 1;
    size_t n = strcspn(p, "/\r\n");
    if (n >= 31) n = 30;
    memcpy(out, p, n);
    out[n] = '\0';
}

int main(void) {
    FILE *f = fopen("data/corpus_flat.txt", "r");
    if (!f) { perror("data/corpus_flat.txt"); return 1; }
    char line[65536];
    int raw_id = 0;
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char *dig = tab + 1;
        int len = (int)strcspn(dig, "\r\n");
        int cur_id = raw_id++;
        if (len < 60 || len >= MAX_LEN) continue;
        Msg *m = &msgs[n_msgs++];
        m->id = cur_id;
        m->len = len;
        get_net(line, m->net);
        for (int i = 0; i < len; i++) m->d[i] = (uint8_t)(dig[i] - '0');
    }
    fclose(f);

    typedef struct { int idx; int off; int rem; const uint8_t *p; } Slice;
    Slice *sl = malloc(sizeof(Slice) * MAX_MSGS * MAX_OFF);
    int n_sl = 0;
    for (int i = 0; i < n_msgs; i++) {
        if (strcmp(msgs[i].net, "m14") != 0) continue;
        int mo = msgs[i].len - 100;
        if (mo > MAX_OFF) mo = MAX_OFF;
        for (int o = 0; o < mo; o++) {
            sl[n_sl++] = (Slice){ i, o, msgs[i].len - o, msgs[i].d + o };
        }
    }

    printf("Geladen: %d M14-slices (offsets 0..%d). Scannen op alle F06/F06A/F01-berichten...\n\n", n_sl, MAX_OFF - 1);

    for (int ci = 0; ci < n_msgs; ci++) {
        if (strcmp(msgs[ci].net, "f06") != 0 &&
            strcmp(msgs[ci].net, "f06a") != 0 &&
            strcmp(msgs[ci].net, "f01") != 0) continue;
        if (msgs[ci].len < 130) continue;

        int span_test = msgs[ci].len < 180 ? msgs[ci].len : 180;
        int cols[120], n_cols = 0;
        for (int p = 30; p < span_test; p++) {
            if ((p % 5) <= 2) cols[n_cols++] = p;
        }
        int thresh = (n_cols * 72) / 100;
        int found = 0;

        for (int a = 0; a < n_sl - 1; a++) {
            if (sl[a].rem < span_test) continue;
            for (int b = a + 1; b < n_sl; b++) {
                if (sl[b].rem < span_test) continue;
                if (sl[a].idx == sl[b].idx) continue;

                int hit_plus = 0, hit_minus = 0;
                for (int k = 0; k < n_cols; k++) {
                    int p = cols[k];
                    int va = sl[a].p[p], vb = sl[b].p[p], vc = msgs[ci].d[p];
                    if ((va + vb - vc + 10) % 10 <= 3) hit_plus++;
                    if ((va - vb - vc + 20) % 10 <= 3) hit_minus++;
                }
                if (hit_plus >= thresh) {
                    printf("TREFFER [%s #%d len=%d] | A+B-C: %d/%d (%.1f%%) in {0..3} | A=#%d@+%d + B=#%d@+%d\n",
                           msgs[ci].net, msgs[ci].id, msgs[ci].len, hit_plus, n_cols,
                           100.0 * hit_plus / n_cols, msgs[sl[a].idx].id, sl[a].off, msgs[sl[b].idx].id, sl[b].off);
                    found++;
                }
                if (hit_minus >= thresh) {
                    printf("TREFFER [%s #%d len=%d] | A-B-C: %d/%d (%.1f%%) in {0..3} | A=#%d@+%d - B=#%d@+%d\n",
                           msgs[ci].net, msgs[ci].id, msgs[ci].len, hit_minus, n_cols,
                           100.0 * hit_minus / n_cols, msgs[sl[a].idx].id, sl[a].off, msgs[sl[b].idx].id, sl[b].off);
                    found++;
                }
            }
        }
        if (found == 0) {
            printf("Geen M14-paar voor %s #%d (len=%d)\n", msgs[ci].net, msgs[ci].id, msgs[ci].len);
        }
    }
    free(sl);
    return 0;
}
