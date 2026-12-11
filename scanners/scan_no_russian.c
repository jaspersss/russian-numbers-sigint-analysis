#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdatomic.h>
#include <pthread.h>

#define MAX_MSGS   25000
#define MAX_ANCHOR 16
#define MAX_LEN    4096
#define NGRPS      20
#define NTHREADS   10

typedef struct {
    int id;
    int issue;
    char st[24];
    char net[32];
    char date[32];
    int in_priyom;
    int len;
    uint8_t d[MAX_LEN];
} Msg;

typedef struct {
    int a, b, oa, ob;
    int32_t ga[NGRPS];
    int32_t gb[NGRPS];
} AncPair;

static Msg *msgs = NULL;
static int n_msgs = 0;

static Msg anchors[MAX_ANCHOR];
static int n_anchors = 0;

static AncPair *apairs = NULL;
static int n_apairs = 0;

static int *clean_idx = NULL;
static int n_clean = 0;

static _Atomic int next_i = 0;
static _Atomic int p2_hits = 0;
static pthread_mutex_t out_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *rep = NULL;

static inline int32_t parse_5(const uint8_t *p) {
    return p[0]*10000 + p[1]*1000 + p[2]*100 + p[3]*10 + p[4];
}

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int has_too_many_repeats(const uint8_t *d, int len) {
    int run = 1, max_run = 1;
    for (int i = 1; i < len; i++) {
        if (d[i] == d[i-1]) {
            run++;
            if (run > max_run) max_run = run;
        } else {
            run = 1;
        }
    }
    return max_run >= 8;
}

static void load_anchors(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return; }
    int want[] = {780, 811, 821, 838, 875, 878};
    int n_want = 6;
    char line[65536];
    int idx = 0;
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (tab) {
            for (int w = 0; w < n_want; w++) {
                if (idx == want[w] && n_anchors < MAX_ANCHOR) {
                    Msg *m = &anchors[n_anchors++];
                    m->id = idx;
                    snprintf(m->st, sizeof(m->st), "PRIYOM#%d", idx);
                    int len = 0;
                    for (char *p = tab + 1; *p && *p != '\r' && *p != '\n' && len < MAX_LEN; p++) {
                        if (*p >= '0' && *p <= '9') m->d[len++] = (uint8_t)(*p - '0');
                    }
                    m->len = len;
                }
            }
        }
        idx++;
    }
    fclose(f);
}

static void load_no_russian(const char *path) {
    msgs = calloc(MAX_MSGS, sizeof(Msg));
    if (!msgs) { perror("calloc"); exit(1); }
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); exit(1); }
    char line[65536];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    while (fgets(line, sizeof(line), f)) {
        char *cols[7];
        int nc = 0;
        char *p = line;
        while (nc < 7) {
            cols[nc++] = p;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (nc < 7 || n_msgs >= MAX_MSGS) continue;
        Msg *m = &msgs[n_msgs];
        m->id = atoi(cols[0]);
        m->issue = atoi(cols[1]);
        snprintf(m->st, sizeof(m->st), "%.23s", cols[2]);
        snprintf(m->net, sizeof(m->net), "%.31s", cols[3]);
        snprintf(m->date, sizeof(m->date), "%.31s", cols[4]);
        m->in_priyom = atoi(cols[5]);
        int len = 0;
        for (char *c = cols[6]; *c && *c != '\r' && *c != '\n' && len < MAX_LEN; c++) {
            if (*c >= '0' && *c <= '9') m->d[len++] = (uint8_t)(*c - '0');
        }
        if (len < 60 || len > 3500) continue;
        m->len = len;
        n_msgs++;
    }
    fclose(f);
}

