#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <arm_neon.h>

#define MAX_LEN       4096
#define WIN_LEN       64      // 4x 16-byte NEON-registers
#define MAX_SHIFT     45      // Alle relatieve shifts 0..44 op STEP 1 + volledige overlap (~7-9 uur)
#define SUM_SQ_THRESH 909     // Integer-equivalent van chi2 >= 78.0 bij N=64 (909/6.4 - 64 = 78.03)
#define CHI2_FULL_MIN 75.0    // Strenge drempel over de hele overlap tegen ruis

typedef struct {
    int id;
    int orig_id;
    int len;
    uint8_t *digits;          // +16 bytes padding voor veilige NEON-loads
    char net[32];
    char label[256];
} Message;

static Message *msgs = NULL;
static int num_msgs = 0;

static volatile sig_atomic_t stop_req = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int next_i = 0;
static _Atomic uint64_t done_triplets = 0;
static _Atomic uint64_t total_windows = 0;
static _Atomic uint64_t total_hits = 0;
static uint64_t total_triplets = 0;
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
    int cnt[10] = {0};
    int adj = 0;
    for (int i = 0; i < len; i++) {
        cnt[d[i]]++;
        if (i > 0) {
            int diff = (d[i] - d[i - 1] + 10) % 10;
            if (diff == 1 || diff == 9) adj++;
        }
    }
    for (int k = 0; k < 10; k++) {
        if ((double)cnt[k] / len > 0.22) return 0;
    }
    if ((double)adj / (len - 1) > 0.30) return 0;
    return 1;
}

void save_state(int i_idx) {
    FILE *f = fopen("triplet_neon_max.state.tmp", "w");
    if (!f) return;
    fprintf(f, "%d %llu %llu %llu\n", i_idx,
            (unsigned long long)atomic_load(&done_triplets),
            (unsigned long long)atomic_load(&total_windows),
            (unsigned long long)atomic_load(&total_hits));
    fclose(f);
    rename("triplet_neon_max.state.tmp", "triplet_neon_max.state");
}

void load_state(void) {
    FILE *f = fopen("triplet_neon_max.state", "r");
    if (!f) return;
    int idx = 0;
    unsigned long long dt = 0, dw = 0, th = 0;
    if (fscanf(f, "%d %llu %llu %llu", &idx, &dt, &dw, &th) == 4) {
        next_i = idx;
        atomic_store(&done_triplets, dt);
        atomic_store(&total_windows, dw);
        atomic_store(&total_hits, th);
    }
    fclose(f);
}

// NEON: berekent (ab - pc) mod 10 over volledige lengte (16 bytes per iteratie)
static inline void neon_sub_mod10(const uint8_t * restrict ab, const uint8_t * restrict pc,
                                  uint8_t * restrict out, int len) {
    uint8x16_t v10 = vdupq_n_u8(10);
    for (int k = 0; k < len; k += 16) {
        uint8x16_t va = vld1q_u8(ab + k);
        uint8x16_t vc = vld1q_u8(pc + k);
        uint8x16_t lt = vcltq_u8(va, vc);
        uint8x16_t res = vsubq_u8(vaddq_u8(va, vandq_u8(lt, v10)), vc);
        vst1q_u8(out + k, res);
    }
}

static inline void verify_full_diag(const uint8_t *diff, int span, int peak_sum_sq,
                                    const char *mode, const Message *a, int oa,
                                    const Message *b, int ob, const Message *c, int oc) {
    if (span < 90) return;
    int counts[10] = {0};
    for (int k = 0; k < span; k++) counts[diff[k]]++;
    double exp = (double)span / 10.0;
    double chi_full = 0.0;
    for (int d = 0; d < 10; d++) {
        double dff = (double)counts[d] - exp;
        chi_full += (dff * dff) / exp;
    }
    if (chi_full >= CHI2_FULL_MIN) {
        double chi64 = (double)peak_sum_sq * 0.15625 - 64.0;
        pthread_mutex_lock(&lock);
        atomic_fetch_add_explicit(&total_hits, 1, memory_order_relaxed);
        if (hits_fp) {
            fprintf(hits_fp,
                    "HIT | chi_full=%.2f (span=%d) | chi64=%.2f | mode=%s | nets=%s/%s/%s | A=%d@+%d | B=%d@+%d | C=%d@+%d\n",
                    chi_full, span, chi64, mode,
                    a->net, b->net, c->net, a->orig_id, oa, b->orig_id, ob, c->orig_id, oc);
            fflush(hits_fp);
        }
        pthread_mutex_unlock(&lock);
    }
}

