#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdatomic.h>
#include <pthread.h>

#define MAX_MSGS      8192
#define MAX_LEN       4096
#define NGRPS         20
#define NTHREADS      10

typedef struct {
    int id;
    char src[16];
    char st[24];
    char meta[48];
    int len;
    int is_r6;
    uint8_t d[MAX_LEN];
    int32_t g0[NGRPS];
} Msg;

typedef struct {
    int midx;
    int off;
    int32_t g[NGRPS];
} Slice;

static Msg *msgs = NULL;
static int n_msgs = 0;

static Slice *sl3 = NULL;
static int n_sl3 = 0;

static Slice *sl4 = NULL;
static int n_sl4 = 0;

static double t_start = 0.0;
static double max_seconds = 11.0 * 3600.0;

static _Atomic int stop_flag = 0;
static _Atomic int64_t next_idx = 0;
static _Atomic int64_t total_hits = 0;
static _Atomic uint64_t checks_done = 0;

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

static int time_exceeded(void) {
    if (atomic_load_explicit(&stop_flag, memory_order_relaxed)) return 1;
    if (now_sec() - t_start >= max_seconds) {
        atomic_store_explicit(&stop_flag, 1, memory_order_relaxed);
        return 1;
    }
    return 0;
}

static int is_clean_otp(const uint8_t *d, int len) {
    if (len < 160 || len > 3500) return 0;

    int run = 1;
    for (int i = 1; i < len; i++) {
        if (d[i] == d[i - 1]) {
            if (++run >= 6) return 0;
        } else {
            run = 1;
        }
    }

    int start = 20;
    int n = len - start;
    int cnt[10] = {0}, same = 0;
    for (int k = start; k < len; k++) {
        cnt[d[k]]++;
        if (k > start && d[k] == d[k - 1]) same++;
    }
    double exp = (double)n / 10.0, chi2 = 0.0;
    for (int x = 0; x < 10; x++) {
        double diff = cnt[x] - exp;
        chi2 += (diff * diff) / exp;
    }
    double dbl_pct = 100.0 * (double)same / (double)(n - 1);
    if (dbl_pct < 4.5 || dbl_pct > 16.5 || chi2 > 32.0) return 0;

    int ng = (n < 120 ? n : 120) / 5;
    int dup_g = 0;
    for (int a = 0; a < ng; a++) {
        int32_t va = parse_5(d + start + a * 5);
        for (int b = a + 1; b < ng; b++) {
            if (va == parse_5(d + start + b * 5)) { dup_g++; break; }
        }
    }
    if (dup_g >= 2) return 0;

    return 1;
}

static int is_duplicate_msg(const uint8_t *d, int len) {
    if (len < 80) return 1;
    for (int i = 0; i < n_msgs; i++) {
        if (msgs[i].len >= 80 && memcmp(msgs[i].d + 20, d + 20, 50) == 0) return 1;
    }
    return 0;
}

static int classify_r6(const char *st) {
    if (strstr(st, "M14") || strstr(st, "F06") || strstr(st, "S06") ||
        strstr(st, "F01") || strstr(st, "E06") || strstr(st, "G06")) return 1;
    return 0;
}

static void add_msg(int id, const char *src, const char *st, const char *meta, const uint8_t *d, int len) {
    if (n_msgs >= MAX_MSGS) return;
    if (!is_clean_otp(d, len)) return;
    if (is_duplicate_msg(d, len)) return;
    Msg *m = &msgs[n_msgs++];
    m->id = id;
    snprintf(m->src, sizeof(m->src), "%.15s", src);
    snprintf(m->st, sizeof(m->st), "%.23s", st);
    snprintf(m->meta, sizeof(m->meta), "%.47s", meta);
    m->len = len;
    m->is_r6 = classify_r6(st);
    memcpy(m->d, d, (size_t)len);
    for (int k = 0; k < NGRPS; k++) m->g0[k] = parse_5(m->d + 20 + k * 5);
}