static void run_phase1(void) {
    printf("\n=== FASE 1: FORENSISCHE & STATISTISCHE AUDIT (%d berichten) ===\n", n_msgs);
    fprintf(rep, "=== FASE 1: FORENSISCHE & STATISTISCHE AUDIT (%d berichten) ===\n", n_msgs);
    int n_miss = 0, n_dbl = 0, n_tbl = 0;

    for (int i = 0; i < n_msgs; i++) {
        Msg *m = &msgs[i];
        if (has_too_many_repeats(m->d, m->len)) { n_tbl++; continue; }
        int start = 20;
        int n = m->len - start;
        if (n < 80) continue;

        int cnt[10] = {0}, same = 0;
        for (int k = start; k < m->len; k++) {
            cnt[m->d[k]]++;
            if (k > start && m->d[k] == m->d[k - 1]) same++;
        }
        double exp = (double)n / 10.0, chi2 = 0.0;
        int miss = 0;
        for (int d = 0; d < 10; d++) {
            double diff = cnt[d] - exp;
            chi2 += (diff * diff) / exp;
            if (cnt[d] == 0) miss++;
        }
        double dbl_pct = 100.0 * (double)same / (double)(n - 1);

        if (n >= 120 && miss > 0 && chi2 >= 35.0) {
            n_miss++;
            fprintf(rep, "  [MISS-DIGIT] id=%d N&O#%d %s(%s) body=%d chi2=%.1f dbl=%.1f%% dist=[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]\n",
                    m->id, m->issue, m->st, m->date, n, chi2, dbl_pct,
                    cnt[0], cnt[1], cnt[2], cnt[3], cnt[4], cnt[5], cnt[6], cnt[7], cnt[8], cnt[9]);
            if (n_miss <= 12) {
                printf("  [MISS-DIGIT] id=%d N&O#%d %s(%s) body=%d chi2=%.1f dbl=%.1f%% dist=[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]\n",
                       m->id, m->issue, m->st, m->date, n, chi2, dbl_pct,
                       cnt[0], cnt[1], cnt[2], cnt[3], cnt[4], cnt[5], cnt[6], cnt[7], cnt[8], cnt[9]);
            }
        }
        if (n >= 150 && dbl_pct < 3.0) {
            n_dbl++;
            fprintf(rep, "  [GAMBLER-FAKE] id=%d N&O#%d %s(%s) body=%d dbl=%.2f%% chi2=%.1f\n",
                    m->id, m->issue, m->st, m->date, n, dbl_pct, chi2);
            if (n_dbl <= 12) {
                printf("  [GAMBLER-FAKE] id=%d N&O#%d %s(%s) body=%d dbl=%.2f%% chi2=%.1f\n",
                       m->id, m->issue, m->st, m->date, n, dbl_pct, chi2);
            }
        }
    }
    printf("  Samenvatting Fase 1: schone berichten=%d (gefilterde tabellen=%d) | missing_digit=%d, gambler_fake(dbl<3%%)=%d\n",
           n_msgs - n_tbl, n_tbl, n_miss, n_dbl);
    fprintf(rep, "  Samenvatting Fase 1: schone berichten=%d (gefilterde tabellen=%d) | missing_digit=%d, gambler_fake(dbl<3%%)=%d\n\n",
            n_msgs - n_tbl, n_tbl, n_miss, n_dbl);
}

