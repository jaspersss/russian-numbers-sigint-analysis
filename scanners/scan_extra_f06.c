#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>

#define MAX_MSGS 4096
#define MAX_LEN  4096
#define MAX_OFF  120
#define NTHREADS 10

typedef struct {
    int id;
    int src;
    int len;
    char net[32];
    char url[256];
    uint8_t d[MAX_LEN];
} Msg;

typedef struct { int midx; int off; int rem; const uint8_t *p; } Slice;

static Msg msgs[MAX_MSGS];
static int n_msgs = 0;
static Slice *sl = NULL;
static int n_sl = 0;

static int cur_ci = 0;
static int cur_span = 0;
static int cur_cols[120];
static int cur_ncols = 0;
static int cur_thresh = 0;
static _Atomic int next_a = 0;
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;

void get_net(const char *url, char *out) {
    const char *p = strstr(url, "number-stations/");
    if (p) {
        p += 16;
        const char *s = strchr(p, '/');
        if (s) {
            p = s + 1;
            size_t n = strcspn(p, "/\r\n");
            if (n >= 31) n = 30;
            memcpy(out, p, n);
            out[n] = '\0';
            return;
        }
    }
    if (strstr(url, "m14") || strstr(url, "M14")) { strcpy(out, "m14"); return; }
    if (strstr(url, "f06") || strstr(url, "F06")) { strcpy(out, "f06"); return; }
    strcpy(out, "unk");
}

void load_file(const char *path, int src_tag) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return; }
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
        char net[32];
        get_net(line, net);
        if (strcmp(net, "m14") != 0 && strcmp(net, "f06") != 0) continue;
        if (n_msgs >= MAX_MSGS) break;
        Msg *m = &msgs[n_msgs++];
        m->id = cur_id;
        m->src = src_tag;
        m->len = len;
        strcpy(m->net, net);
        snprintf(m->url, sizeof(m->url), "%.255s", line);
        for (int i = 0; i < len; i++) m->d[i] = (uint8_t)(dig[i] - '0');
    }
    fclose(f);
}

void *scan_worker(void *arg) {
    (void)arg;
    const uint8_t *vc_arr = msgs[cur_ci].d;
    int span_test = cur_span;
    int ncols = cur_ncols;
    int thresh = cur_thresh;

    while (1) {
        int a = atomic_fetch_add_explicit(&next_a, 1, memory_order_relaxed);
        if (a >= n_sl - 1) break;
        if (sl[a].rem < span_test) continue;
        const uint8_t *pa = sl[a].p;
        int mid_a = sl[a].midx;

        for (int b = a + 1; b < n_sl; b++) {
            if (sl[b].rem < span_test || mid_a == sl[b].midx) continue;
            const uint8_t *pb = sl[b].p;
            int hp = 0, hm = 0;
            for (int k = 0; k < ncols; k++) {
                int p = cur_cols[k];
                int va = pa[p], vb = pb[p], vc = vc_arr[p];
                int dp = (va + vb - vc + 10) % 10;
                int dm = (va - vb - vc + 20) % 10;
                if (dp <= 3 || dp == 9) hp++;
                if (dm <= 3 || dm == 9) hm++;
            }
            if (hp >= thresh || hm >= thresh) {
                pthread_mutex_lock(&out_lock);
                if (hp >= thresh) {
                    printf("TREFFER [F06 %s#%d len=%d] | A+B-C: %d/%d (%.1f%%) | A=%s#%d@+%d + B=%s#%d@+%d | %s\n",
                           msgs[cur_ci].src ? "extra" : "orig", msgs[cur_ci].id, msgs[cur_ci].len,
                           hp, ncols, 100.0 * hp / ncols,
                           msgs[mid_a].src ? "extra" : "orig", msgs[mid_a].id, sl[a].off,
                           msgs[sl[b].midx].src ? "extra" : "orig", msgs[sl[b].midx].id, sl[b].off,
                           msgs[cur_ci].url);
                }
                if (hm >= thresh) {
                    printf("TREFFER [F06 %s#%d len=%d] | A-B-C: %d/%d (%.1f%%) | A=%s#%d@+%d - B=%s#%d@+%d | %s\n",
                           msgs[cur_ci].src ? "extra" : "orig", msgs[cur_ci].id, msgs[cur_ci].len,
                           hm, ncols, 100.0 * hm / ncols,
                           msgs[mid_a].src ? "extra" : "orig", msgs[mid_a].id, sl[a].off,
                           msgs[sl[b].midx].src ? "extra" : "orig", msgs[sl[b].midx].id, sl[b].off,
                           msgs[cur_ci].url);
                }
                fflush(stdout);
                pthread_mutex_unlock(&out_lock);
            }
        }
    }
    return NULL;
}

int main(void) {
    load_file("data/corpus_flat.txt", 0);
    load_file("data/extra_m14_f06.txt", 1);

    sl = malloc(sizeof(Slice) * MAX_MSGS * MAX_OFF);
    int cnt_m14 = 0, cnt_f06 = 0;

    for (int i = 0; i < n_msgs; i++) {
        if (strcmp(msgs[i].net, "m14") == 0) {
            cnt_m14++;
            int mo = msgs[i].len - 100;
            if (mo > MAX_OFF) mo = MAX_OFF;
            for (int o = 0; o < mo; o++) {
                sl[n_sl++] = (Slice){ i, o, msgs[i].len - o, msgs[i].d + o };
            }
        } else if (strcmp(msgs[i].net, "f06") == 0) {
            cnt_f06++;
        }
    }

    printf("Geladen: %d M14-berichten (%d slices, offsets 0..%d) en %d F06-berichten.\n\n",
           cnt_m14, n_sl, MAX_OFF - 1, cnt_f06);

    pthread_t tids[NTHREADS];
    for (int ci = 0; ci < n_msgs; ci++) {
        if (strcmp(msgs[ci].net, "f06") != 0 || msgs[ci].len < 130) continue;
        cur_ci = ci;
        cur_span = msgs[ci].len < 180 ? msgs[ci].len : 180;
        cur_ncols = 0;
        for (int p = 30; p < cur_span; p++) {
            if ((p % 5) <= 2) cur_cols[cur_ncols++] = p;
        }
        cur_thresh = (cur_ncols * 80) / 100;
        atomic_store(&next_a, 0);

        for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, scan_worker, NULL);
        for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    }
    printf("\nKlaar.\n");
    free(sl);
    return 0;
}