static void load_flat_file(const char *path, const char *src_tag) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[65536];
    int idx = 0;
    uint8_t buf[MAX_LEN];
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (tab) {
            *tab = '\0';
            int len = 0;
            for (char *p = tab + 1; *p && *p != '\r' && *p != '\n' && len < MAX_LEN; p++) {
                if (*p >= '0' && *p <= '9') buf[len++] = (uint8_t)(*p - '0');
            }
            add_msg(idx, src_tag, line, src_tag, buf, len);
        }
        idx++;
    }
    fclose(f);
}

static void load_duplo_tsv(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[65536];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    uint8_t buf[MAX_LEN];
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
        if (nc < 9) continue;
        int len = 0;
        for (char *c = cols[8]; *c && *c != '\r' && *c != '\n' && len < MAX_LEN; c++) {
            if (*c >= '0' && *c <= '9') buf[len++] = (uint8_t)(*c - '0');
        }
        add_msg(atoi(cols[0]), "R7_DUPLO", cols[2], cols[4], buf, len);
    }
    fclose(f);
}

static void load_no_russian_tsv(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[65536];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    uint8_t buf[MAX_LEN];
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
        if (nc < 7) continue;
        const char *st = cols[2];
        if (strcmp(st, "M14") != 0 && strcmp(st, "F06") != 0 && strcmp(st, "S06") != 0 &&
            strcmp(st, "F01") != 0 && strcmp(st, "E06") != 0 && strcmp(st, "G06") != 0 &&
            strcmp(st, "E07") != 0 && strcmp(st, "M12") != 0 && strcmp(st, "V07") != 0) {
            continue;
        }
        int len = 0;
        for (char *c = cols[6]; *c && *c != '\r' && *c != '\n' && len < MAX_LEN; c++) {
            if (*c >= '0' && *c <= '9') buf[len++] = (uint8_t)(*c - '0');
        }
        char meta[48];
        snprintf(meta, sizeof(meta), "NO#%s(%s)", cols[1], cols[4]);
        add_msg(atoi(cols[0]), "NO_ARCH", st, meta, buf, len);
    }
    fclose(f);
}

static void *worker_phase1(void *arg) {
    (void)arg;
    while (!time_exceeded()) {
        int i = (int)atomic_fetch_add_explicit(&next_idx, 1, memory_order_relaxed);
        if (i >= n_msgs - 1) break;
        const Msg *ma = &msgs[i];

        for (int j = i + 1; j < n_msgs; j++) {
            const Msg *mb = &msgs[j];
            double best_chi = 0.0;
            int best_oa = 0, best_ob = 0, best_same = 0, best_span = 0;

            for (int oa = 0; oa <= 80; oa += 1) {
                int span = ma->len - 20 - oa;
                int sp_b = mb->len - 20;
                if (sp_b < span) span = sp_b;
                if (span > 160) span = 160;
                if (span < 100) break;

                int cnt[10] = {0};
                const uint8_t *pa = ma->d + 20 + oa;
                const uint8_t *pb = mb->d + 20;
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
                    best_chi = chi2; best_oa = oa; best_ob = 0; best_same = cnt[0]; best_span = span;
                }
            }
            for (int ob = 1; ob <= 80; ob += 1) {
                int span = ma->len - 20;
                int sp_b = mb->len - 20 - ob;
                if (sp_b < span) span = sp_b;
                if (span > 160) span = 160;
                if (span < 100) break;

                int cnt[10] = {0};
                const uint8_t *pa = ma->d + 20;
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
                    best_chi = chi2; best_oa = 0; best_ob = ob; best_same = cnt[0]; best_span = span;
                }
            }

            if (best_chi >= 75.0) {
                double spct = 100.0 * (double)best_same / (double)best_span;
                const char *tag = (spct >= 80.0) ? "RETRANS" : (spct >= 35.0) ? "BLOK-MONTAGE" : "DEPTH-OF-2";
                atomic_fetch_add(&total_hits, 1);
                pthread_mutex_lock(&out_lock);
                fprintf(rep, "[F1-%s] chi2=%.1f (0=%.1f%%, span=%d) | %s#%d %s(%s)@+%d vs %s#%d %s(%s)@+%d\n",
                        tag, best_chi, spct, best_span,
                        ma->src, ma->id, ma->st, ma->meta, best_oa,
                        mb->src, mb->id, mb->st, mb->meta, best_ob);
                fflush(rep);
                if (strcmp(tag, "DEPTH-OF-2") == 0) {
                    printf("\n  [F1-DEPTH-OF-2] chi2=%.1f (0=%.1f%%) | %s#%d %s@+%d vs %s#%d %s@+%d\n",
                           best_chi, spct, ma->src, ma->id, ma->st, best_oa, mb->src, mb->id, mb->st, best_ob);
                }
                pthread_mutex_unlock(&out_lock);
            }
        }
        atomic_fetch_add_explicit(&checks_done, (uint64_t)(n_msgs - 1 - i) * 161ULL, memory_order_relaxed);
    }
    return NULL;
}

