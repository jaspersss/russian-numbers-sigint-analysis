#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>

#define MAX_MSGS 2048
#define MAX_LEN  4096
#define MAX_OFF  70
#define NGRPS    24
#define THRESH   18
#define NTHREADS 10

typedef struct {
    int id;
    int src;
    char sched[32];
    int len;
    uint8_t d[MAX_LEN];
} Msg;

typedef struct {
    int midx;
    int off;
    int32_t g[NGRPS];
} Slice;

static Msg m14[MAX_MSGS];
static int n_m14 = 0;

static Msg f06[MAX_MSGS];
static int n_f06 = 0;

static Slice *sl = NULL;
static int n_sl = 0;

static int cur_f = 0;
static int32_t cur_fg[NGRPS];
static _Atomic int next_a = 0;
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;

static inline int32_t parse_5(const uint8_t *p) {
    return p[0]*10000 + p[1]*1000 + p[2]*100 + p[3]*10 + p[4];
}

void extract_sched(const char *url, char *out, size_t out_sz) {
    const char *last = strrchr(url, '/');
    if (last && *(last + 1)) snprintf(out, out_sz, "%.31s", last + 1);
    else snprintf(out, out_sz, "unk");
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
        int cur_id = raw_id++;
        int is_m14 = (strstr(line, "/m14/") != NULL);
        int is_f06 = (strstr(line, "/f06/") != NULL);
        if (!is_m14 && !is_f06) continue;

        char *dig = tab + 1;
        uint8_t buf[MAX_LEN];
        int len = 0;
        for (int i = 0; dig[i] && dig[i] != '\r' && dig[i] != '\n' && len < MAX_LEN; i++) {
            if (dig[i] >= '0' && dig[i] <= '9') buf[len++] = (uint8_t)(dig[i] - '0');
        }
        if (len < 20 + NGRPS * 5) continue;

        if (is_m14 && n_m14 < MAX_MSGS) {
            Msg *m = &m14[n_m14++];
            m->id = cur_id;
            m->src = src_tag;
            extract_sched(line, m->sched, sizeof(m->sched));
            m->len = len;
            memcpy(m->d, buf, (size_t)len);
        } else if (is_f06 && n_f06 < MAX_MSGS) {
            Msg *m = &f06[n_f06++];
            m->id = cur_id;
            m->src = src_tag;
            extract_sched(line, m->sched, sizeof(m->sched));
            m->len = len;
            memcpy(m->d, buf, (size_t)len);
        }
    }
    fclose(f);
}

static inline int check_band(const int32_t *ga, const int32_t *gb, const int32_t *gc, int sgn, int32_t *out_ref) {
    int32_t ref = (ga[0] + sgn * gb[0] - gc[0] + 200000) % 100000;
    int hits = 1;
    for (int k = 1; k < NGRPS; k++) {
        int32_t v = (ga[k] + sgn * gb[k] - gc[k] + 200000) % 100000;
        int32_t d = v - ref;
        if (d > 50000) d -= 100000;
        else if (d < -50000) d += 100000;
        if (d >= -200 && d <= 200) hits++;
        if (hits + (NGRPS - 1 - k) < THRESH) return 0;
    }
    *out_ref = ref;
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
            int32_t ref_p = 0, ref_m = 0;
            int hp = check_band(ga, gb, cur_fg, +1, &ref_p);
            int hm = check_band(ga, gb, cur_fg, -1, &ref_m);
            if (hp >= THRESH || hm >= THRESH) {
                pthread_mutex_lock(&out_lock);
                if (hp >= THRESH) {
                    printf("\nTREFFER [F06/%s %s#%d] | A+B-C ~%05d (%d/%d) | M14 %s#%d@+%d + M14 %s#%d@+%d\n",
                           f06[cur_f].sched, f06[cur_f].src ? "extra" : "orig", f06[cur_f].id,
                           ref_p, hp, NGRPS,
                           m14[ma].src ? "extra" : "orig", m14[ma].id, sl[a].off,
                           m14[sl[b].midx].src ? "extra" : "orig", m14[sl[b].midx].id, sl[b].off);
                }
                if (hm >= THRESH) {
                    printf("\nTREFFER [F06/%s %s#%d] | A-B-C ~%05d (%d/%d) | M14 %s#%d@+%d - M14 %s#%d@+%d\n",
                           f06[cur_f].sched, f06[cur_f].src ? "extra" : "orig", f06[cur_f].id,
                           ref_m, hm, NGRPS,
                           m14[ma].src ? "extra" : "orig", m14[ma].id, sl[a].off,
                           m14[sl[b].midx].src ? "extra" : "orig", m14[sl[b].midx].id, sl[b].off);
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
    for (int i = 0; i < n_m14; i++) {
        int mo = m14[i].len - (20 + NGRPS * 5);
        if (mo > MAX_OFF) mo = MAX_OFF;
        for (int o = 0; o < mo; o++) {
            Slice *s = &sl[n_sl++];
            s->midx = i;
            s->off = o;
            for (int k = 0; k < NGRPS; k++) {
                s->g[k] = parse_5(m14[i].d + 20 + o + k * 5);
            }
        }
    }
    printf("Geladen: %d M14-berichten (%d slices, offsets 0..%d) en %d F06-doelen.\n",
           n_m14, n_sl, MAX_OFF - 1, n_f06);

    pthread_t tids[NTHREADS];
    for (int fi = 0; fi < n_f06; fi++) {
        cur_f = fi;
        for (int k = 0; k < NGRPS; k++) cur_fg[k] = parse_5(f06[fi].d + 20 + k * 5);
        atomic_store(&next_a, 0);
        printf("\rScannen F06 [%d/%d] (%s#%d / %s)...   ",
               fi + 1, n_f06, f06[fi].src ? "extra" : "orig", f06[fi].id, f06[fi].sched);
        fflush(stdout);
        for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, worker, NULL);
        for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    }
    printf("\nKlaar.\n");
    free(sl);
    return 0;
}