// O(1) Sliding Window over de vooraf met NEON berekende verschil-array
static inline uint64_t scan_diagonal(const uint8_t * restrict ab, const uint8_t * restrict pc,
                                     uint8_t * restrict diff, int span, const char *mode,
                                     const Message *a, int oa, const Message *b, int ob,
                                     const Message *c, int oc) {
    if (span < WIN_LEN) return 0;
    neon_sub_mod10(ab, pc, diff, span);

    int counts[10] = {0};
    for (int k = 0; k < WIN_LEN; k++) counts[diff[k]]++;
    int sum_sq = 0;
    for (int d = 0; d < 10; d++) sum_sq += counts[d] * counts[d];

    int max_pos = span - WIN_LEN;
    if (sum_sq >= SUM_SQ_THRESH) {
        verify_full_diag(diff, span, sum_sq, mode, a, oa, b, ob, c, oc);
        return (uint64_t)(max_pos + 1);
    }

    for (int pos = 1; pos <= max_pos; pos++) {
        uint8_t out_d = diff[pos - 1];
        uint8_t in_d  = diff[pos + WIN_LEN - 1];
        if (out_d != in_d) {
            sum_sq += 2 * (counts[in_d] - counts[out_d] + 1);
            counts[out_d]--;
            counts[in_d]++;
            if (sum_sq >= SUM_SQ_THRESH) {
                verify_full_diag(diff, span, sum_sq, mode, a, oa, b, ob, c, oc);
                break;
            }
        }
    }
    return (uint64_t)(max_pos + 1);
}

