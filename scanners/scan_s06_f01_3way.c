#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>

#define MAX_MSGS 2048
#define MAX_LEN  4096
#define MAX_OFF  65
#define NGRPS    24
#define NTHREADS 10

typedef struct {
    int id;
    char net[16];
    char sched[32];
    char date[32];
    int len;
    uint8_t d[MAX_LEN];
} Msg;

typedef struct {
    int midx;
    int off;
    int32_t g[NGRPS];
} Slice;

static Msg s06_f01[MAX_MSGS];
static int n_sf = 0;

static Msg f06[MAX_MSGS];
static int n_f06 = 0;

static Slice *sl = NULL;
static int n_sl = 0;

static int cur_f = 0;
static int32_t cur_fg[NGRPS];
static _Atomic int next_a = 0;
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;

static int parse_5(const uint8_t *p) {
    return p[0]*10000 + p[1]*1000 + p[2]*100 + p[3]*10 + p[4];
}

void load_s06_f01(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return; }
    char line[65536];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    while (fgets(line, sizeof(line), f)) {
        char *cols[8];
        int nc = 0;
        char *p = line;
        while (nc < 8) {
            cols[nc++] = p;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (nc < 8) continue;
        int keep = (strstr(cols[3], "2017") || strstr(cols[3], "2018") ||
                    strstr(cols[3], "2019") || strstr(cols[3], "2020") ||
                    strstr(cols[3], "2021"));
        if (!keep) continue;

        char *dig = cols[7];
        int len = 0;
        if (n_sf >= MAX_MSGS) break;
        Msg *m = &s06_f01[n_sf];
        for (int i = 0; dig[i] && dig[i] != '\r' && dig[i] != '\n' && len < MAX_LEN; i++) {
            if (dig[i] >= '0' && dig[i] <= '9') m->d[len++] = (uint8_t)(dig[i] - '0');
        }
        if (len < 20 + NGRPS * 5 + 10) continue;
        m->id = atoi(cols[0]);
        snprintf(m->net, sizeof(m->net), "%.15s", cols[1]);
        snprintf(m->sched, sizeof(m->sched), "%.31s", cols[2]);
        snprintf(m->date, sizeof(m->date), "%.31s", cols[3]);
        m->len = len;
        n_sf++;
    }
    fclose(f);
}

void load_f06(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[65536];
    int raw_id = 0;
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        int cur_id = raw_id++;
        if (!strstr(line, "/f06/60146")) continue;
        char *dig = tab + 1;
        int len = 0;
        if (n_f06 >= MAX_MSGS) break;
        Msg *m = &f06[n_f06];
        for (int i = 0; dig[i] && dig[i] != '\r' && dig[i] != '\n' && len < MAX_LEN; i++) {
            if (dig[i] >= '0' && dig[i] <= '9') m->d[len++] = (uint8_t)(dig[i] - '0');
        }
        if (len < 20 + NGRPS * 5) continue;
        m->id = cur_id;
        snprintf(m->net, sizeof(m->net), "f06");
        snprintf(m->sched, sizeof(m->sched), "60146");
        snprintf(m->date, sizeof(m->date), "%s", path[0] == 'c' ? "orig" : "extra");
        m->len = len;
        n_f06++;
    }
    fclose(f);
}

static inline int check_band(const int32_t *ga, const int32_t *gb, const int32_t *gc, int sgn) {
    int32_t ref = (ga[0] + sgn * gb[0] - gc[0] + 200000) % 100000;
    int hits = 1;
    for (int k = 1; k < NGRPS; k++) {
        int32_t v = (ga[k] + sgn * gb[k] - gc[k] + 200000) % 100000;
        int32_t d = v - ref;
        if (d > 50000) d -= 100000;
        else if (d < -50000) d += 100000;
        if (d >= -200 && d <= 200) hits++;
        if (hits + (NGRPS - 1 - k) < 16) return 0;
    }
    return hits;
}

void *worker(void *arg) {
    (void)arg;
    while (1) {
        int a = atomic_fetch_add_explicit(&next_a, 1, memory_order_relaxed);
        if (a >= n_sl - 1) break;
        const int32_t *ga = sl[a].g;
        int ma = sl[a].midx;
        for (int b = a + 1; b < n_sl; b++) {
            if (sl[b].midx == ma) continue;
            const int32_t *gb = sl[b].g;
            int hp = check_band(ga, gb, cur_fg, +1);
            int hm = check_band(ga, gb, cur_fg, -1);
            if (hp >= 16 || hm >= 16) {
                pthread_mutex_lock(&out_lock);
                if (hp >= 16) {
                    printf("\nTREFFER [F06/60146 %s#%d] | A+B-C (carry +-200): %d/%d | %s/%s#%d(%s)@+%d + %s/%s#%d(%s)@+%d\n",
                           f06[cur_f].date, f06[cur_f].id, hp, NGRPS,
                           s06_f01[ma].net, s06_f01[ma].sched, s06_f01[ma].id, s06_f01[ma].date, sl[a].off,
                           s06_f01[sl[b].midx].net, s06_f01[sl[b].midx].sched, s06_f01[sl[b].midx].id, s06_f01[sl[b].midx].date, sl[b].off);
                }
                if (hm >= 16) {
                    printf("\nTREFFER [F06/60146 %s#%d] | A-B-C (carry +-200): %d/%d | %s/%s#%d(%s)@+%d - %s/%s#%d(%s)@+%d\n",
                           f06[cur_f].date, f06[cur_f].id, hm, NGRPS,
                           s06_f01[ma].net, s06_f01[ma].sched, s06_f01[ma].id, s06_f01[ma].date, sl[a].off,
                           s06_f01[sl[b].midx].net, s06_f01[sl[b].midx].sched, s06_f01[sl[b].midx].id, s06_f01[sl[b].midx].date, sl[b].off);
                }
                fflush(stdout);
                pthread_mutex_unlock(&out_lock);
            }
        }
    }
    return NULL;
}

int main(void) {
    load_s06_f01("data/s06_f01_metadata.tsv");
    load_f06("data/corpus_flat.txt");
    load_f06("data/extra_m14_f06.txt");

    sl = malloc(sizeof(Slice) * MAX_MSGS * MAX_OFF);
    for (int i = 0; i < n_sf; i++) {
        int mo = s06_f01[i].len - (20 + NGRPS * 5);
        if (mo > MAX_OFF) mo = MAX_OFF;
        for (int o = 0; o < mo; o++) {
            Slice *s = &sl[n_sl++];
            s->midx = i;
            s->off = o;
            for (int k = 0; k < NGRPS; k++) {
                s->g[k] = parse_5(s06_f01[i].d + 20 + o + k * 5);
            }
        }
    }
    printf("Geladen: %d S06/F01-berichten (2017-2021, %d slices) en %d F06/60146-doelen.\n",
           n_sf, n_sl, n_f06);

    pthread_t tids[NTHREADS];
    for (int fi = 0; fi < n_f06; fi++) {
        cur_f = fi;
        for (int k = 0; k < NGRPS; k++) cur_fg[k] = parse_5(f06[fi].d + 20 + k * 5);
        atomic_store(&next_a, 0);
        printf("\rScannen F06/60146 [%d/%d] (%s#%d)...   ", fi + 1, n_f06, f06[fi].date, f06[fi].id);
        fflush(stdout);
        for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, worker, NULL);
        for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    }
    printf("\nKlaar.\n");
    free(sl);
    return 0;
}