static void *worker_phase2(void *arg) {
    (void)arg;
    while (1) {
        int ci = atomic_fetch_add_explicit(&next_i, 1, memory_order_relaxed);
        if (ci >= n_clean) break;
        const Msg *m = &msgs[clean_idx[ci]];
        if (m->in_priyom == 1) continue;

        // 2a: Paarsgewijs tegen de 6 Priyom-ankers
        for (int a = 0; a < n_anchors; a++) {
            const Msg *anc = &anchors[a];
            for (int oa = 0; oa <= 40; oa += 5) {
                for (int om = 0; om <= 40; om += 5) {
                    if (oa > 0 && om > 0) continue;
                    int span = anc->len - 20 - oa;
                    int sp_m = m->len - 20 - om;
                    if (sp_m < span) span = sp_m;
                    if (span > 200) span = 200;
                    if (span < 100) continue;

                    int cnt[10] = {0};
                    for (int k = 0; k < span; k++) {
                        int d = anc->d[20 + oa + k] - m->d[20 + om + k];
                        if (d < 0) d += 10;
                        cnt[d]++;
                    }
                    double exp = (double)span / 10.0, chi2 = 0.0;
                    for (int d = 0; d < 10; d++) {
                        double diff = cnt[d] - exp;
                        chi2 += (diff * diff) / exp;
                    }
                    if (chi2 >= 55.0) {
                        atomic_fetch_add(&p2_hits, 1);
                        pthread_mutex_lock(&out_lock);
                        printf("  [ANKER-PAIR] %s@+%d vs id=%d N&O#%d %s(%s)@+%d | chi2=%.1f (0=%.1f%%)\n",
                               anc->st, oa, m->id, m->issue, m->st, m->date, om, chi2, 100.0*cnt[0]/span);
                        fprintf(rep, "  [ANKER-PAIR] %s@+%d vs id=%d N&O#%d %s(%s)@+%d | chi2=%.1f (0=%.1f%%)\n",
                                anc->st, oa, m->id, m->issue, m->st, m->date, om, chi2, 100.0*cnt[0]/span);
                        pthread_mutex_unlock(&out_lock);
                    }
                }
            }
        }

        // 2b: 3-weg carry tegen alle vooraf berekende anker-paren
        for (int om = 0; om <= 25; om += 5) {
            if (m->len < 20 + om + NGRPS * 5) continue;
            int32_t gm[NGRPS];
            for (int k = 0; k < NGRPS; k++) gm[k] = parse_5(m->d + 20 + om + k * 5);

            for (int p = 0; p < n_apairs; p++) {
                const AncPair *ap = &apairs[p];
                for (int sgn = -1; sgn <= 1; sgn += 2) {
                    int32_t ref = (ap->ga[0] + sgn * ap->gb[0] - gm[0] + 200000) % 100000;
                    int ok = 1;
                    for (int k = 1; k < NGRPS; k++) {
                        int32_t v = (ap->ga[k] + sgn * ap->gb[k] - gm[k] + 200000) % 100000;
                        int32_t d = v - ref;
                        if (d > 50000) d -= 100000;
                        else if (d < -50000) d += 100000;
                        if (d >= -200 && d <= 200) ok++;
                        if (ok + (NGRPS - 1 - k) < 16) break;
                    }
                    if (ok >= 16) {
                        atomic_fetch_add(&p2_hits, 1);
                        pthread_mutex_lock(&out_lock);
                        printf("  [ANKER-CARRY ~%05d (%d/%d)] %s@+%d %c %s@+%d -> id=%d N&O#%d %s(%s)@+%d\n",
                               ref, ok, NGRPS, anchors[ap->a].st, ap->oa, (sgn > 0 ? '+' : '-'),
                               anchors[ap->b].st, ap->ob, m->id, m->issue, m->st, m->date, om);
                        fprintf(rep, "  [ANKER-CARRY ~%05d (%d/%d)] %s@+%d %c %s@+%d -> id=%d N&O#%d %s(%s)@+%d\n",
                                ref, ok, NGRPS, anchors[ap->a].st, ap->oa, (sgn > 0 ? '+' : '-'),
                                anchors[ap->b].st, ap->ob, m->id, m->issue, m->st, m->date, om);
                        pthread_mutex_unlock(&out_lock);
                    }
                }
            }
        }
    }
    return NULL;
}

