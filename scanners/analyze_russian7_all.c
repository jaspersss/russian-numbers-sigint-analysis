#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdatomic.h>
#include <pthread.h>

#define MAX_MSGS   2048
#define MAX_LEN    4096
#define MAX_OFF    25
#define NGRPS      24
#define NTHREADS   10

typedef struct {
    int id;
    char cat[32];
    char net[16];
    char sched[48];
    char date[48];
    int len;
    uint8_t d[MAX_LEN];
} Msg;

typedef struct {
    int midx;
    int off;
    int32_t g[NGRPS];
} Slice;

static Msg msgs[MAX_MSGS];
static int n_msgs = 0;

static Slice *sl = NULL;
static int n_sl = 0;

static _Atomic int next_i = 0;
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

static void load_duplo_tsv(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); exit(1); }
    char line[65536];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    while (fgets(line, sizeof(line), f)) {
        char *cols[9];
        int nc = 0;
        char *p = line;
        while (nc < 9) {
            cols[nc++] = p;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (nc < 9 || n_msgs >= MAX_MSGS) continue;
        Msg *m = &msgs[n_msgs];
        m->id = atoi(cols[0]);
        snprintf(m->cat, sizeof(m->cat), "%.31s", cols[1]);
        snprintf(m->net, sizeof(m->net), "%.15s", cols[2]);
        snprintf(m->sched, sizeof(m->sched), "%.47s", cols[3]);
        snprintf(m->date, sizeof(m->date), "%.47s", cols[4]);
        int len = 0;
        const char *dig = cols[8];
        for (int i = 0; dig[i] && dig[i] != '\r' && dig[i] != '\n' && len < MAX_LEN; i++) {
            if (dig[i] >= '0' && dig[i] <= '9') m->d[len++] = (uint8_t)(dig[i] - '0');
        }
        if (len < 50) continue;
        m->len = len;
        n_msgs++;
    }
    fclose(f);
}