static inline int check_carry3(const int32_t *ga, const int32_t *gb, const int32_t *gc, int sgn, int32_t *out_ref) {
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
    *out_ref = ref;
    return hits;
}

static void *worker_phase2(void *arg) {
    (void)arg;
    while (!time_exceeded()) {
        int a = (int)atomic_fetch_add_explicit(&next_idx, 1, memory_order_relaxed);
        if (a >= n_sl3 - 1) break;
        const int32_t *ga = sl3[a].g;
        int ma = sl3[a].midx;
        uint64_t local_chk = 0;

        for (int b = a + 1; b < n_sl3; b++) {
            int mb = sl3[b].midx;
            if (mb == ma) continue;
            const int32_t *gb = sl3[b].g;

            int32_t s0 = (ga[0] + gb[0]) % 100000;
            int32_t s1 = (ga[1] + gb[1]) % 100000;
            int32_t d0 = (ga[0] - gb[0] + 100000) % 100000;
            int32_t d1 = (ga[1] - gb[1] + 100000) % 100000;

            for (int c = 0; c < n_msgs; c++) {
                if (c == ma || c == mb) continue;
                const int32_t *gc = msgs[c].g0;

                int32_t rp = (s0 - gc[0] + 100000) % 100000;
                int32_t dp = ((s1 - gc[1] + 100000) % 100000) - rp;
                if (dp > 50000) dp -= 100000;
                else if (dp < -50000) dp += 100000;
                if (dp >= -200 && dp <= 200) {
                    int32_t ref_p = 0;
                    int hp = check_carry3(ga, gb, gc, +1, &ref_p);
                    if (hp >= 16) {
                        atomic_fetch_add(&total_hits, 1);
                        pthread_mutex_lock(&out_lock);
                        printf("\n  [F2-CARRY3 A+B-C ~%05d (%d/%d)] %s#%d %s@+%d + %s#%d %s@+%d -> %s#%d %s\n",
                               ref_p, hp, NGRPS,
                               msgs[ma].src, msgs[ma].id, msgs[ma].st, sl3[a].off,
                               msgs[mb].src, msgs[mb].id, msgs[mb].st, sl3[b].off,
                               msgs[c].src, msgs[c].id, msgs[c].st);
                        fprintf(rep, "[F2-CARRY3 A+B-C ~%05d (%d/%d)] %s#%d %s(%s)@+%d + %s#%d %s(%s)@+%d -> %s#%d %s(%s)\n",
                                ref_p, hp, NGRPS,
                                msgs[ma].src, msgs[ma].id, msgs[ma].st, msgs[ma].meta, sl3[a].off,
                                msgs[mb].src, msgs[mb].id, msgs[mb].st, msgs[mb].meta, sl3[b].off,
                                msgs[c].src, msgs[c].id, msgs[c].st, msgs[c].meta);
                        fflush(rep);
                        pthread_mutex_unlock(&out_lock);
                    }
                }

                int32_t rm = (d0 - gc[0] + 100000) % 100000;
                int32_t dm = ((d1 - gc[1] + 100000) % 100000) - rm;
                if (dm > 50000) dm -= 100000;
                else if (dm < -50000) dm += 100000;
                if (dm >= -200 && dm <= 200) {
                    int32_t ref_m = 0;
                    int hm = check_carry3(ga, gb, gc, -1, &ref_m);
                    if (hm >= 16) {
                        atomic_fetch_add(&total_hits, 1);
                        pthread_mutex_lock(&out_lock);
                        printf("\n  [F2-CARRY3 A-B-C ~%05d (%d/%d)] %s#%d %s@+%d - %s#%d %s@+%d -> %s#%d %s\n",
                               ref_m, hm, NGRPS,
                               msgs[ma].src, msgs[ma].id, msgs[ma].st, sl3[a].off,
                               msgs[mb].src, msgs[mb].id, msgs[mb].st, sl3[b].off,
                               msgs[c].src, msgs[c].id, msgs[c].st);
                        fprintf(rep, "[F2-CARRY3 A-B-C ~%05d (%d/%d)] %s#%d %s(%s)@+%d - %s#%d %s(%s)@+%d -> %s#%d %s(%s)\n",
                                ref_m, hm, NGRPS,
                                msgs[ma].src, msgs[ma].id, msgs[ma].st, msgs[ma].meta, sl3[a].off,
                                msgs[mb].src, msgs[mb].id, msgs[mb].st, msgs[mb].meta, sl3[b].off,
                                msgs[c].src, msgs[c].id, msgs[c].st, msgs[c].meta);
                        fflush(rep);
                        pthread_mutex_unlock(&out_lock);
                    }
                }
            }
            local_chk += (uint64_t)n_msgs * 2ULL;
            if ((b & 63) == 0 && time_exceeded()) break;
        }
        atomic_fetch_add_explicit(&checks_done, local_chk, memory_order_relaxed);
    }
    return NULL;
}

