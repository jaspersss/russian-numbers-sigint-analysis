#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>

#define WIN_LEN       60
#define OFFSETS       24     // Offsets 0, 5, 10 ... 115 (24^3 * 2 = 27.648 checks/triplet -> ~8.5 uur)
#define STEP          5
#define CHI2_PEAK     72.0
#define CHI2_FULL_MIN 65.0   // Moet ook over de volledige overlap statistisch significant blijven

typedef struct {
    int id;
    int orig_id;
    int len;
    uint8_t *digits;
    char net[32];
    char label[256];
} Message;

static Message *msgs = NULL;
static int num_msgs = 0;

static volatile sig_atomic_t stop_req = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int next_i = 0;
static uint64_t done_triplets = 0;
static uint64_t total_triplets = 0;
static uint64_t total_windows = 0;
static uint64_t total_hits = 0;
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

void save_state(int i_idx, uint64_t done_t, uint64_t done_w) {
    FILE *f = fopen("triplet_full_night.state.tmp", "w");
    if (!f) return;
    fprintf(f, "%d %llu %llu %llu\n", i_idx,
            (unsigned long long)done_t,
            (unsigned long long)done_w,
            (unsigned long long)total_hits);
    fclose(f);
    rename("triplet_full_night.state.tmp", "triplet_full_night.state");
}

void load_state(void) {
    FILE *f = fopen("triplet_full_night.state", "r");
    if (!f) return;
    int idx = 0;
    unsigned long long dt = 0, dw = 0, th = 0;
    if (fscanf(f, "%d %llu %llu %llu", &idx, &dt, &dw, &th) == 4) {
        next_i = idx;
        done_triplets = dt;
        total_windows = dw;
        total_hits = th;
    }
    fclose(f);
}

static inline double eval_window(const uint8_t *pa, const uint8_t *pb, const uint8_t *pc, int sign_b) {
    int counts[10] = {0};
    if (sign_b > 0) {
        for (int k = 0; k < WIN_LEN; k++) {
            int v = (int)pa[k] + (int)pb[k] - (int)pc[k];
            if (v >= 10) v -= 10;
            else if (v < 0) v += 10;
            counts[v]++;
        }
    } else {
        for (int k = 0; k < WIN_LEN; k++) {
            int v = (int)pa[k] - (int)pb[k] - (int)pc[k];
            while (v < 0) v += 10;
            counts[v]++;
        }
    }
    int sum_sq = 0;
    for (int d = 0; d < 10; d++) sum_sq += counts[d] * counts[d];
    return (double)sum_sq / 6.0 - 60.0;
}

void verify_and_log(double chi60, int sign_b, const Message *a, int oa,
                    const Message *b, int ob, const Message *c, int oc) {
    int span = a->len - oa;
    if (b->len - ob < span) span = b->len - ob;
    if (c->len - oc < span) span = c->len - oc;
    if (span < 80) return;

    int counts[10] = {0};
    const uint8_t *pa = a->digits + oa;
    const uint8_t *pb = b->digits + ob;
    const uint8_t *pc = c->digits + oc;

    for (int k = 0; k < span; k++) {
        int v = (sign_b > 0) ? ((int)pa[k] + (int)pb[k] - (int)pc[k])
                             : ((int)pa[k] - (int)pb[k] - (int)pc[k]);
        while (v < 0) v += 10;
        if (v >= 10) v %= 10;
        counts[v]++;
    }

    double exp = (double)span / 10.0;
    double chi_full = 0.0;
    for (int d = 0; d < 10; d++) {
        double diff = (double)counts[d] - exp;
        chi_full += (diff * diff) / exp;
    }

    if (chi_full >= CHI2_FULL_MIN) {
        pthread_mutex_lock(&lock);
        total_hits++;
        if (hits_fp) {
            fprintf(hits_fp,
                    "HIT | chi_full=%.2f (span=%d) | chi60=%.2f | mode=%s | nets=%s/%s/%s | A=%d@+%d | B=%d@+%d | C=%d@+%d\n",
                    chi_full, span, chi60, (sign_b > 0) ? "A+B-C" : "A-B-C",
                    a->net, b->net, c->net, a->orig_id, oa, b->orig_id, ob, c->orig_id, oc);
            fflush(hits_fp);
        }
        pthread_mutex_unlock(&lock);
    }
}

