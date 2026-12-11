#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>

typedef struct {
    int id;
    int len;
    uint8_t *digits;
    char label[256];
} Message;

static Message *msgs = NULL;
static int num_msgs = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int next_i = 0;

// Berlekamp-Massey op binaire rij (d % 2) voor detectie van korte LFSR's
int berlekamp_massey_binary(const uint8_t *s, int n) {
    uint8_t *c = calloc(n, 1);
    uint8_t *b = calloc(n, 1);
    uint8_t *t = calloc(n, 1);
    c[0] = 1;
    b[0] = 1;
    int L = 0, m = -1;

    for (int N = 0; N < n; N++) {
        int d = s[N] & 1;
        for (int i = 1; i <= L; i++) {
            d ^= (c[i] & (s[N - i] & 1));
        }
        if (d == 1) {
            memcpy(t, c, n);
            int shift = N - m;
            for (int i = 0; i + shift < n; i++) {
                c[i + shift] ^= b[i];
            }
            if (L <= N / 2) {
                L = N + 1 - L;
                m = N;
                memcpy(b, t, n);
            }
        }
    }
    free(c); free(b); free(t);
    return L;
}

void *worker(void *arg) {
    (void)arg;
    while (1) {
        pthread_mutex_lock(&lock);
        int i = next_i++;
        pthread_mutex_unlock(&lock);
        if (i >= num_msgs) break;

        const Message *m = &msgs[i];
        int max_check = m->len < 400 ? m->len : 400;

        // 1. Berlekamp-Massey LFSR-complexiteitstest
        int L = berlekamp_massey_binary(m->digits, max_check);
        double ratio = (double)L / (double)max_check;
        if (ratio < 0.38) {
            pthread_mutex_lock(&lock);
            printf("[!] LFSR-ANOMALIE | msg=%d (%s) | len=%d | L=%d (ratio=%.3f, verwacht ~0.500)\n",
                   m->id, m->label, max_check, L, ratio);
            pthread_mutex_unlock(&lock);
        }

        // 2. LCG brute-force over 5-cijfergroepen (mod 100000): X_{n+1} = (a*X_n + c) mod 100000
        int ngroups = m->len / 5;
        if (ngroups >= 6) {
            uint32_t g[12];
            int lim = ngroups < 12 ? ngroups : 12;
            for (int k = 0; k < lim; k++) {
                g[k] = m->digits[k*5]*10000 + m->digits[k*5+1]*1000 +
                       m->digits[k*5+2]*100 + m->digits[k*5+3]*10 + m->digits[k*5+4];
            }
            for (uint32_t a = 0; a < 100000; a++) {
                uint32_t c = (g[1] + 100000 - (uint32_t)(((uint64_t)a * g[0]) % 100000)) % 100000;
                int match = 1;
                for (int k = 1; k < 5; k++) {
                    uint32_t pred = (uint32_t)(((uint64_t)a * g[k] + c) % 100000);
                    if (pred != g[k+1]) { match = 0; break; }
                }
                if (match) {
                    pthread_mutex_lock(&lock);
                    printf("[!] LCG-HIT | msg=%d (%s) | a=%u, c=%u (voorspelt 5+ groepen exact!)\n",
                           m->id, m->label, a, c);
                    pthread_mutex_unlock(&lock);
                }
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
        if (len < 50) continue;
        if (num_msgs >= cap) { cap *= 2; msgs = realloc(msgs, sizeof(Message) * cap); }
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

    printf("[*] Stap 1: PRNG/LCG & Berlekamp-Massey LFSR scan op %d berichten (%d threads)...\n", num_msgs, threads);
    pthread_t *tids = malloc(sizeof(pthread_t) * threads);
    for (int t = 0; t < threads; t++) pthread_create(&tids[t], NULL, worker, NULL);
    for (int t = 0; t < threads; t++) pthread_join(tids[t], NULL);
    printf("[*] Stap 1 voltooid!\n");
    return 0;
}