static void *worker_phase3(void *arg) {
    (void)arg;
    while (!time_exceeded()) {
        int a = (int)atomic_fetch_add_explicit(&next_idx, 1, memory_order_relaxed);
        if (a >= n_sl4 - 2) break;
        const int32_t *ga = sl4[a].g;
        int ma = sl4[a].midx;
        uint64_t local_chk = 0;

        for (int b = a + 1; b < n_sl4 - 1 && !time_exceeded(); b++) {
            int mb = sl4[b].midx;
            if (mb == ma) continue;
            const int32_t *gb = sl4[b].g;
            int32_t ab0 = (ga[0] + gb[0]) % 100000;
            int32_t ab1 = (ga[1] + gb[1]) % 100000;

            for (int c = b + 1; c < n_sl4; c++) {
                int mc = sl4[c].midx;
                if (mc == ma || mc == mb) continue;
                const int32_t *gc = sl4[c].g;

                int32_t p0 = (ab0 + gc[0]) % 100000;
                int32_t p1 = (ab1 + gc[1]) % 100000;
                int32_t m0 = (ab0 - gc[0] + 100000) % 100000;
                int32_t m1 = (ab1 - gc[1] + 100000) % 100000;

                for (int d = 0; d < n_msgs; d++) {
                    if (d == ma || d == mb || d == mc) continue;
                    const int32_t *gd = msgs[d].g0;

                    int32_t rp = (p0 - gd[0] + 100000) % 100000;
                    int32_t dp = ((p1 - gd[1] + 100000) % 100000) - rp;
                    if (dp > 50000) dp -= 100000;
                    else if (dp < -50000) dp += 100000;
                    if (dp >= -250 && dp <= 250) {
                        int ok = 2;
                        for (int k = 2; k < NGRPS; k++) {
                            int32_t v = (ga[k] + gb[k] + gc[k] - gd[k] + 300000) % 100000;
                            int32_t df = v - rp;
                            if (df > 50000) df -= 100000;
                            else if (df < -50000) df += 100000;
                            if (df >= -250 && df <= 250) ok++;
                            if (ok + (NGRPS - 1 - k) < 16) break;
                        }
                        if (ok >= 16) {
                            atomic_fetch_add(&total_hits, 1);
                            pthread_mutex_lock(&out_lock);
                            printf("\n  [F3-CARRY4 A+B+C-D ~%05d (%d/%d)] %s#%d + %s#%d + %s#%d -> %s#%d\n",
                                   rp, ok, NGRPS, msgs[ma].st, msgs[ma].id, msgs[mb].st, msgs[mb].id,
                                   msgs[mc].st, msgs[mc].id, msgs[d].st, msgs[d].id);
                            fprintf(rep, "[F3-CARRY4 A+B+C-D ~%05d (%d/%d)] %s#%d(%s)@+%d + %s#%d(%s)@+%d + %s#%d(%s)@+%d -> %s#%d(%s)\n",
                                    rp, ok, NGRPS,
                                    msgs[ma].src, msgs[ma].id, msgs[ma].st, sl4[a].off,
                                    msgs[mb].src, msgs[mb].id, msgs[mb].st, sl4[b].off,
                                    msgs[mc].src, msgs[mc].id, msgs[mc].st, sl4[c].off,
                                    msgs[d].src, msgs[d].id, msgs[d].st);
                            fflush(rep);
                            pthread_mutex_unlock(&out_lock);
                        }
                    }

                    int32_t rm = (m0 - gd[0] + 100000) % 100000;
                    int32_t dm = ((m1 - gd[1] + 100000) % 100000) - rm;
                    if (dm > 50000) dm -= 100000;
                    else if (dm < -50000) dm += 100000;
                    if (dm >= -250 && dm <= 250) {
                        int ok = 2;
                        for (int k = 2; k < NGRPS; k++) {
                            int32_t v = (ga[k] + gb[k] - gc[k] - gd[k] + 300000) % 100000;
                            int32_t df = v - rm;
                            if (df > 50000) df -= 100000;
                            else if (df < -50000) df += 100000;
                            if (df >= -250 && df <= 250) ok++;
                            if (ok + (NGRPS - 1 - k) < 16) break;
                        }
                        if (ok >= 16) {
                            atomic_fetch_add(&total_hits, 1);
                            pthread_mutex_lock(&out_lock);
                            printf("\n  [F3-CARRY4 A+B-C-D ~%05d (%d/%d)] %s#%d + %s#%d - %s#%d -> %s#%d\n",
                                   rm, ok, NGRPS, msgs[ma].st, msgs[ma].id, msgs[mb].st, msgs[mb].id,
                                   msgs[mc].st, msgs[mc].id, msgs[d].st, msgs[d].id);
                            fprintf(rep, "[F3-CARRY4 A+B-C-D ~%05d (%d/%d)] %s#%d(%s)@+%d + %s#%d(%s)@+%d - %s#%d(%s)@+%d -> %s#%d(%s)\n",
                                    rm, ok, NGRPS,
                                    msgs[ma].src, msgs[ma].id, msgs[ma].st, sl4[a].off,
                                    msgs[mb].src, msgs[mb].id, msgs[mb].st, sl4[b].off,
                                    msgs[mc].src, msgs[mc].id, msgs[mc].st, sl4[c].off,
                                    msgs[d].src, msgs[d].id, msgs[d].st);
                            fflush(rep);
                            pthread_mutex_unlock(&out_lock);
                        }
                    }
                }
                local_chk += (uint64_t)n_msgs * 2ULL;
            }
        }
        atomic_fetch_add_explicit(&checks_done, local_chk, memory_order_relaxed);
    }
    return NULL;
}

