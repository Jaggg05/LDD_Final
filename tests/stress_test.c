/*
 * LDD Final Project - SBPipe
 * Multithreaded Stress Test
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <errno.h>
#include <time.h>

#define DEVICE "/dev/sbpipe0"
#define THREADS 4
#define DURATION 61
#define MAX_RECORDS 16777216U
#define MAGIC 0x53425050U

struct record {
    uint32_t magic;
    uint32_t writer_id;
    uint32_t sequence;
    unsigned char data[52];
};

_Static_assert(sizeof(struct record) == 64,
               "Record must be 64 bytes");

static atomic_int stop_flag = 0;
static atomic_ulong errors = 0;
static atomic_ulong duplicates = 0;

static unsigned long sent[THREADS];
static unsigned long received[THREADS];

static unsigned char seen[THREADS][MAX_RECORDS / 8];

static pthread_mutex_t check_lock =
    PTHREAD_MUTEX_INITIALIZER;

static pthread_barrier_t barrier;

static int writer_fd[THREADS];
static int reader_fd[THREADS];

static double get_time(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void build_record(struct record *r,
                         unsigned int id,
                         unsigned int seq)
{
    r->magic = MAGIC;
    r->writer_id = id;
    r->sequence = seq;

    for (size_t i = 0; i < sizeof(r->data); i++)
        r->data[i] =
            (unsigned char)(id * 37 + seq + i);
}

static void *writer_thread(void *arg)
{
    int id = *(int *)arg;
    unsigned int seq = 0;
    struct record r;

    pthread_barrier_wait(&barrier);

    while (!atomic_load(&stop_flag)) {

        if (seq >= MAX_RECORDS) {
            fprintf(stderr, "Record limit reached\n");
            atomic_fetch_add(&errors, 1);
            break;
        }

        build_record(&r, id, seq);

        ssize_t n = write(writer_fd[id],
                          &r, sizeof(r));

        if (n == (ssize_t)sizeof(r)) {
            sent[id]++;
            seq++;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            fprintf(stderr,
                    "Writer %d: write=%zd\n",
                    id, n);

            atomic_fetch_add(&errors, 1);
            break;
        }
    }

    close(writer_fd[id]);
    return NULL;
}

static void *reader_thread(void *arg)
{
    int id = *(int *)arg;
    struct record r;
    struct record expected;

    pthread_barrier_wait(&barrier);

    for (;;) {
        ssize_t n = read(reader_fd[id],
                         &r, sizeof(r));

        if (n == 0)
            break;

        if (n < 0 && errno == EINTR)
            continue;

        if (n != (ssize_t)sizeof(r)) {
            atomic_fetch_add(&errors, 1);

            if (n < 0)
                break;

            continue;
        }

        received[id]++;

        if (r.magic != MAGIC ||
            r.writer_id >= THREADS ||
            r.sequence >= MAX_RECORDS) {

            atomic_fetch_add(&errors, 1);
            continue;
        }

        build_record(&expected,
                     r.writer_id,
                     r.sequence);

        if (memcmp(&expected, &r, sizeof(r)) != 0) {
            atomic_fetch_add(&errors, 1);
            continue;
        }

        unsigned int index = r.sequence / 8;
        unsigned char bit =
            (unsigned char)(1U << (r.sequence % 8));

        pthread_mutex_lock(&check_lock);

        if (seen[r.writer_id][index] & bit)
            atomic_fetch_add(&duplicates, 1);
        else
            seen[r.writer_id][index] |= bit;

        pthread_mutex_unlock(&check_lock);
    }

    close(reader_fd[id]);
    return NULL;
}

int main(void)
{
    pthread_t writers[THREADS];
    pthread_t readers[THREADS];
    int ids[THREADS];

    unsigned long total_sent = 0;
    unsigned long total_received = 0;
    unsigned long missing = 0;

    setbuf(stdout, NULL);

    printf("====================================\n");
    printf("       SBPIPE STRESS TEST\n");
    printf("====================================\n");
    printf("Writers     : %d\n", THREADS);
    printf("Readers     : %d\n", THREADS);
    printf("Duration    : %d seconds\n", DURATION);
    printf("Record size : %zu bytes\n",
           sizeof(struct record));

    alarm(100);

    if (pthread_barrier_init(&barrier, NULL,
                             THREADS * 2 + 1)) {
        fprintf(stderr, "Barrier init failed\n");
        return 2;
    }

    for (int i = 0; i < THREADS; i++) {
        ids[i] = i;

        writer_fd[i] = open(DEVICE, O_WRONLY);
        reader_fd[i] = open(DEVICE, O_RDONLY);

        if (writer_fd[i] < 0 || reader_fd[i] < 0) {
            perror("open");
            return 2;
        }
    }

    for (int i = 0; i < THREADS; i++) {
        if (pthread_create(&writers[i], NULL,
                           writer_thread, &ids[i])) {
            fprintf(stderr,
                    "Cannot create writer\n");
            return 2;
        }

        if (pthread_create(&readers[i], NULL,
                           reader_thread, &ids[i])) {
            fprintf(stderr,
                    "Cannot create reader\n");
            return 2;
        }
    }

    printf("Running stress test...\n");

    pthread_barrier_wait(&barrier);

    double start = get_time();

    while (get_time() - start < DURATION)
        sleep(1);

    atomic_store(&stop_flag, 1);

    for (int i = 0; i < THREADS; i++)
        pthread_join(writers[i], NULL);

    for (int i = 0; i < THREADS; i++)
        pthread_join(readers[i], NULL);

    double elapsed = get_time() - start;

    alarm(0);

    printf("\n========== RESULTS ==========\n");

    int active = 1;

    for (int i = 0; i < THREADS; i++) {
        printf("Writer %d sent     : %lu\n",
               i, sent[i]);

        printf("Reader %d received : %lu\n",
               i, received[i]);

        total_sent += sent[i];
        total_received += received[i];

        if (sent[i] == 0 || received[i] == 0)
            active = 0;

        for (unsigned long j = 0; j < sent[i]; j++) {
            if (!(seen[i][j / 8] &
                  (1U << (j % 8))))
                missing++;
        }
    }

    printf("-----------------------------\n");
    printf("Elapsed time     : %.3f s\n", elapsed);
    printf("Total sent       : %lu\n", total_sent);
    printf("Total received   : %lu\n", total_received);
    printf("Total bytes      : %lu\n",
           total_sent * (unsigned long)sizeof(struct record));
    printf("Missing records  : %lu\n", missing);
    printf("Duplicate records: %lu\n",
           atomic_load(&duplicates));
    printf("Data errors      : %lu\n",
           atomic_load(&errors));

    printf("Throughput       : %.2f MiB/s\n",
           total_sent * sizeof(struct record)
           / elapsed / 1048576.0);

    pthread_barrier_destroy(&barrier);
    pthread_mutex_destroy(&check_lock);

    if (total_sent == total_received &&
        total_sent > 0 &&
        missing == 0 &&
        atomic_load(&duplicates) == 0 &&
        atomic_load(&errors) == 0 &&
        active &&
        elapsed >= 60.0) {

        printf("STRESS TEST: PASS\n");
        return 0;
    }

    printf("STRESS TEST: FAIL\n");

    return 1;
}
