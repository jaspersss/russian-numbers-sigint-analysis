#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>

#define WIN_LEN 50
#define CHI2_THRESHOLD 45.0

typedef struct {
    int id;
    int len;
    uint8_t *digits;
    char label[256];
} Message;

static Message *msgs = NULL;
static int num_msgs = 0;
static volatile sig_atomic_t stop_requested = 0;
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static int next_i = 0;
static long long total_windows_checked = 0;
static long long total_hits = 0;
static FILE *hits_fp = NULL;

void handle_sigint(int sig) {
    (void)sig;
    stop_requested = 1;
}

void save_checkpoint(int completed_i) {
    FILE *f = fopen("notes/depth_scan.state.tmp", "w");
    if (!f) return;
    fprintf(f, "%d %lld %lld\n", completed_i, total_windows_checked, total_hits);
    fclose(f);
    rename("notes/depth_scan.state.tmp", "notes/depth_scan.state");
}

int load_checkpoint(void) {
    FILE *f = fopen("notes/depth_scan.state", "r");
    if (!f) return 0;
    int saved_i = 0;
    if (fscanf(f, "%d %lld %lld", &saved_i, &total_windows_checked, &total_hits) != 3) {
        saved_i = 0;
    }
    fclose(f);
    return saved_i;
}

static inline void scan_alignment(const Message *a, int oa, const Message *b, int ob, int overlap, long long *local_win, long long *local_hits) {
    if (overlap < WIN_LEN) return;
    const uint8_t *pa = a->digits + oa;
    const uint8_t *pb = b->digits + ob;

    int counts[10] = {0};
    for (int k = 0; k < WIN_LEN; k++) {
        int d = (pa[k] - pb[k] + 10) % 10;
        counts[d]++;
    }

    double best_chi2 = 0.0;
    int best_pos = 0;

    for (int pos = 0; pos <= overlap - WIN_LEN; pos++) {
        (*local_win)++;
        int sum_sq = 0;
        for (int d = 0; d < 10; d++) sum_sq += counts[d] * counts[d];
        double chi2 = (double)sum_sq / 5.0 - 50.0;

        if (chi2 > best_chi2) {
            best_chi2 = chi2;
            best_pos = pos;
        }

        if (pos + WIN_LEN < overlap) {
            int old_d = (pa[pos] - pb[pos] + 10) % 10;
            int new_d = (pa[pos + WIN_LEN] - pb[pos + WIN_LEN] + 10) % 10;
            counts[old_d]--;
            counts[new_d]++;
        }
    }

    if (best_chi2 >= CHI2_THRESHOLD) {
        (*local_hits)++;
        pthread_mutex_lock(&state_lock);
        if (hits_fp) {
            fprintf(hits_fp, "HIT | chi2=%.2f | msgA=%d (%s) @+%d | msgB=%d (%s) @+%d | overlap=%d\n",
                    best_chi2, a->id, a->label, oa + best_pos, b->id, b->label, ob + best_pos, overlap);
            fflush(hits_fp);
        }
        pthread_mutex_unlock(&state_lock);
    }
}

void *worker(void *arg) {
    (void)arg;
    while (!stop_requested) {
        pthread_mutex_lock(&state_lock);
        int i = next_i++;
        pthread_mutex_unlock(&state_lock);

        if (i >= num_msgs - 1) break;

        long long local_win = 0;
        long long local_hits = 0;
        const Message *a = &msgs[i];

        for (int j = i + 1; j < num_msgs; j++) {
            const Message *b = &msgs[j];
            if (strcmp(a->label, b->label) == 0) continue;

            for (int oa = 0; oa <= a->len - WIN_LEN; oa++) {
                int overlap = a->len - oa;
                if (b->len < overlap) overlap = b->len;
                scan_alignment(a, oa, b, 0, overlap, &local_win, &local_hits);
            }
            for (int ob = 1; ob <= b->len - WIN_LEN; ob++) {
                int overlap = b->len - ob;
                if (a->len < overlap) overlap = a->len;
                scan_alignment(a, 0, b, ob, overlap, &local_win, &local_hits);
            }
        }

        pthread_mutex_lock(&state_lock);
        total_windows_checked += local_win;
        total_hits += local_hits;
        if (i % 10 == 0 || stop_requested) {
            save_checkpoint(i);
            printf("\r[*] Voortgang: %d / %d berichten | Vensters: %.2f M | Hits (chi2>=%.0f): %lld   ",
                   i + 1, num_msgs, total_windows_checked / 1e6, CHI2_THRESHOLD, total_hits);
            fflush(stdout);
        }
        pthread_mutex_unlock(&state_lock);
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Gebruik: %s <corpus.txt> [threads]\n", argv[0]);
        return 1;
    }
    int threads = (argc >= 3) ? atoi(argv[2]) : 8;
    signal(SIGINT, handle_sigint);

    FILE *f = fopen(argv[1], "r");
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

        if (num_msgs >= cap) {
            cap *= 2;
            msgs = realloc(msgs, sizeof(Message) * cap);
        }
        Message *m = &msgs[num_msgs];
        m->id = num_msgs;
        m->len = len;
        m->digits = malloc(len);
        for (int k = 0; k < len; k++) m->digits[k] = (uint8_t)(dig[k] - '0');
        strncpy(m->label, line, sizeof(m->label) - 1);
        m->label[sizeof(m->label) - 1] = '\0';
        num_msgs++;
    }
    fclose(f);

    next_i = load_checkpoint();
    hits_fp = fopen("notes/depth_notes/hits.txt", "a");
    printf("[*] Geladen: %d berichten | Threads: %d | Start vanaf index: %d\n", num_msgs, threads, next_i);

    pthread_t *tids = malloc(sizeof(pthread_t) * threads);
    for (int t = 0; t < threads; t++) pthread_create(&tids[t], NULL, worker, NULL);
    for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);

    if (stop_requested) {
        save_checkpoint(next_i > 0 ? next_i - 1 : 0);
        printf("\n[*] Netjes gepauzeerd! Start opnieuw om te hervatten.\n");
    } else {
        save_checkpoint(num_msgs);
        printf("\n[*] Scan voltooid! Totaal hits: %lld (zie notes/depth_notes/hits.txt)\n", total_hits);
    }

    if (hits_fp) fclose(hits_fp);
    return 0;
}
