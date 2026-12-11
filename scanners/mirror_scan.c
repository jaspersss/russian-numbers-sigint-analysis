#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>

#define WIN_LEN 50
#define CHI2_THRESH 72.0
#define MAX_TOP 5

typedef struct {
    int id;
    int len;
    uint8_t *digits;
    uint8_t *rev_digits;
    char label[256];
} Message;

typedef struct {
    double score;
    char desc[320];
} Hit;

static Message *msgs = NULL;
static int num_msgs = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int next_i = 0;

static long long total_mirror_hits = 0;
static long long total_periodic_hits = 0;
static Hit top_mirror[MAX_TOP];
static Hit top_periodic[MAX_TOP];

void record_hit(Hit *top, long long *counter, double score, const char *desc) {
    pthread_mutex_lock(&lock);
    (*counter)++;
    for (int k = 0; k < MAX_TOP; k++) {
        if (score > top[k].score) {
            for (int m = MAX_TOP - 1; m > k; m--) top[m] = top[m - 1];
            top[k].score = score;
            strncpy(top[k].desc, desc, sizeof(top[k].desc) - 1);
            top[k].desc[sizeof(top[k].desc) - 1] = '\0';
            break;
        }
    }
    pthread_mutex_unlock(&lock);
}

int is_clean_window(const uint8_t *p) {
    int adj = 0;
    for (int k = 0; k < WIN_LEN - 1; k++) {
        int d = (p[k+1] - p[k] + 10) % 10;
        if (d == 1 || d == 9) adj++;
    }
    return adj <= 15;
}

static inline void check_sum_alignment(const Message *a, int oa, const Message *b, int ob, int overlap) {
    if (overlap < WIN_LEN) return;
    const uint8_t *pa = a->digits + oa;
    const uint8_t *pb = b->rev_digits + ob;

    int counts[10] = {0};
    for (int k = 0; k < WIN_LEN; k++) counts[(pa[k] + pb[k]) % 10]++;

    for (int pos = 0; pos <= overlap - WIN_LEN; pos++) {
        int sum_sq = 0;
        for (int d = 0; d < 10; d++) sum_sq += counts[d] * counts[d];
        double chi2 = (double)sum_sq / 5.0 - 50.0;

        if (chi2 >= CHI2_THRESH && is_clean_window(pa + pos) && is_clean_window(pb + pos)) {
            char buf[320];
            snprintf(buf, sizeof(buf), "chi2=%6.2f | msgA=%d @+%d | msgB_rev=%d @+%d (%s)",
                     chi2, a->id, oa + pos, b->id, ob + pos, a->label);
            record_hit(top_mirror, &total_mirror_hits, chi2, buf);
            break;
        }
        if (pos + WIN_LEN < overlap) {
            counts[(pa[pos] + pb[pos]) % 10]--;
            counts[(pa[pos + WIN_LEN] + pb[pos + WIN_LEN]) % 10]++;
        }
    }
}

void *worker(void *arg) {
    (void)arg;
    while (1) {
        pthread_mutex_lock(&lock);
        int i = next_i++;
        pthread_mutex_unlock(&lock);
        if (i >= num_msgs) break;

        const Message *a = &msgs[i];

        // 1. Interne periodiciteit (cyclisch sleutelblok P = 5..60)
        if (a->len >= 120 && is_clean_window(a->digits)) {
            for (int P = 5; P <= 60; P++) {
                int span = a->len - P;
                if (span < 100) continue;
                int matches = 0;
                for (int k = 0; k < span; k++) {
                    if (a->digits[k] == a->digits[k + P]) matches++;
                }
                double rate = (double)matches / (double)span;
                if (rate > 0.22) {
                    char buf[320];
                    snprintf(buf, sizeof(buf), "match=%5.1f%% | msg=%d | P=%d (%s)",
                             rate * 100.0, a->id, P, a->label);
                    record_hit(top_periodic, &total_periodic_hits, rate * 100.0, buf);
                }
            }
        }

        // 2. Reversed key reuse (A + reverse(B) mod 10)
        for (int j = i + 1; j < num_msgs; j++) {
            const Message *b = &msgs[j];
            if (strcmp(a->label, b->label) == 0) continue;
            for (int oa = 0; oa <= a->len - WIN_LEN; oa++) {
                int ov = a->len - oa;
                if (b->len < ov) ov = b->len;
                check_sum_alignment(a, oa, b, 0, ov);
            }
            for (int ob = 1; ob <= b->len - WIN_LEN; ob++) {
                int ov = b->len - ob;
                if (a->len < ov) ov = a->len;
                check_sum_alignment(a, 0, b, ob, ov);
            }
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : "data/corpus_flat.txt";
    int threads = (argc >= 3) ? atoi(argv[2]) : 10;

    FILE *f = fopen(path, "r");
    if (!f) { perror("fopen"); return 1; }
    int cap = 4096;
    msgs = malloc(sizeof(Message) * cap);
    char line[65536];
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char *dig = tab + 1;
        int len = (int)strcspn(dig, "\r\n");
        if (len < WIN_LEN) continue;
        if (num_msgs >= cap) { cap *= 2; msgs = realloc(msgs, sizeof(Message) * cap); }
        Message *m = &msgs[num_msgs];
        m->id = num_msgs;
        m->len = len;
        m->digits = malloc(len);
        m->rev_digits = malloc(len);
        for (int k = 0; k < len; k++) {
            m->digits[k] = (uint8_t)(dig[k] - '0');
            m->rev_digits[len - 1 - k] = m->digits[k];
        }
        strncpy(m->label, line, sizeof(m->label) - 1);
        m->label[sizeof(m->label) - 1] = '\0';
        num_msgs++;
    }
    fclose(f);

    pthread_t *tids = malloc(sizeof(pthread_t) * threads);
    for (int t = 0; t < threads; t++) pthread_create(&tids[t], NULL, worker, NULL);
    for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);

    printf("=== SAMENVATTING STAP 2 (%d berichten) ===\n", num_msgs);
    printf("Periodieke hits (match > 22%%) : %lld\n", total_periodic_hits);
    for (int k = 0; k < MAX_TOP && top_periodic[k].score > 0; k++) {
        printf("  #%d: %s\n", k + 1, top_periodic[k].desc);
    }
    printf("Mirrored hits (chi2 >= %.0f)   : %lld\n", CHI2_THRESH, total_mirror_hits);
    for (int k = 0; k < MAX_TOP && top_mirror[k].score > 0; k++) {
        printf("  #%d: %s\n", k + 1, top_mirror[k].desc);
    }
    return 0;
}
