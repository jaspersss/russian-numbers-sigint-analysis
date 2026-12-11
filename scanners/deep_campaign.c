#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <arm_neon.h>

#define MAX_LEN         4096
#define BLOCK_W         30
#define MAX_OFF_PAIR    120
#define WIN_QUAD        64
#define MAX_OFF_QUAD    1
#define QUAD_SUMSQ_MIN  925
#define CHI2_FULL_MIN   78.0

typedef struct {
    int id;
    int orig_id;
    int len;
    uint8_t *digits;
    char net[32];
} Message;

static Message *msgs = NULL;
static int num_msgs = 0;

static volatile sig_atomic_t stop_req = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static int stage = 1;
static int next_i = 0;
static _Atomic uint64_t stage_done = 0;
static _Atomic uint64_t total_ops = 0;
static _Atomic uint64_t total_hits = 0;
static uint64_t stage_total = 0;
static FILE *hits_fp = NULL;

void on_sigint(int s) { (void)s; stop_req = 1; }

void extract_net(const char *url, char *out) {
    const char *p = strstr(url, "number-stations/");
    if (!p) { strcpy(out, "unk"); return; }
    p += 16;
    const char *slash = strchr(p, '/');
    if (!slash) { strcpy(out, "unk"); return; }
    p = slash + 1;
    size_t n = strcspn(p, "/\r\n");
    if (n >= 31) n = 30;
    memcpy(out, p, n);
    out[n] = '\0';
}

int is_genuine_otp(const uint8_t *d, int len) {
    int cnt[10] = {0}, adj = 0;
    for (int i = 0; i < len; i++) {
        cnt[d[i]]++;
        if (i > 0) {
            int diff = (d[i] - d[i - 1] + 10) % 10;
            if (diff == 1 || diff == 9) adj++;
        }
    }
    for (int k = 0; k < 10; k++) if ((double)cnt[k] / len > 0.22) return 0;
    if ((double)adj / (len - 1) > 0.30) return 0;

    int same = 0;
    for (int i = 11; i < len; i++) if (d[i] == d[i - 1]) same++;
    if ((double)same / (len - 11) < 0.065) return 0;

    int grp_sum = 0, grps = 0;
    for (int g = 10; g + 4 < len; g += 5) {
        int mask = 0;
        for (int k = 0; k < 5; k++) mask |= (1 << d[g + k]);
        int first = -1, prev = -1, max_gap = 0, unique = 0;
        for (int digit = 0; digit < 10; digit++) {
            if (mask & (1 << digit)) {
                unique++;
                if (first == -1) first = digit;
                else if (digit - prev > max_gap) max_gap = digit - prev;
                prev = digit;
            }
        }
        if (unique > 1) {
            int wrap_gap = (first + 10) - prev;
            if (wrap_gap > max_gap) max_gap = wrap_gap;
            grp_sum += (10 - max_gap);
        }
        grps++;
    }
    if (grps > 0 && (double)grp_sum / grps < 4.8) return 0;

    return 1;
}

void save_state(int st, int idx) {
    FILE *f = fopen("notes/deep_campaign.state.tmp", "w");
    if (!f) return;
    fprintf(f, "%d %d %llu %llu %llu %llu\n", st, idx,
            (unsigned long long)atomic_load(&stage_done),
            (unsigned long long)stage_total,
            (unsigned long long)atomic_load(&total_ops),
            (unsigned long long)atomic_load(&total_hits));
    fclose(f);
    rename("notes/deep_campaign.state.tmp", "notes/deep_campaign.state");
}

void load_state(void) {
    FILE *f = fopen("notes/deep_campaign.state", "r");
    if (!f) return;
    int st = 1, idx = 0;
    unsigned long long sd = 0, stot = 0, ops = 0, hits = 0;
    if (fscanf(f, "%d %d %llu %llu %llu %llu", &st, &idx, &sd, &stot, &ops, &hits) == 6) {
        stage = st;
        next_i = idx;
        atomic_store(&stage_done, sd);
        stage_total = stot;
        atomic_store(&total_ops, ops);
        atomic_store(&total_hits, hits);
    }
    fclose(f);
}

void log_hit(const char *msg) {
    pthread_mutex_lock(&lock);
    atomic_fetch_add_explicit(&total_hits, 1, memory_order_relaxed);
    if (hits_fp) {
        fprintf(hits_fp, "%s\n", msg);
        fflush(hits_fp);
    }
    pthread_mutex_unlock(&lock);
}

