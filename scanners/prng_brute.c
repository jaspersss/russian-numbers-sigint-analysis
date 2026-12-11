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
#define SUM_SQ_THRESHOLD 6886
#define BATCH_SIZE 65536ULL

static uint8_t CIPHER[MSG_LEN];
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
static FILE *hit_file = NULL;
static FILE *perf_file = NULL;

static _Atomic uint64_t seeds_done = 0;
static _Atomic int running = 0;

typedef enum {
    PRNG_GLIBC = 0,
    PRNG_MSVC,
    PRNG_NR,
    PRNG_XORSHIFT32,
    PRNG_COUNT
} prng_type_t;

static const char *PRNG_NAMES[] = {
    "glibc_LCG", "MSVC_LCG", "NumRecipes_LCG", "Xorshift32"
};

typedef struct {
    int thread_id;
    int num_threads;
    prng_type_t prng;
} worker_arg_t;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static inline uint32_t step_prng(uint32_t s, prng_type_t type) {
    switch (type) {
        case PRNG_GLIBC:
            return (s * 1103515245u + 12345u) & 0x7fffffffu;
        case PRNG_MSVC:
            return s * 214013u + 2531011u;
        case PRNG_NR:
            return s * 1664525u + 1013904223u;
        case PRNG_XORSHIFT32:
            if (s == 0) s = 1;
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            return s;
        default:
            return s;
    }
}

static inline uint8_t extract_digit(uint32_t s, prng_type_t type) {
    if (type == PRNG_MSVC) {
        return (uint8_t)(((s >> 16) & 0x7fffu) % 10u);
    }
    return (uint8_t)((s >> 16) % 10u);
}

static void *worker(void *arg) {
    worker_arg_t *w = (worker_arg_t *)arg;
    uint64_t total = 1ULL << 32;
    uint64_t chunk = total / (uint64_t)w->num_threads;
    uint64_t start = (uint64_t)w->thread_id * chunk;
    uint64_t end = (w->thread_id == w->num_threads - 1) ? total : start + chunk;
    uint64_t local_count = 0;

    for (uint64_t seed64 = start; seed64 < end; seed64++) {
        uint32_t state = (uint32_t)seed64;
        uint16_t counts[10] = {0};

        for (int i = 0; i < MSG_LEN; i++) {
            state = step_prng(state, w->prng);
            uint8_t k = extract_digit(state, w->prng);
            int p = CIPHER[i] - k;
            if (p < 0) p += 10;
            counts[p]++;
        }

        uint32_t sum_sq = 0;
        for (int d = 0; d < 10; d++) {
            sum_sq += (uint32_t)counts[d] * (uint32_t)counts[d];
        }

        if (sum_sq >= SUM_SQ_THRESHOLD) {
            double chi2 = (10.0 * sum_sq) / MSG_LEN - MSG_LEN;
            pthread_mutex_lock(&log_mutex);
            printf("\n[!] HIT | %s | seed=%u (0x%08x) | Chi2=%.2f\n",
                   PRNG_NAMES[w->prng], (uint32_t)seed64, (uint32_t)seed64, chi2);
            fflush(stdout);
            if (hit_file) {
                fprintf(hit_file, "%s,seed=%u,0x%08x,chi2=%.2f\n",
                        PRNG_NAMES[w->prng], (uint32_t)seed64, (uint32_t)seed64, chi2);
                fflush(hit_file);
            }
            pthread_mutex_unlock(&log_mutex);
        }

        if (++local_count == BATCH_SIZE) {
            atomic_fetch_add_explicit(&seeds_done, local_count, memory_order_relaxed);
            local_count = 0;
        }
    }

    if (local_count > 0) {
        atomic_fetch_add_explicit(&seeds_done, local_count, memory_order_relaxed);
    }
    return NULL;
}

typedef struct {
    prng_type_t prng;
    double start_time;
} monitor_arg_t;

static void *monitor(void *arg) {
    monitor_arg_t *m = (monitor_arg_t *)arg;
    const double total = (double)(1ULL << 32);
    uint64_t prev_done = 0;
    double prev_t = m->start_time;

    while (atomic_load(&running)) {
        sleep(5);
        if (!atomic_load(&running)) break;

        double t = now_sec();
        uint64_t done = atomic_load_explicit(&seeds_done, memory_order_relaxed);
        double dt = t - prev_t;
        double elapsed = t - m->start_time;

        double inst_m = (dt > 0) ? ((double)(done - prev_done) / dt) / 1e6 : 0.0;
        double avg_m = (elapsed > 0) ? ((double)done / elapsed) / 1e6 : 0.0;
        double pct = ((double)done / total) * 100.0;
        double eta = (avg_m > 0) ? ((total - (double)done) / (avg_m * 1e6)) : 0.0;

        pthread_mutex_lock(&log_mutex);
        printf("\r[%s] %5.1f%% | actueel: %6.2f M/s | gem: %6.2f M/s | ETA: %5.0fs   ",
               PRNG_NAMES[m->prng], pct, inst_m, avg_m, eta);
        fflush(stdout);
        if (perf_file) {
            fprintf(perf_file, "%s,%.1f,%.2f,%.2f,%.2f\n",
                    PRNG_NAMES[m->prng], elapsed, pct, inst_m, avg_m);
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

    hit_file = fopen("notes/hits.txt", "a");
    perf_file = fopen("perf.csv", "w");
    if (perf_file) {
        fprintf(perf_file, "prng,elapsed_sec,pct,inst_m_per_sec,avg_m_per_sec\n");
    }

    printf("Start 32-bit PRNG brute-force op %d cores (drempel Chi2 >= 58.0)...\n", num_threads);

    for (int p = 0; p < PRNG_COUNT; p++) {
        double t0 = now_sec();
        atomic_store(&seeds_done, 0);
        atomic_store(&running, 1);

        printf("\n[*] Scannen van %s (4.294.967.296 seeds)...\n", PRNG_NAMES[p]);

        pthread_t mon_thread;
        monitor_arg_t mon_arg = { .prng = (prng_type_t)p, .start_time = t0 };
        pthread_create(&mon_thread, NULL, monitor, &mon_arg);

        pthread_t *threads = malloc(sizeof(pthread_t) * (size_t)num_threads);
        worker_arg_t *args = malloc(sizeof(worker_arg_t) * (size_t)num_threads);

        for (int i = 0; i < num_threads; i++) {
            args[i].thread_id = i;
            args[i].num_threads = num_threads;
            args[i].prng = (prng_type_t)p;
            pthread_create(&threads[i], NULL, worker, &args[i]);
        }
        for (int i = 0; i < num_threads; i++) {
            pthread_join(threads[i], NULL);
        }

        atomic_store(&running, 0);
        pthread_join(mon_thread, NULL);

        double elapsed = now_sec() - t0;
        double avg_m = ((double)(1ULL << 32) / elapsed) / 1e6;
        printf("\n[*] Klaar met %s in %.1f sec (gemiddeld %.2f M seeds/sec).\n",
               PRNG_NAMES[p], elapsed, avg_m);

        free(threads);
        free(args);
    }

    if (hit_file) fclose(hit_file);
    if (perf_file) fclose(perf_file);
    printf("\nKlaar! Hits staan in notes/hits.txt, benchmark-data in perf.csv.\n");
    return 0;
}