static void run_phase1_forensics(void) {
    printf("\n=== FASE 1: FORENSISCHE & STATISTISCHE ANOMALIE-AUDIT (%d berichten) ===\n", n_msgs);
    fprintf(rep, "=== FASE 1: FORENSISCHE & STATISTISCHE ANOMALIE-AUDIT (%d berichten) ===\n", n_msgs);

    int n_e07 = 0, n_m12 = 0, n_dup_cat = 0;
    int anom_chi = 0, anom_dbl = 0, anom_grp = 0;

    for (int i = 0; i < n_msgs; i++) {
        Msg *m = &msgs[i];
        if (strcmp(m->net, "E07") == 0) n_e07++;
        else if (strcmp(m->net, "M12") == 0) n_m12++;
        if (strcmp(m->cat, "duplo_or_duplicate") == 0) {
            n_dup_cat++;
            printf("  [DUPLO-LABEL] #%d %s/%s (%s, len=%d): ", m->id, m->net, m->sched, m->date, m->len);
            for (int k = 0; k < m->len && k < 60; k++) {
                if (k > 0 && (k % 5) == 0) putchar(' ');
                putchar('0' + m->d[k]);
            }
            putchar('\n');
        }

        int start = (m->len >= 60) ? 15 : 0;
        int n = m->len - start;
        if (n < 50) continue;

        int cnt[10] = {0}, same = 0;
        for (int k = start; k < m->len; k++) {
            cnt[m->d[k]]++;
            if (k > start && m->d[k] == m->d[k - 1]) same++;
        }
        double exp = (double)n / 10.0, chi2 = 0.0;
        int miss_cnt = 0;
        for (int d = 0; d < 10; d++) {
            double diff = cnt[d] - exp;
            chi2 += (diff * diff) / exp;
            if (cnt[d] == 0) miss_cnt++;
        }
        double dbl_pct = 100.0 * (double)same / (double)(n - 1);

        int n_grps = n / 5, dup_grps = 0;
        for (int g1 = 0; g1 < n_grps; g1++) {
            int32_t v1 = parse_5(m->d + start + g1 * 5);
            for (int g2 = g1 + 1; g2 < n_grps; g2++) {
                if (v1 == parse_5(m->d + start + g2 * 5)) { dup_grps++; break; }
            }
        }

        if ((n >= 100 && miss_cnt > 0) || chi2 >= 35.0) {
            anom_chi++;
            fprintf(rep, "  [CHI2/MISS] #%d %s/%s (%s) body=%d chi2=%.1f dbl=%.1f%% dist=[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]\n",
                    m->id, m->net, m->sched, m->date, n, chi2, dbl_pct,
                    cnt[0], cnt[1], cnt[2], cnt[3], cnt[4], cnt[5], cnt[6], cnt[7], cnt[8], cnt[9]);
            if (anom_chi <= 12) {
                printf("  [CHI2/MISS] #%d %s/%s (%s) body=%d chi2=%.1f dbl=%.1f%% dist=[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]\n",
                       m->id, m->net, m->sched, m->date, n, chi2, dbl_pct,
                       cnt[0], cnt[1], cnt[2], cnt[3], cnt[4], cnt[5], cnt[6], cnt[7], cnt[8], cnt[9]);
            }
        }
        if (n >= 150 && dbl_pct < 5.0) {
            anom_dbl++;
            fprintf(rep, "  [LOW-DBL]   #%d %s/%s (%s) body=%d dbl=%.2f%% chi2=%.1f\n",
                    m->id, m->net, m->sched, m->date, n, dbl_pct, chi2);
            if (anom_dbl <= 10) {
                printf("  [LOW-DBL]   #%d %s/%s (%s) body=%d dbl=%.2f%% chi2=%.1f\n",
                       m->id, m->net, m->sched, m->date, n, dbl_pct, chi2);
            }
        }
        if (n_grps >= 15 && dup_grps >= 3) {
            anom_grp++;
            fprintf(rep, "  [DUP-GRPS]  #%d %s/%s (%s) dup_grps=%d/%d\n",
                    m->id, m->net, m->sched, m->date, dup_grps, n_grps);
            if (anom_grp <= 10) {
                printf("  [DUP-GRPS]  #%d %s/%s (%s) dup_grps=%d/%d\n",
                       m->id, m->net, m->sched, m->date, dup_grps, n_grps);
            }
        }
    }
    printf("  Samenvatting Fase 1: E07=%d, M12=%d, duplo_label=%d | chi2/miss=%d, low_dbl(<5%%)=%d, dup_grps(>=3)=%d\n",
           n_e07, n_m12, n_dup_cat, anom_chi, anom_dbl, anom_grp);
    fprintf(rep, "  Samenvatting Fase 1: E07=%d, M12=%d, duplo_label=%d | chi2/miss=%d, low_dbl(<5%%)=%d, dup_grps(>=3)=%d\n\n",
            n_e07, n_m12, n_dup_cat, anom_chi, anom_dbl, anom_grp);
}