static void run_pool(const char *label, void *(*fn)(void *), int64_t total_items) {
    atomic_store(&next_idx, 0);
    atomic_store(&checks_done, 0);
    double tp = now_sec();
    pthread_t tids[NTHREADS];
    for (int t = 0; t < NTHREADS; t++) pthread_create(&tids[t], NULL, fn, NULL);

    while (1) {
        struct timespec req = {5, 0};
        nanosleep(&req, NULL);
        int64_t cur = atomic_load(&next_idx);
        double el = now_sec() - t_start;
        double rem = max_seconds - el;
        if (rem < 0) rem = 0;
        double pct = (total_items > 0) ? (100.0 * (double)(cur > total_items ? total_items : cur) / (double)total_items) : 100.0;
        uint64_t chk = atomic_load(&checks_done);
        printf("\r  [%s] %.1f%% | %.2f mld checks | hits=%lld | verlopen=%.1f min | max_rest=%.1f min   ",
               label, pct, (double)chk / 1e9, (long long)atomic_load(&total_hits), el / 60.0, rem / 60.0);
        fflush(stdout);
        if (cur >= total_items || time_exceeded()) break;
    }

    for (int t = 0; t < NTHREADS; t++) pthread_join(tids[t], NULL);
    printf("\n  [%s] afgerond in %.1f sec (%.2f mld checks).\n",
           label, now_sec() - tp, (double)atomic_load(&checks_done) / 1e9);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 2) {
        double hrs = atof(argv[1]);
        if (hrs >= 0.1 && hrs <= 24.0) max_seconds = hrs * 3600.0;
    }
    t_start = now_sec();

    msgs = calloc(MAX_MSGS, sizeof(Msg));
    if (!msgs) { perror("calloc"); return 1; }

    rep = fopen("notes/overnight_deep_report.txt", "w");
    if (!rep) { perror("notes/overnight_deep_report.txt"); return 1; }

    printf("=== OVERNIGHT DEEP FILLET (10 cores, tijdslimiet: %.1f uur) ===\n", max_seconds / 3600.0);
    load_flat_file("data/corpus_flat.txt", "PRIYOM_BASE");
    load_flat_file("data/extra_m14_f06.txt", "PRIYOM_M14F06");
    load_flat_file("data/extra_s06_f01.txt", "PRIYOM_S06F01");
    load_duplo_tsv("data/duplo/duplo_messages.tsv");
    load_no_russian_tsv("data/no_archive/no_russian_ciphers.tsv");

    int n_r6 = 0, n_r7 = 0;
    for (int i = 0; i < n_msgs; i++) {
        if (msgs[i].is_r6) n_r6++; else n_r7++;
    }
    printf("Geladen & ontdubbelde schone OTP-berichten: %d totaal (Russian 6: %d | Russian 7: %d)\n",
           n_msgs, n_r6, n_r7);
    fprintf(rep, "=== OVERNIGHT DEEP FILLET (tijdslimiet %.1f uur) ===\nBerichten: %d (R6=%d, R7=%d)\n\n",
            max_seconds / 3600.0, n_msgs, n_r6, n_r7);
    fflush(rep);

    printf("\n=== FASE 1: SLIDING-WINDOW DEPTH-OF-2 (offsets 0..80, stap 1) ===\n");
    run_pool("FASE 1", worker_phase1, n_msgs - 1);

    if (!time_exceeded()) {
        sl3 = malloc(sizeof(Slice) * (size_t)n_msgs * 25);
        for (int i = 0; i < n_msgs; i++) {
            if (!msgs[i].is_r6) continue;
            int mo = msgs[i].len - (20 + NGRPS * 5);
            if (mo > 25) mo = 25;
            for (int o = 0; o < mo; o++) {
                Slice *s = &sl3[n_sl3++];
                s->midx = i; s->off = o;
                for (int k = 0; k < NGRPS; k++) s->g[k] = parse_5(msgs[i].d + 20 + o + k * 5);
            }
        }
        printf("\n=== FASE 2: DIEPE 3-WEG CARRY-SCAN (%d R6-slices x %d doelen) ===\n", n_sl3, n_msgs);
        run_pool("FASE 2", worker_phase2, n_sl3 - 1);
    }

    if (!time_exceeded()) {
        sl4 = malloc(sizeof(Slice) * (size_t)n_msgs * 4);
        for (int i = 0; i < n_msgs; i++) {
            if (!msgs[i].is_r6) continue;
            for (int o = 0; o <= 15; o += 5) {
                if (msgs[i].len < 20 + o + NGRPS * 5) continue;
                Slice *s = &sl4[n_sl4++];
                s->midx = i; s->off = o;
                for (int k = 0; k < NGRPS; k++) s->g[k] = parse_5(msgs[i].d + 20 + o + k * 5);
            }
        }
        printf("\n=== FASE 3: DIEPE 4-WEG CARRY-SCAN (%d R6-slices x %d doelen, tot tijdslimiet) ===\n", n_sl4, n_msgs);
        run_pool("FASE 3", worker_phase3, n_sl4 - 2);
    }

    printf("\n=== NACHT-SCAN VOLTOOID in %.2f uur | Totaal hits: %lld -> notes/overnight_deep_report.txt ===\n",
           (now_sec() - t_start) / 3600.0, (long long)atomic_load(&total_hits));
    fprintf(rep, "\n=== VOLTOOID in %.2f uur | Totaal hits: %lld ===\n",
            (now_sec() - t_start) / 3600.0, (long long)atomic_load(&total_hits));
    fclose(rep);
    free(sl3);
    free(sl4);
    free(msgs);
    return 0;
}
