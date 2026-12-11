#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>

static const char *CIPHER_STR =
    "156293795176703744787242773442030743265823584"
    "49795112131770251947875759834260428383103576691172"
    "87168879056688520835528466641391338239303966015355"
    "67373338430238589081479700042589064640336974902913"
    "0129777756548786775357054714295059127047";

#define MSG_LEN 235
// Strengere drempel: Chi2 >= 62.0 (minder ruis bij 18+ miljard tests)
#define SUM_SQ_THRESHOLD 6980
#define BATCH_SIZE 16384ULL

static uint8_t CIPHER[MSG_LEN];
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
static FILE *hit_file = NULL;
static FILE *perf_file = NULL;

static _Atomic uint64_t done_counter = 0;
static _Atomic int running = 0;

typedef enum {
    ALGO_MT19937 = 0,
    ALGO_RC4_32,
    ALGO_VIC_CHAIN10,
    ALGO_COUNT
} algo_t;

static const char *ALGO_NAMES[] = {
    "MT19937_32bit", "RC4_32bit", "VIC_ChainAdd_10dig"
};

static const uint64_t ALGO_TOTALS[] = {
    1ULL << 32,          // 4.294.967.296
    1ULL << 32,          // 4.294.967.296
    10000000000ULL       // 10.000.000.000
};

typedef struct {
    int thread_id;
    int num_threads;
    algo_t algo;
} worker_arg_t;

typedef struct {
    algo_t algo;
    double start_time;
} monitor_arg_t;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static inline void check_and_log(algo_t algo, uint64_t seed, const uint16_t counts[10]) {
    uint32_t sum_sq = 0;
    for (int d = 0; d < 10; d++) {
        sum_sq += (uint32_t)counts[d] * (uint32_t)counts[d];
    }
    if (sum_sq >= SUM_SQ_THRESHOLD) {
        double chi2 = (10.0 * sum_sq) / MSG_LEN - MSG_LEN;
        pthread_mutex_lock(&log_mutex);
        printf("\n[!] HIT | %s | seed=%llu (0x%llx) | Chi2=%.2f\n",
               ALGO_NAMES[algo], (unsigned long long)seed, (unsigned long long)seed, chi2);
        fflush(stdout);
        if (hit_file) {
            fprintf(hit_file, "%s,seed=%llu,0x%llx,chi2=%.2f\n",
                    ALGO_NAMES[algo], (unsigned long long)seed, (unsigned long long)seed, chi2);
            fflush(hit_file);
        }
        pthread_mutex_unlock(&log_mutex);
    }
}

static inline void test_mt19937(uint32_t seed, uint16_t counts[10]) {
    uint32_t mt[624];
    mt[0] = seed;
    for (int i = 1; i < 624; i++) {
        mt[i] = 1812433253u * (mt[i - 1] ^ (mt[i - 1] >> 30)) + (uint32_t)i;
    }
    for (int i = 0; i < MSG_LEN; i++) {
        uint32_t y = (mt[i] & 0x80000000u) | (mt[i + 1] & 0x7fffffffu);
        uint32_t ref = (i < 227) ? mt[i + 397] : mt[i - 227];
        mt[i] = ref ^ (y >> 1) ^ ((y & 1u) ? 0x9908b0dfu : 0u);

        uint32_t v = mt[i];
        v ^= (v >> 11);
        v ^= (v << 7) & 0x9d2c5680u;
        v ^= (v << 15) & 0xefc60000u;
        v ^= (v >> 18);

        int p = CIPHER[i] - (int)(v % 10u);
        if (p < 0) p += 10;
        counts[p]++;
    }
}

static inline void test_rc4(uint32_t seed, uint16_t counts[10]) {
    uint8_t S[256];
    for (int i = 0; i < 256; i++) S[i] = (uint8_t)i;

    uint8_t key[4] = {
        (uint8_t)(seed & 0xffu),
        (uint8_t)((seed >> 8) & 0xffu),
        (uint8_t)((seed >> 16) & 0xffu),
        (uint8_t)((seed >> 24) & 0xffu)
    };

    uint8_t j = 0;
    for (int i = 0; i < 256; i++) {
        j = (uint8_t)(j + S[i] + key[i & 3]);
        uint8_t tmp = S[i]; S[i] = S[j]; S[j] = tmp;
    }

    uint8_t i_idx = 0;
    j = 0;
    for (int n = 0; n < MSG_LEN; n++) {
        i_idx++;
        j = (uint8_t)(j + S[i_idx]);
        uint8_t tmp = S[i_idx]; S[i_idx] = S[j]; S[j] = tmp;
        uint8_t k = S[(uint8_t)(S[i_idx] + S[j])] % 10u;

        int p = CIPHER[n] - k;
        if (p < 0) p += 10;
        counts[p]++;
    }
}

static inline void test_vic_chain10(uint64_t seed, uint16_t counts[10]) {
    uint8_t k[MSG_LEN];
    uint64_t tmp = seed;
    for (int i = 9; i >= 0; i--) {
        k[i] = (uint8_t)(tmp % 10ULL);
        tmp /= 10ULL;
    }
    for (int i = 0; i < 10; i++) {
        int p = CIPHER[i] - k[i];
        if (p < 0) p += 10;
        counts[p]++;
    }
    for (int i = 10; i < MSG_LEN; i++) {
        uint8_t s = k[i - 10] + k[i - 9];
        if (s >= 10) s -= 10;
        k[i] = s;
        int p = CIPHER[i] - s;
        if (p < 0) p += 10;
        counts[p]++;
    }
}