void *worker_stage1(void *arg) {
    (void)arg;
    while (!stop_req) {
        pthread_mutex_lock(&lock);
        int i = next_i++;
        pthread_mutex_unlock(&lock);
        if (i >= num_msgs - 1) break;

        const Message *a = &msgs[i];
        int max_oa = a->len - BLOCK_W;
        if (max_oa > MAX_OFF_PAIR) max_oa = MAX_OFF_PAIR;
        uint64_t local_ops = 0;

        for (int j = i + 1; j < num_msgs; j++) {
            const Message *b = &msgs[j];
            int max_ob = b->len - BLOCK_W;
            if (max_ob > MAX_OFF_PAIR) max_ob = MAX_OFF_PAIR;

            for (int oa = 0; oa < max_oa; oa++) {
                int ca[10] = {0};
                for (int k = 0; k < BLOCK_W; k++) ca[a->digits[oa + k]]++;

                int cb[10] = {0};
                for (int k = 0; k < BLOCK_W; k++) cb[b->digits[k]]++;

                for (int ob = 0; ob < max_ob; ob++) {
                    if (ob > 0) {
                        cb[b->digits[ob - 1]]--;
                        cb[b->digits[ob + BLOCK_W - 1]]++;
                    }
                    local_ops++;
                    int dot = 0;
                    for (int d = 0; d < 10; d++) dot += ca[d] * cb[d];

                    if (dot >= 175) {
                        int span = a->len - oa;
                        if (b->len - ob < span) span = b->len - ob;
                        if (span >= 90) {
                            int fa[10] = {0}, fb[10] = {0};
                            for (int k = 0; k < span; k++) {
                                fa[a->digits[oa + k]]++;
                                fb[b->digits[ob + k]]++;
                            }
                            double full_dot = 0.0;
                            for (int d = 0; d < 10; d++) full_dot += (double)fa[d] * (double)fb[d];
                            double exp_dot = ((double)span * (double)span) / 10.0;
                            double ratio = full_dot / exp_dot;
                            if (ratio >= 1.35) {
                                char buf[256];
                                snprintf(buf, sizeof(buf),
                                         "PERM_BLOCK | ratio=%.3f (span=%d) | dot30=%d | nets=%s/%s | A=%d@+%d | B=%d@+%d",
                                         ratio, span, dot, a->net, b->net, a->orig_id, oa, b->orig_id, ob);
                                log_hit(buf);
                            }
                        }
                    }
                }
            }
        }
        atomic_fetch_add_explicit(&stage_done, (uint64_t)(num_msgs - 1 - i), memory_order_relaxed);
        atomic_fetch_add_explicit(&total_ops, local_ops, memory_order_relaxed);
    }
    return NULL;
}

static inline void neon_add_sub_mod10(const uint8_t * restrict x, const uint8_t * restrict y,
                                      uint8_t * restrict out_plus, uint8_t * restrict out_minus, int len) {
    uint8x16_t v10 = vdupq_n_u8(10);
    for (int k = 0; k < len; k += 16) {
        uint8x16_t vx = vld1q_u8(x + k);
        uint8x16_t vy = vld1q_u8(y + k);
        uint8x16_t s  = vaddq_u8(vx, vy);
        uint8x16_t ge = vcgeq_u8(s, v10);
        vst1q_u8(out_plus + k, vsubq_u8(s, vandq_u8(ge, v10)));

        uint8x16_t lt = vcltq_u8(vx, vy);
        vst1q_u8(out_minus + k, vsubq_u8(vaddq_u8(vx, vandq_u8(lt, v10)), vy));
    }
}