void *worker(void *arg) {
    (void)arg;
    uint8_t ab_plus[MAX_LEN + 16]  __attribute__((aligned(16)));
    uint8_t ab_minus[MAX_LEN + 16] __attribute__((aligned(16)));
    uint8_t diff_buf[MAX_LEN + 16] __attribute__((aligned(16)));
    uint8x16_t v10 = vdupq_n_u8(10);

    while (!stop_req) {
        pthread_mutex_lock(&lock);
        int i = next_i++;
        pthread_mutex_unlock(&lock);
        if (i >= num_msgs - 2) break;

        const Message *a = &msgs[i];

        for (int j = i + 1; j < num_msgs - 1; j++) {
            if (stop_req) break;
            const Message *b = &msgs[j];
            uint64_t j_win = 0;

            // Loop over alle unieke relatieve shifts delta = ob - oa in [-(MAX_SHIFT-1), +(MAX_SHIFT-1)]
            for (int delta = -(MAX_SHIFT - 1); delta <= (MAX_SHIFT - 1); delta++) {
                int oa0 = (delta < 0) ? -delta : 0;
                int ob0 = (delta > 0) ?  delta : 0;
                int ab_len = a->len - oa0;
                if (b->len - ob0 < ab_len) ab_len = b->len - ob0;
                if (ab_len < WIN_LEN) continue;

                // Precompute (A+B) mod 10 en (A-B) mod 10 één keer over de hele overlap met NEON
                const uint8_t *pa = a->digits + oa0;
                const uint8_t *pb = b->digits + ob0;
                for (int k = 0; k < ab_len; k += 16) {
                    uint8x16_t va  = vld1q_u8(pa + k);
                    uint8x16_t vb  = vld1q_u8(pb + k);
                    uint8x16_t sum = vaddq_u8(va, vb);
                    uint8x16_t ge  = vcgeq_u8(sum, v10);
                    vst1q_u8(ab_plus + k, vsubq_u8(sum, vandq_u8(ge, v10)));

                    uint8x16_t lt  = vcltq_u8(va, vb);
                    vst1q_u8(ab_minus + k, vsubq_u8(vaddq_u8(va, vandq_u8(lt, v10)), vb));
                }

                int abs_d = (delta < 0) ? -delta : delta;
                int max_ab_start = (MAX_SHIFT - 1) - abs_d;

                for (int k = j + 1; k < num_msgs; k++) {
                    const Message *c = &msgs[k];
                    int max_oc = c->len - WIN_LEN;
                    if (max_oc >= MAX_SHIFT) max_oc = MAX_SHIFT - 1;

                    // Subcase A: ab_start = 0, oc = 0..max_oc
                    for (int oc = 0; oc <= max_oc; oc++) {
                        int span = ab_len;
                        if (c->len - oc < span) span = c->len - oc;
                        if (span < WIN_LEN) break;
                        const uint8_t *pc = c->digits + oc;
                        j_win += scan_diagonal(ab_plus,  pc, diff_buf, span, "A+B-C", a, oa0, b, ob0, c, oc);
                        j_win += scan_diagonal(ab_minus, pc, diff_buf, span, "A-B-C", a, oa0, b, ob0, c, oc);
                    }

                    // Subcase B: oc = 0, ab_start = 1..max_ab_start
                    const uint8_t *pc0 = c->digits;
                    for (int ab_s = 1; ab_s <= max_ab_start; ab_s++) {
                        int span = ab_len - ab_s;
                        if (c->len < span) span = c->len;
                        if (span < WIN_LEN) break;
                        j_win += scan_diagonal(ab_plus + ab_s,  pc0, diff_buf, span, "A+B-C", a, oa0 + ab_s, b, ob0 + ab_s, c, 0);
                        j_win += scan_diagonal(ab_minus + ab_s, pc0, diff_buf, span, "A-B-C", a, oa0 + ab_s, b, ob0 + ab_s, c, 0);
                    }
                }
            }

            atomic_fetch_add_explicit(&done_triplets, (uint64_t)(num_msgs - 1 - j), memory_order_relaxed);
            atomic_fetch_add_explicit(&total_windows, j_win, memory_order_relaxed);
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
        if (len < WIN_LEN + 30) continue;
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
        strncpy(m->label, line, sizeof(m->label) - 1);
        m->label[sizeof(m->label) - 1] = '\0';
        num_msgs++;
    }
    fclose(f);

    uint64_t n = (uint64_t)num_msgs;
    total_triplets = (n >= 3) ? (n * (n - 1) * (n - 2)) / 6ULL : 0;

    load_state();
    hits_fp = fopen("triplet_neon_max_notes/hits.txt", "a");

    printf("[*] NEON_MAX_Triplet | %d berichten | %llu triplets (STEP 1, shifts 0..%d, full-overlap O(1) sliding) | %d threads | Start: %d\n",
           num_msgs, (unsigned long long)total_triplets, MAX_SHIFT - 1, threads, next_i);

    pthread_t *tids = malloc(sizeof(pthread_t) * threads);
    struct timespec t0, t_prev, t_now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    t_prev = t0;
    uint64_t prev_w = atomic_load(&total_windows);
    uint64_t start_w = prev_w;
    uint64_t start_t = atomic_load(&done_triplets);

    for (int t = 0; t < threads; t++) pthread_create(&tids[t], NULL, worker, NULL);

    while (!stop_req) {
        struct timespec req = {1, 0};
        nanosleep(&req, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t_now);
        double dt = (t_now.tv_sec - t_prev.tv_sec) + (t_now.tv_nsec - t_prev.tv_nsec) * 1e-9;

        pthread_mutex_lock(&lock);
        int cur_i = next_i;
        pthread_mutex_unlock(&lock);
        uint64_t cur_t = atomic_load(&done_triplets);
        uint64_t cur_w = atomic_load(&total_windows);
        uint64_t cur_h = atomic_load(&total_hits);

        if (cur_i >= num_msgs - 2 && cur_t >= total_triplets) break;

        if (dt >= 30.0) {
            double elapsed = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t0.tv_nsec) * 1e-9;
            double inst_gw = (double)(cur_w - prev_w) / (dt * 1e9);
            double avg_gw  = (double)(cur_w - start_w) / (elapsed * 1e9);
            double pct = (total_triplets > 0) ? ((double)cur_t * 100.0 / (double)total_triplets) : 100.0;
            double avg_t_sec = (double)(cur_t - start_t) / elapsed;
            double eta_hr = (avg_t_sec > 1.0 && total_triplets > cur_t) ?
                            ((double)(total_triplets - cur_t) / (avg_t_sec * 3600.0)) : 0.0;

            printf("\r[*] %.2f%% | %.2f G vensters/s (avg %.2f G/s) | ETA: %.2f uur | Hits: %llu   ",
                   pct, inst_gw, avg_gw, eta_hr, (unsigned long long)cur_h);
            fflush(stdout);

            save_state(cur_i);
            prev_w = cur_w;
            t_prev = t_now;
        }
    }

    for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);
    save_state(next_i);

    clock_gettime(CLOCK_MONOTONIC, &t_now);
    double total_el = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t0.tv_nsec) * 1e-9;
    printf("\n=== SAMENVATTING NEON MAX TRIPLET SCAN ===\n");
    printf("Status   : %s (%.2f%%)\n", stop_req ? "GEPAUZEERD" : "VOLTOOID",
           (total_triplets > 0) ? ((double)atomic_load(&done_triplets) * 100.0 / (double)total_triplets) : 100.0);
    printf("Tijd     : %.1f min (%.2f uur) | Vensters: %.2f biljoen\n",
           total_el / 60.0, total_el / 3600.0, (double)atomic_load(&total_windows) / 1e12);
    printf("Hits     : %llu (zie triplet_neon_max_notes/hits.txt)\n", (unsigned long long)atomic_load(&total_hits));

    if (hits_fp) fclose(hits_fp);
    return 0;
}