static void *worker(void *arg) {
    worker_arg_t *w = (worker_arg_t *)arg;
    uint64_t total = ALGO_TOTALS[w->algo];
    uint64_t chunk = total / (uint64_t)w->num_threads;
    uint64_t start = (uint64_t)w->thread_id * chunk;
    uint64_t end = (w->thread_id == w->num_threads - 1) ? total : start + chunk;
    uint64_t local_count = 0;

    for (uint64_t seed = start; seed < end; seed++) {
        uint16_t counts[10] = {0};

        if (w->algo == ALGO_MT19937) {
            test_mt19937((uint32_t)seed, counts);
        } else if (w->algo == ALGO_RC4_32) {
            test_rc4((uint32_t)seed, counts);
        } else {
            test_vic_chain10(seed, counts);
        }

        check_and_log(w->algo, seed, counts);

        if (++local_count == BATCH_SIZE) {
            atomic_fetch_add_explicit(&done_counter, local_count, memory_order_relaxed);
            local_count = 0;
        }
    }

    if (local_count > 0) {
        atomic_fetch_add_explicit(&done_counter, local_count, memory_order_relaxed);
    }
    return NULL;
}

static void *monitor(void *arg) {
    monitor_arg_t *m = (monitor_arg_t *)arg;
    const double total = (double)ALGO_TOTALS[m->algo];
    uint64_t prev_done = 0;
    double prev_t = m->start_time;

    while (atomic_load(&running)) {
        sleep(10);
        if (!atomic_load(&running)) break;

        double t = now_sec();
        uint64_t done = atomic_load_explicit(&done_counter, memory_order_relaxed);
        double dt = t - prev_t;
        double elapsed = t - m->start_time;

        double inst_m = (dt > 0) ? ((double)(done - prev_done) / dt) / 1e6 : 0.0;
        double avg_m = (elapsed > 0) ? ((double)done / elapsed) / 1e6 : 0.0;
        double pct = ((double)done / total) * 100.0;
        double eta_min = (avg_m > 0) ? ((total - (double)done) / (avg_m * 1e6)) / 60.0 : 0.0;

        pthread_mutex_lock(&log_mutex);
        printf("\r[%s] %5.1f%% | actueel: %6.2f M/s | gem: %6.2f M/s | ETA: %5.1f min   ",
               ALGO_NAMES[m->algo], pct, inst_m, avg_m, eta_min);
        fflush(stdout);
        if (perf_file) {
            fprintf(perf_file, "%s,%.1f,%.2f,%.2f,%.2f\n",
                    ALGO_NAMES[m->algo], elapsed, pct, inst_m, avg_m);
            fflush(perf_file);
        }
        pthread_mutex_unlock(&log_mutex);

        prev_done = done;
        prev_t = t;
    }
    return NULL;
}

int main(void) {
    for (int i = 0; i < MSG_LEN; i++) {
        CIPHER[i] = (uint8_t)(CIPHER_STR[i] - '0');
    }

    int num_threads = (int)sysconf(_SC_NPROCESSORS_ONLN);
    if (num_threads < 1) num_threads = 4;

    hit_file = fopen("notes/hits_night.txt", "a");
    perf_file = fopen("perf_night.csv", "w");
    if (perf_file) {
        fprintf(perf_file, "algo,elapsed_sec,pct,inst_m_per_sec,avg_m_per_sec\n");
    }

    printf("Start nachtrun op %d cores (drempel Chi2 >= 62.0)...\n", num_threads);

    for (int a = 0; a < ALGO_COUNT; a++) {
        double t0 = now_sec();
        atomic_store(&done_counter, 0);
        atomic_store(&running, 1);

        printf("\n[*] Scannen van %s (%llu mogelijkheden)...\n",
               ALGO_NAMES[a], (unsigned long long)ALGO_TOTALS[a]);

        pthread_t mon_thread;
        monitor_arg_t mon_arg = { .algo = (algo_t)a, .start_time = t0 };
        pthread_create(&mon_thread, NULL, monitor, &mon_arg);

        pthread_t *threads = malloc(sizeof(pthread_t) * (size_t)num_threads);
        worker_arg_t *args = malloc(sizeof(worker_arg_t) * (size_t)num_threads);

        for (int i = 0; i < num_threads; i++) {
            args[i].thread_id = i;
            args[i].num_threads = num_threads;
            args[i].algo = (algo_t)a;
            pthread_create(&threads[i], NULL, worker, &args[i]);
        }
        for (int i = 0; i < num_threads; i++) {
            pthread_join(threads[i], NULL);
        }

        atomic_store(&running, 0);
        pthread_join(mon_thread, NULL);

        double elapsed = now_sec() - t0;
        double avg_m = ((double)ALGO_TOTALS[a] / elapsed) / 1e6;
        printf("\n[*] Klaar met %s in %.1f min (gemiddeld %.2f M/s).\n",
               ALGO_NAMES[a], elapsed / 60.0, avg_m);

        free(threads);
        free(args);
    }

    if (hit_file) fclose(hit_file);
    if (perf_file) fclose(perf_file);
    printf("\nNachtrun voltooid! Hits in notes/hits_night.txt, data in perf_night.csv.\n");
    return 0;
}