static inline uint64_t eval_quad_diag(const uint8_t * restrict abc, const uint8_t * restrict pd,
                                      uint8_t * restrict diff, int span, const char *mode,
                                      const Message *a, int oa, const Message *b, int ob,
                                      const Message *c, int oc, const Message *d_msg, int od) {
    if (span < WIN_QUAD) return 0;
    uint8x16_t v10 = vdupq_n_u8(10);
    for (int k = 0; k < span; k += 16) {
        uint8x16_t vx = vld1q_u8(abc + k);
        uint8x16_t vy = vld1q_u8(pd + k);
        uint8x16_t lt = vcltq_u8(vx, vy);
        vst1q_u8(diff + k, vsubq_u8(vaddq_u8(vx, vandq_u8(lt, v10)), vy));
    }

    int counts[10] = {0};
    for (int k = 0; k < WIN_QUAD; k++) counts[diff[k]]++;
    int sum_sq = 0;
    for (int d = 0; d < 10; d++) sum_sq += counts[d] * counts[d];

    int max_pos = span - WIN_QUAD;
    int hit = (sum_sq >= QUAD_SUMSQ_MIN);
    for (int pos = 1; !hit && pos <= max_pos; pos++) {
        uint8_t out_d = diff[pos - 1];
        uint8_t in_d  = diff[pos + WIN_QUAD - 1];
        if (out_d != in_d) {
            sum_sq += 2 * (counts[in_d] - counts[out_d] + 1);
            counts[out_d]--;
            counts[in_d]++;
            if (sum_sq >= QUAD_SUMSQ_MIN) hit = 1;
        }
    }

    if (hit && span >= 95) {
        int full_cnt[10] = {0};
        for (int k = 0; k < span; k++) full_cnt[diff[k]]++;
        double exp = (double)span / 10.0;
        double chi_full = 0.0;
        for (int d = 0; d < 10; d++) {
            double df = (double)full_cnt[d] - exp;
            chi_full += (df * df) / exp;
        }
        if (chi_full >= CHI2_FULL_MIN) {
            char buf[320];
            snprintf(buf, sizeof(buf),
                     "QUAD_HIT | chi_full=%.2f (span=%d) | mode=%s | nets=%s/%s/%s/%s | A=%d@+%d B=%d@+%d C=%d@+%d D=%d@+%d",
                     chi_full, span, mode, a->net, b->net, c->net, d_msg->net,
                     a->orig_id, oa, b->orig_id, ob, c->orig_id, oc, d_msg->orig_id, od);
            log_hit(buf);
        }
    }
    return (uint64_t)(max_pos + 1);
}

