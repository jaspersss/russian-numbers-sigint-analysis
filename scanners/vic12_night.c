#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>

#define TOTAL_SEEDS 1000000000000ULL // 10^12
#define CHUNK_SIZE  10000000ULL      // 10M seeds per worker-chunk
#define HASH_BITS   18
#define HASH_SIZE   (1U << HASH_BITS)
#define HASH_MASK   (HASH_SIZE - 1)

typedef struct {
    int id;
    int len;
    uint8_t *digits;
    char label[256];
} Message;

typedef struct {
    uint64_t key16; // 0 = leeg
    int msg_id;
    int offset;
} Bucket;

static Message *msgs = NULL;
static int num_msgs = 0;
static Bucket *htable = NULL;

static volatile sig_atomic_t stop_req = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t next_seed = 0;
static uint64_t done_seeds = 0;
static uint64_t total_hits = 0;
static FILE *hits_fp = NULL;

void on_sigint(int s) { (void)s; stop_req = 1; }

static inline uint32_t hash64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return (uint32_t)(x & HASH_MASK);
}

void save_state(uint64_t s) {
    FILE *f = fopen("vic12_night.state.tmp", "w");
    if (!f) return;
    fprintf(f, "%llu %llu\n", (unsigned long long)s, (unsigned long long)total_hits);
    fclose(f);
    rename("vic12_night.state.tmp", "vic12_night.state");
}

uint64_t load_state(void) {
    FILE *f = fopen("vic12_night.state", "r");
    if (!f) return 0;
    unsigned long long s = 0, h = 0;
    if (fscanf(f, "%llu %llu", &s, &h) == 2) {
        total_hits = h;
    }
    fclose(f);
    return (uint64_t)s;
}

void verify_and_log(uint64_t seed, int msg_id, int offset) {
    uint8_t buf[42];
    uint64_t tmp = seed;
    for (int i = 11; i >= 0; i--) { buf[i] = (uint8_t)(tmp % 10); tmp /= 10; }
    for (int i = 12; i < 42; i++) {
        uint8_t v = buf[i - 12] + buf[i - 11];
        buf[i] = (v >= 10) ? (v - 10) : v;
    }
    const Message *m = &msgs[msg_id];
    if (offset + 30 > m->len) return;
    for (int k = 0; k < 30; k++) {
        if (buf[12 + k] != m->digits[offset + k]) return;
    }
    pthread_mutex_lock(&lock);
    total_hits++;
    if (hits_fp) {
        fprintf(hits_fp, "HIT | seed=%012llu | msg=%d @+%d (%s)\n",
                (unsigned long long)seed, msg_id, offset, m->label);
        fflush(hits_fp);
    }
    pthread_mutex_unlock(&lock);
}