void *worker(void *arg) {
    (void)arg;
    while (!stop_req) {
        pthread_mutex_lock(&lock);
        int i = next_i++;
        pthread_mutex_unlock(&lock);
        if (i >= num_msgs - 2) break;

        const Message *a = &msgs[i];
        uint64_t local_t = 0;
        uint64_t local_w = 0;

        for (int j = i + 1; j < num_msgs - 1; j++) {
            const Message *b = &msgs[j];
            for (int k = j + 1; k < num_msgs; k++) {
                const Message *c = &msgs[k];
                local_t++;

                for (int oa_idx = 0; oa_idx < OFFSETS; oa_idx++) {
                    int oa = oa_idx * STEP;
                    if (oa + WIN_LEN > a->len) break;
                    const uint8_t *pa = a->digits + oa;

                    for (int ob_idx = 0; ob_idx < OFFSETS; ob_idx++) {
                        int ob = ob_idx * STEP;
                        if (ob + WIN_LEN > b->len) break;
                        const uint8_t *pb = b->digits + ob;

                        for (int oc_idx = 0; oc_idx < OFFSETS; oc_idx++) {
                            int oc = oc_idx * STEP;
                            if (oc + WIN_LEN > c->len) break;
                            const uint8_t *pc = c->digits + oc;

                            local_w += 2;
                            double c_plus = eval_window(pa, pb, pc, +1);
                            if (c_plus >= CHI2_PEAK) {
                                verify_and_log(c_plus, +1, a, oa, b, ob, c, oc);
                            }
                            double c_minus = eval_window(pa, pb, pc, -1);
                            if (c_minus >= CHI2_PEAK) {
                                verify_and_log(c_minus, -1, a, oa, b, ob, c, oc);
                            }
                        }
                    }
                }
            }
        }

        pthread_mutex_lock(&lock);
        done_triplets += local_t;
        total_windows += local_w;
        pthread_mutex_unlock(&lock);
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
        if (len < WIN_LEN + 20) continue;

        uint8_t *buf = malloc(len);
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
    hits_fp = fopen("triplet_full_notes/hits.txt", "a");

    printf("[*] CrossNet_Triplet_Night | %d berichten | %llu triplets (tot 27.648 alignments/triplet) | %d threads | Start index: %d\n",
           num_msgs, (unsigned long long)total_triplets, threads, next_i);

    pthread_t *tids = malloc(sizeof(pthread_t) * threads);
    struct timespec t0, t_prev, t_now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    t_prev = t0;
    uint64_t prev_w = total_windows;
    uint64_t start_w = total_windows;

    for (int t = 0; t < threads; t++) pthread_create(&tids[t], NULL, worker, NULL);

    while (!stop_req) {
        struct timespec req = {1, 0};
        nanosleep(&req, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t_now);
        double dt = (t_now.tv_sec - t_prev.tv_sec) + (t_now.tv_nsec - t_prev.tv_nsec) * 1e-9;

        pthread_mutex_lock(&lock);
        int cur_i = next_i;
        uint64_t cur_t = done_triplets;
        uint64_t cur_w = total_windows;
        uint64_t cur_h = total_hits;
        pthread_mutex_unlock(&lock);

        if (cur_i >= num_msgs - 2) break;

        if (dt >= 30.0) {
            double elapsed = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t_prev.tv_nsec) * 1e-9;
            elapsed = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t0.tv_nsec) * 1e-9;
            double inst_mw = (double)(cur_w - prev_w) / (dt * 1e6);
            double avg_mw  = (double)(cur_w - start_w) / (elapsed * 1e6);
            double pct = (total_triplets > 0) ? ((double)cur_t * 100.0 / (double)total_triplets) : 100.0;
            double avg_t_sec = (double)cur_t / elapsed;
            double eta_hr = (avg_t_sec > 1.0 && total_triplets > cur_t) ?
                            ((double)(total_triplets - cur_t) / (avg_t_sec * 3600.0)) : 0.0;

            printf("\r[*] %.2f%% | %.2f M vensters/s (avg %.2f M/s) | ETA: %.2f uur | Hits: %llu   ",
                   pct, inst_mw, avg_mw, eta_hr, (unsigned long long)cur_h);
            fflush(stdout);

            save_state(cur_i, cur_t, cur_w);
            prev_w = cur_w;
            t_prev = t_now;
        }
    }

    for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);
    save_state(next_i, done_triplets, total_windows);

    clock_gettime(CLOCK_MONOTONIC, &t_now);
    double total_el = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t0.tv_nsec) * 1e-9;
    printf("\n=== SAMENVATTING CROSS-NET TRIPLET SCAN ===\n");
    printf("Status   : %s (%.2f%%)\n", stop_req ? "GEPAUZEERD" : "VOLTOOID",
           (total_triplets > 0) ? ((double)done_triplets * 100.0 / (double)total_triplets) : 100.0);
    printf("Tijd     : %.1f min (%.2f uur) | Vensters: %.2f miljard\n",
           total_el / 60.0, total_el / 3600.0, (double)total_windows / 1e9);
    printf("Hits     : %llu (zie triplet_full_notes/hits.txt)\n", (unsigned long long)total_hits);

    if (hits_fp) fclose(hits_fp);
    return 0;
}