void *worker_stage2(void *arg) {
    (void)arg;
    uint8_t ab_p[MAX_LEN + 16] __attribute__((aligned(16)));
    uint8_t ab_m[MAX_LEN + 16] __attribute__((aligned(16)));
    uint8_t abc_pp[MAX_LEN + 16] __attribute__((aligned(16)));
    uint8_t abc_pm[MAX_LEN + 16] __attribute__((aligned(16)));
    uint8_t diff[MAX_LEN + 16] __attribute__((aligned(16)));

    while (!stop_req) {
        pthread_mutex_lock(&lock);
        int i = next_i++;
        pthread_mutex_unlock(&lock);
        if (i >= num_msgs - 3) break;

        const Message *a = &msgs[i];
        int max_oa = (a->len - WIN_QUAD < MAX_OFF_QUAD) ? (a->len - WIN_QUAD) : MAX_OFF_QUAD;

        for (int j = i + 1; j < num_msgs - 2; j++) {
            if (stop_req) break;
            const Message *b = &msgs[j];
            int max_ob = (b->len - WIN_QUAD < MAX_OFF_QUAD) ? (b->len - WIN_QUAD) : MAX_OFF_QUAD;
            uint64_t local_ops = 0;

            for (int oa = 0; oa < max_oa; oa++) {
                for (int ob = 0; ob < max_ob; ob++) {
                    int ab_len = (a->len - oa < b->len - ob) ? (a->len - oa) : (b->len - ob);
                    if (ab_len < WIN_QUAD) continue;
                    neon_add_sub_mod10(a->digits + oa, b->digits + ob, ab_p, ab_m, ab_len);

                    for (int k = j + 1; k < num_msgs - 1; k++) {
                        const Message *c = &msgs[k];
                        int max_oc = (c->len - WIN_QUAD < MAX_OFF_QUAD) ? (c->len - WIN_QUAD) : MAX_OFF_QUAD;

                        for (int oc = 0; oc < max_oc; oc++) {
                            int abc_len = (ab_len < c->len - oc) ? ab_len : (c->len - oc);
                            if (abc_len < WIN_QUAD) continue;
                            neon_add_sub_mod10(ab_p, c->digits + oc, abc_pp, abc_pm, abc_len);

                            for (int l = k + 1; l < num_msgs; l++) {
                                const Message *dm = &msgs[l];
                                int max_od = (dm->len - WIN_QUAD < MAX_OFF_QUAD) ? (dm->len - WIN_QUAD) : MAX_OFF_QUAD;
                                for (int od = 0; od < max_od; od++) {
                                    int span = (abc_len < dm->len - od) ? abc_len : (dm->len - od);
                                    if (span < WIN_QUAD) break;
                                    local_ops += eval_quad_diag(abc_pp, dm->digits + od, diff, span, "A+B+C-D", a, oa, b, ob, c, oc, dm, od);
                                    local_ops += eval_quad_diag(abc_pm, dm->digits + od, diff, span, "A+B-C-D", a, oa, b, ob, c, oc, dm, od);
                                }
                            }
                        }
                    }
                }
            }
            uint64_t rem = (uint64_t)(num_msgs - 1 - j);
            atomic_fetch_add_explicit(&stage_done, (rem * (rem - 1)) / 2ULL, memory_order_relaxed);
            atomic_fetch_add_explicit(&total_ops, local_ops, memory_order_relaxed);
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : "data/corpus_flat.txt";
    int threads = (argc >= 3) ? atoi(argv[2]) : 10;
    signal(SIGINT, on_sigint);

    FILE *f = fopen(path, "r");
    if (!f) { perror("fopen"); return 1; }
    int cap = 4096, raw_id = 0;
    msgs = malloc(sizeof(Message) * cap);
    char line[65536];

    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char *dig = tab + 1;
        int len = (int)strcspn(dig, "\r\n");
        int cur_orig = raw_id++;
        if (len < 95) continue;
        if (len > MAX_LEN) len = MAX_LEN;

        uint8_t *buf = calloc((size_t)len + 16, 1);
        for (int k = 0; k < len; k++) buf[k] = (uint8_t)(dig[k] - '0');
        if (!is_genuine_otp(buf, len)) { free(buf); continue; }

        if (num_msgs >= cap) { cap *= 2; msgs = realloc(msgs, sizeof(Message) * cap); }
        Message *m = &msgs[num_msgs];
        m->id = num_msgs;
        m->orig_id = cur_orig;
        m->len = len;
        m->digits = buf;
        extract_net(line, m->net);
        num_msgs++;
    }
    fclose(f);

    load_state();
    hits_fp = fopen("notes/deep_notes/hits.txt", "a");
    pthread_t *tids = malloc(sizeof(pthread_t) * threads);

    while (!stop_req && stage <= 2) {
        uint64_t n = (uint64_t)num_msgs;
        if (stage == 1) {
            stage_total = (n * (n - 1)) / 2ULL;
            printf("[*] STAGE 1/2: Permutatie-Invariante Block-Depth | %d zuivere OTP-berichten | %llu paren | start=%d\n",
                   num_msgs, (unsigned long long)stage_total, next_i);
        } else {
            stage_total = (n * (n - 1) * (n - 2) * (n - 3)) / 24ULL;
            printf("[*] STAGE 2/2: 4-Berichten Quadruplet-Depth (NEON) | %d zuivere OTP-berichten | %llu quadruplets | start=%d\n",
                   num_msgs, (unsigned long long)stage_total, next_i);
        }

        struct timespec t0, t_prev, t_now;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        t_prev = t0;
        uint64_t prev_ops = atomic_load(&total_ops);

        for (int t = 0; t < threads; t++) {
            pthread_create(&tids[t], NULL, (stage == 1) ? worker_stage1 : worker_stage2, NULL);
        }

        while (!stop_req) {
            struct timespec req = {1, 0};
            nanosleep(&req, NULL);
            clock_gettime(CLOCK_MONOTONIC, &t_now);
            double dt = (t_now.tv_sec - t_prev.tv_sec) + (t_now.tv_nsec - t_prev.tv_nsec) * 1e-9;

            pthread_mutex_lock(&lock);
            int cur_i = next_i;
            pthread_mutex_unlock(&lock);
            uint64_t cur_d = atomic_load(&stage_done);
            uint64_t cur_o = atomic_load(&total_ops);
            uint64_t cur_h = atomic_load(&total_hits);

            int limit = (stage == 1) ? (num_msgs - 1) : (num_msgs - 3);
            if (cur_i >= limit && cur_d >= stage_total) break;

            if (dt >= 30.0) {
                double pct = (stage_total > 0) ? ((double)cur_d * 100.0 / (double)stage_total) : 100.0;
                double mops = (double)(cur_o - prev_ops) / (dt * 1e6);
                printf("\r[Stage %d] %.2f%% | %.2f M ops/s | Totaal: %.2f mld | Hits: %llu   ",
                       stage, pct, mops, (double)cur_o / 1e9, (unsigned long long)cur_h);
                fflush(stdout);
                save_state(stage, cur_i);
                prev_ops = cur_o;
                t_prev = t_now;
            }
        }

        for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);
        save_state(stage, next_i);
        printf("\n");

        if (!stop_req) {
            stage++;
            next_i = 0;
            atomic_store(&stage_done, 0);
            save_state(stage, 0);
        }
    }

    if (hits_fp) fclose(hits_fp);
    printf("[*] Gestopt/Voltooid.\n");
    return 0;
}