static void *worker_phase2(void *arg) {
    (void)arg;
    while (1) {
        int i = atomic_fetch_add_explicit(&next_i, 1, memory_order_relaxed);
        if (i >= n_msgs - 1) break;
        const Msg *ma = &msgs[i];
        if (ma->len < 115) continue;

        for (int j = i + 1; j < n_msgs; j++) {
            const Msg *mb = &msgs[j];
            if (mb->len < 115) continue;

            int best_same = 0, best_oa = 0, best_ob = 0, best_span = 0;
            double best_chi = 0.0;

            for (int oa = 0; oa <= 25; oa += 5) {
                for (int ob = 0; ob <= 25; ob += 5) {
                    if (oa > 0 && ob > 0) continue;
                    int span = ma->len - 15 - oa;
                    int sp_b = mb->len - 15 - ob;
                    if (sp_b < span) span = sp_b;
                    if (span > 200) span = 200;
                    if (span < 100) continue;

                    int cnt[10] = {0};
                    const uint8_t *pa = ma->d + 15 + oa;
                    const uint8_t *pb = mb->d + 15 + ob;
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

            if (best_chi >= 55.0) {
                double spct = 100.0 * (double)best_same / (double)best_span;
                const char *tag = (spct >= 85.0) ? "RETRANSMISSIE" :
                                  (spct >= 35.0) ? "BLOK-MONTAGE" : "ECHTE-DEPTH-OF-2";
                pthread_mutex_lock(&out_lock);
                fprintf(rep, "  [%s] chi2=%.1f (0=%.1f%%, span=%d) | #%d %s/%s(%s)@+%d vs #%d %s/%s(%s)@+%d\n",
                        tag, best_chi, spct, best_span,
                        ma->id, ma->net, ma->sched, ma->date, best_oa,
                        mb->id, mb->net, mb->sched, mb->date, best_ob);
                if (strcmp(tag, "ECHTE-DEPTH-OF-2") == 0 || best_chi >= 400.0) {
                    printf("  [%s] chi2=%.1f (0=%.1f%%) | #%d %s/%s(%s)@+%d vs #%d %s/%s(%s)@+%d\n",
                           tag, best_chi, spct,
                           ma->id, ma->net, ma->sched, ma->date, best_oa,
                           mb->id, mb->net, mb->sched, mb->date, best_ob);
                }
                pthread_mutex_unlock(&out_lock);
            }
        }
    }
    return NULL;
}

static inline int check_carry_band(const int32_t *ga, const int32_t *gb, const int32_t *gc, int sgn, int32_t *out_ref) {
    int32_t ref = (ga[0] + sgn * gb[0] - gc[0] + 200000) % 100000;
    int hits = 1;
    for (int k = 1; k < NGRPS; k++) {
        int32_t v = (ga[k] + sgn * gb[k] - gc[k] + 200000) % 100000;
        int32_t d = v - ref;
        if (d > 50000) d -= 100000;
        else if (d < -50000) d += 100000;
        if (d >= -200 && d <= 200) hits++;
        if (hits + (NGRPS - 1 - k) < 18) return 0;
    }
    *out_ref = ref;
    return hits;
}

static void *worker_phase3(void *arg) {
    (void)arg;
    int32_t target_g[MAX_MSGS][NGRPS];
    uint8_t valid_c[MAX_MSGS];
    for (int c = 0; c < n_msgs; c++) {
        if (msgs[c].len >= 15 + NGRPS * 5) {
            valid_c[c] = 1;
            for (int k = 0; k < NGRPS; k++) target_g[c][k] = parse_5(msgs[c].d + 15 + k * 5);
        } else {
            valid_c[c] = 0;
        }
    }

    while (1) {
        int a = atomic_fetch_add_explicit(&next_i, 1, memory_order_relaxed);
        if (a >= n_sl - 1) break;
        const int32_t *ga = sl[a].g;
        int ma = sl[a].midx;

        for (int b = a + 1; b < n_sl; b++) {
            int mb = sl[b].midx;
            if (mb == ma) continue;
            const int32_t *gb = sl[b].g;

            int32_t sum_ab[NGRPS], dif_ab[NGRPS];
            for (int k = 0; k < NGRPS; k++) {
                sum_ab[k] = (ga[k] + gb[k]) % 100000;
                dif_ab[k] = (ga[k] - gb[k] + 100000) % 100000;
            }

            for (int c = 0; c < n_msgs; c++) {
                if (!valid_c[c] || c == ma || c == mb) continue;
                const int32_t *gc = target_g[c];

                int32_t rp = (sum_ab[0] - gc[0] + 100000) % 100000;
                int32_t d1p = ((sum_ab[1] - gc[1] + 100000) % 100000) - rp;
                if (d1p > 50000) d1p -= 100000;
                else if (d1p < -50000) d1p += 100000;
                if (d1p >= -200 && d1p <= 200) {
                    int32_t ref_p = 0;
                    int hp = check_carry_band(ga, gb, gc, +1, &ref_p);
                    if (hp >= 18) {
                        pthread_mutex_lock(&out_lock);
                        printf("\n  [CARRY-3WAY A+B-C ~%05d (%d/%d)] #%d %s(%s)@+%d + #%d %s(%s)@+%d -> #%d %s(%s)\n",
                               ref_p, hp, NGRPS,
                               msgs[ma].id, msgs[ma].net, msgs[ma].date, sl[a].off,
                               msgs[mb].id, msgs[mb].net, msgs[mb].date, sl[b].off,
                               msgs[c].id, msgs[c].net, msgs[c].date);
                        fprintf(rep, "  [CARRY-3WAY A+B-C ~%05d (%d/%d)] #%d %s(%s)@+%d + #%d %s(%s)@+%d -> #%d %s(%s)\n",
                                ref_p, hp, NGRPS,
                                msgs[ma].id, msgs[ma].net, msgs[ma].date, sl[a].off,
                                msgs[mb].id, msgs[mb].net, msgs[mb].date, sl[b].off,
                                msgs[c].id, msgs[c].net, msgs[c].date);
                        fflush(stdout);
                        pthread_mutex_unlock(&out_lock);
                    }
                }

                int32_t rm = (dif_ab[0] - gc[0] + 100000) % 100000;
                int32_t d1m = ((dif_ab[1] - gc[1] + 100000) % 100000) - rm;
                if (d1m > 50000) d1m -= 100000;
                else if (d1m < -50000) d1m += 100000;
                if (d1m >= -200 && d1m <= 200) {
                    int32_t ref_m = 0;
                    int hm = check_carry_band(ga, gb, gc, -1, &ref_m);
                    if (hm >= 18) {
                        pthread_mutex_lock(&out_lock);
                        printf("\n  [CARRY-3WAY A-B-C ~%05d (%d/%d)] #%d %s(%s)@+%d - #%d %s(%s)@+%d -> #%d %s(%s)\n",
                               ref_m, hm, NGRPS,
                               msgs[ma].id, msgs[ma].net, msgs[ma].date, sl[a].off,
                               msgs[mb].id, msgs[mb].net, msgs[mb].date, sl[b].off,
                               msgs[c].id, msgs[c].net, msgs[c].date);
                        fprintf(rep, "  [CARRY-3WAY A-B-C ~%05d (%d/%d)] #%d %s(%s)@+%d - #%d %s(%s)@+%d -> #%d %s(%s)\n",
                                ref_m, hm, NGRPS,
                                msgs[ma].id, msgs[ma].net, msgs[ma].date, sl[a].off,
                                msgs[mb].id, msgs[mb].net, msgs[mb].date, sl[b].off,
                                msgs[c].id, msgs[c].net, msgs[c].date);
                        fflush(stdout);
                        pthread_mutex_unlock(&out_lock);
                    }
                }
            }
        }
    }
    return NULL;
}

int main(void) {
    double t0 = now_sec();
    rep = fopen("notes/russian7_duplo_report.txt", "w");
    if (!rep) { perror("notes/russian7_duplo_report.txt"); return 1; }

    load_duplo_tsv("data/duplo/duplo_messages.tsv");
    printf("Geladen uit data/duplo/duplo_messages.tsv: %d berichten.\n", n_msgs);

    run_phase1_forensics();

    double t2 = now_sec();
    printf("\n=== FASE 2: DEPTH-OF-2, RETRANSMISSIE & BLOK-MONTAGE (10 cores) ===\n");
    fprintf(rep, "=== FASE 2: DEPTH-OF-2, RETRANSMISSIE & BLOK-MONTAGE ===\n");
    atomic_store(&next_i, 0);
    pthread_t tids[NTHREADS];
    for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, worker_phase2, NULL);
    for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    printf("  Fase 2 klaar in %.2fs (volledige details in notes/russian7_duplo_report.txt).\n", now_sec() - t2);

    double t3 = now_sec();
    sl = malloc(sizeof(Slice) * MAX_MSGS * MAX_OFF);
    for (int i = 0; i < n_msgs; i++) {
        if (strcmp(msgs[i].date, "unknown") == 0 && strcmp(msgs[i].cat, "duplo_or_duplicate") != 0) continue;
        int mo = msgs[i].len - (15 + NGRPS * 5);
        if (mo > MAX_OFF) mo = MAX_OFF;
        for (int o = 0; o < mo; o++) {
            Slice *s = &sl[n_sl++];
            s->midx = i;
            s->off = o;
            for (int k = 0; k < NGRPS; k++) s->g[k] = parse_5(msgs[i].d + 15 + o + k * 5);
        }
    }
    printf("\n=== FASE 3: 3-WEG DECIMALE CARRY-SCAN (%d slices x %d doelen, 10 cores) ===\n", n_sl, n_msgs);
    fprintf(rep, "\n=== FASE 3: 3-WEG DECIMALE CARRY-SCAN (%d slices x %d doelen) ===\n", n_sl, n_msgs);
    atomic_store(&next_i, 0);
    for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, worker_phase3, NULL);
    for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    printf("\n  Fase 3 klaar in %.2fs.\n", now_sec() - t3);

    printf("\n=== ALLES VOLTOOID in %.2fs -> notes/russian7_duplo_report.txt ===\n", now_sec() - t0);
    fprintf(rep, "\n=== ALLES VOLTOOID in %.2fs ===\n", now_sec() - t0);
    fclose(rep);
    free(sl);
    return 0;
}