void *worker(void *arg) {
    (void)arg;
    while (!stop_req) {
        pthread_mutex_lock(&lock);
        uint64_t start = next_seed;
        if (start >= TOTAL_SEEDS) { pthread_mutex_unlock(&lock); break; }
        uint64_t end = start + CHUNK_SIZE;
        if (end > TOTAL_SEEDS) end = TOTAL_SEEDS;
        next_seed = end;
        pthread_mutex_unlock(&lock);

        uint8_t d[28];
        for (uint64_t s = start; s < end; s++) {
            uint64_t tmp = s;
            for (int i = 11; i >= 0; i--) { d[i] = (uint8_t)(tmp % 10); tmp /= 10; }

            uint64_t key16 = 0;
            for (int i = 12; i < 28; i++) {
                uint8_t v = d[i - 12] + d[i - 11];
                if (v >= 10) v -= 10;
                d[i] = v;
                key16 = key16 * 10ULL + v;
            }
            if (key16 == 0) continue;

            uint32_t idx = hash64(key16);
            while (htable[idx].key16 != 0) {
                if (htable[idx].key16 == key16) {
                    verify_and_log(s, htable[idx].msg_id, htable[idx].offset);
                }
                idx = (idx + 1) & HASH_MASK;
            }
        }

        pthread_mutex_lock(&lock);
        done_seeds += (end - start);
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
    int cap = 4096;
    msgs = malloc(sizeof(Message) * cap);
    htable = calloc(HASH_SIZE, sizeof(Bucket));

    char line[65536];
    int targets = 0;
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char *dig = tab + 1;
        int len = (int)strcspn(dig, "\r\n");
        if (len < 50) continue;
        if (num_msgs >= cap) { cap *= 2; msgs = realloc(msgs, sizeof(Message) * cap); }
        Message *m = &msgs[num_msgs];
        m->id = num_msgs;
        m->len = len;
        m->digits = malloc(len);
        for (int k = 0; k < len; k++) m->digits[k] = (uint8_t)(dig[k] - '0');
        strncpy(m->label, line, sizeof(m->label) - 1);
        m->label[sizeof(m->label) - 1] = '\0';

        // Laad 16-cijferige prefixes op offsets 0, 5, 10, 15, 20
        for (int off = 0; off <= 20; off += 5) {
            if (off + 30 > len) break;
            uint64_t k16 = 0;
            for (int k = 0; k < 16; k++) k16 = k16 * 10ULL + m->digits[off + k];
            if (k16 == 0) continue;
            uint32_t idx = hash64(k16);
            while (htable[idx].key16 != 0) idx = (idx + 1) & HASH_MASK;
            htable[idx].key16 = k16;
            htable[idx].msg_id = num_msgs;
            htable[idx].offset = off;
            targets++;
        }
        num_msgs++;
    }
    fclose(f);

    next_seed = load_state();
    done_seeds = next_seed;
    hits_fp = fopen("vic12_notes/hits.txt", "a");

    FILE *perf_fp = fopen("perf_vic12_night.csv", "a");
    if (perf_fp && next_seed == 0) {
        fprintf(perf_fp, "algo,elapsed_sec,pct,inst_m_per_sec,avg_m_per_sec\n");
        fflush(perf_fp);
    }

    printf("[*] VIC_ChainAdd_12dig | %d berichten (%d targets) | %d threads | Start: %llu / 10^12\n",
           num_msgs, targets, threads, (unsigned long long)next_seed);

    pthread_t *tids = malloc(sizeof(pthread_t) * threads);
    struct timespec t0, t_prev, t_now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    t_prev = t0;
    uint64_t prev_done = done_seeds;
    uint64_t start_done = done_seeds;

    for (int t = 0; t < threads; t++) pthread_create(&tids[t], NULL, worker, NULL);

    // Monitor-loop: elke 30s voortgang + checkpoint
    while (!stop_req) {
        struct timespec req = {1, 0};
        nanosleep(&req, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t_now);
        double dt = (t_now.tv_sec - t_prev.tv_sec) + (t_now.tv_nsec - t_prev.tv_nsec) * 1e-9;

        pthread_mutex_lock(&lock);
        uint64_t cur_done = done_seeds;
        uint64_t cur_hits = total_hits;
        pthread_mutex_unlock(&lock);

        if (cur_done >= TOTAL_SEEDS) break;

        if (dt >= 30.0) {
            double elapsed = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t0.tv_nsec) * 1e-9;
            double inst_ms = (double)(cur_done - prev_done) / (dt * 1e6);
            double avg_ms  = (double)(cur_done - start_done) / (elapsed * 1e6);
            double pct = (double)cur_done * 100.0 / (double)TOTAL_SEEDS;
            double eta_hr = (avg_ms > 0.1) ? ((double)(TOTAL_SEEDS - cur_done) / (avg_ms * 1e6 * 3600.0)) : 0.0;

            printf("\r[*] %.2f%% | %.2f M/s (avg %.2f M/s) | ETA: %.2f uur | Hits: %llu   ",
                   pct, inst_ms, avg_ms, eta_hr, (unsigned long long)cur_hits);
            fflush(stdout);

            if (perf_fp) {
                fprintf(perf_fp, "VIC_ChainAdd_12dig,%.1f,%.2f,%.2f,%.2f\n",
                        elapsed, pct, inst_ms, avg_ms);
                fflush(perf_fp);
            }
            save_state(cur_done);
            prev_done = cur_done;
            t_prev = t_now;
        }
    }

    for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);
    save_state(done_seeds);

    clock_gettime(CLOCK_MONOTONIC, &t_now);
    double total_el = (t_now.tv_sec - t0.tv_sec) + (t_now.tv_nsec - t0.tv_nsec) * 1e-9;
    printf("\n=== SAMENVATTING VIC_ChainAdd_12dig ===\n");
    printf("Status : %s (%.2f%%)\n", stop_req ? "GEPAUZEERD" : "VOLTOOID",
           (double)done_seeds * 100.0 / (double)TOTAL_SEEDS);
    printf("Tijd   : %.1f min | Gem. snelheid: %.2f M/s\n",
           total_el / 60.0, (double)(done_seeds - start_done) / (total_el * 1e6));
    printf("Hits   : %llu (zie vic12_notes/hits.txt)\n", (unsigned long long)total_hits);

    if (hits_fp) fclose(hits_fp);
    if (perf_fp) fclose(perf_fp);
    return 0;
}