static void *worker_phase3(void *arg) {
    (void)arg;
    while (1) {
        int ci = atomic_fetch_add_explicit(&next_i, 1, memory_order_relaxed);
        if (ci >= n_clean - 1) break;
        const Msg *ma = &msgs[clean_idx[ci]];

        for (int cj = ci + 1; cj < n_clean; cj++) {
            const Msg *mb = &msgs[clean_idx[cj]];
            int best_same = 0, best_oa = 0, best_ob = 0, best_span = 0;
            double best_chi = 0.0;

            for (int oa = 0; oa <= 20; oa += 5) {
                for (int ob = 0; ob <= 20; ob += 5) {
                    if (oa > 0 && ob > 0) continue;
                    int span = ma->len - 20 - oa;
                    int sp_b = mb->len - 20 - ob;
                    if (sp_b < span) span = sp_b;
                    if (span > 200) span = 200;
                    if (span < 100) continue;

                    int cnt[10] = {0};
                    const uint8_t *pa = ma->d + 20 + oa;
                    const uint8_t *pb = mb->d + 20 + ob;
                    for (int k = 0; k < span; k++) {
                        int d = pa[k] - pb[k];
                        if (d < 0) d += 10;
                        cnt[d]++;
                    }
                    double exp = (double)span / 10.0, chi2 = 0.0;
                    for (int d = 0; d < 10; d++) {
                        double diff = cnt[d] - exp;
                        chi2 += (diff * diff) / exp;
                    }
                    if (chi2 > best_chi) {
                        best_chi = chi2; best_same = cnt[0];
                        best_oa = oa; best_ob = ob; best_span = span;
                    }
                }
            }

            if (best_chi >= 65.0) {
                double spct = 100.0 * (double)best_same / (double)best_span;
                const char *tag = (spct >= 85.0) ? "RETRANSMISSIE" :
                                  (spct >= 35.0) ? "BLOK-MONTAGE" : "ECHTE-DEPTH-OF-2";
                pthread_mutex_lock(&out_lock);
                fprintf(rep, "  [%s] chi2=%.1f (0=%.1f%%, span=%d) | id=%d N&O#%d %s(%s)@+%d vs id=%d N&O#%d %s(%s)@+%d\n",
                        tag, best_chi, spct, best_span,
                        ma->id, ma->issue, ma->st, ma->date, best_oa,
                        mb->id, mb->issue, mb->st, mb->date, best_ob);
                if (strcmp(tag, "ECHTE-DEPTH-OF-2") == 0 ||
                    (strcmp(tag, "RETRANSMISSIE") == 0 && strcmp(ma->st, mb->st) != 0)) {
                    printf("  [%s] chi2=%.1f (0=%.1f%%) | id=%d N&O#%d %s(%s)@+%d vs id=%d N&O#%d %s(%s)@+%d\n",
                           tag, best_chi, spct,
                           ma->id, ma->issue, ma->st, ma->date, best_oa,
                           mb->id, mb->issue, mb->st, mb->date, best_ob);
                }
                pthread_mutex_unlock(&out_lock);
            }
        }
    }
    return NULL;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    double t0 = now_sec();
    rep = fopen("notes/no_russian_report.txt", "w");
    if (!rep) { perror("notes/no_russian_report.txt"); return 1; }

    load_anchors("data/corpus_flat.txt");
    load_no_russian("data/no_archive/no_russian_ciphers.tsv");
    printf("Geladen: %d N&O Russische berichten + %d Priyom-ankers.\n", n_msgs, n_anchors);

    run_phase1();

    clean_idx = malloc(sizeof(int) * n_msgs);
    for (int i = 0; i < n_msgs; i++) {
        if (msgs[i].len >= 120 && !has_too_many_repeats(msgs[i].d, msgs[i].len)) {
            clean_idx[n_clean++] = i;
        }
    }

    // Bouw anker-paren tabel (stap 5 voor hoge snelheid, plus exacte bekende offsets 0,5,25,42,61)
    apairs = malloc(sizeof(AncPair) * 20000);
    int offs[] = {0, 5, 10, 15, 20, 25, 30, 35, 40, 42, 45, 50, 55, 60, 61, 65};
    int n_offs = 16;
    for (int a = 0; a < n_anchors; a++) {
        for (int b = a + 1; b < n_anchors; b++) {
            for (int ia = 0; ia < n_offs; ia++) {
                int oa = offs[ia];
                if (anchors[a].len < 20 + oa + NGRPS * 5) continue;
                for (int ib = 0; ib < n_offs; ib++) {
                    int ob = offs[ib];
                    if (anchors[b].len < 20 + ob + NGRPS * 5) continue;
                    AncPair *ap = &apairs[n_apairs++];
                    ap->a = a; ap->b = b; ap->oa = oa; ap->ob = ob;
                    for (int k = 0; k < NGRPS; k++) {
                        ap->ga[k] = parse_5(anchors[a].d + 20 + oa + k * 5);
                        ap->gb[k] = parse_5(anchors[b].d + 20 + ob + k * 5);
                    }
                }
            }
        }
    }

    double t2 = now_sec();
    printf("\n=== FASE 2: ANKER-JACHT ROND F06/60146 & M14/952 (%d anker-paren x %d berichten, 10 cores) ===\n", n_apairs, n_clean);
    fprintf(rep, "=== FASE 2: ANKER-JACHT ROND F06/60146 & M14/952 ===\n");
    atomic_store(&next_i, 0);
    pthread_t tids[NTHREADS];
    for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, worker_phase2, NULL);
    for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    printf("  Fase 2 klaar in %.2fs: %d nieuwe anker-treffers.\n", now_sec() - t2, atomic_load(&p2_hits));
    fprintf(rep, "  Samenvatting Fase 2: %d nieuwe anker-treffers.\n\n", atomic_load(&p2_hits));

    double t3 = now_sec();
    printf("\n=== FASE 3: PAARSGEWIJZE DEPTH-OF-2 & CROSS-STATION SCAN (%d schone berichten, 10 cores) ===\n", n_clean);
    fprintf(rep, "=== FASE 3: PAARSGEWIJZE DEPTH-OF-2 & CROSS-STATION SCAN (%d schone berichten) ===\n", n_clean);
    atomic_store(&next_i, 0);
    for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, worker_phase3, NULL);
    for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    printf("  Fase 3 klaar in %.2fs (alle details in notes/no_russian_report.txt).\n", now_sec() - t3);

    printf("\n=== ALLES VOLTOOID in %.2fs -> notes/no_russian_report.txt ===\n", now_sec() - t0);
    fprintf(rep, "\n=== ALLES VOLTOOID in %.2fs ===\n", now_sec() - t0);
    fclose(rep);
    free(apairs);
    free(clean_idx);
    free(msgs);
    return 0;
}
