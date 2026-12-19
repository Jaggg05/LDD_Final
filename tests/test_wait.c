/*
 * LDD Final Project - SBPipe
 * Blocking, Signal and EOF Tests
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include <sys/wait.h>

#define DEVICE "/dev/sbpipe0"
#define CAPACITY 4096

static int passed = 0;
static int failed = 0;

static volatile sig_atomic_t interrupted = 0;

static void handler(int sig)
{
    (void)sig;
    interrupted = 1;
}

static double now(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void result(const char *name, int ok)
{
    if (ok) {
        printf("[PASS] %s\n", name);
        passed++;
    } else {
        printf("[FAIL] %s\n", name);
        failed++;
    }
}

static int open_dev(int flags)
{
    int fd = open(DEVICE, flags);

    if (fd < 0) {
        perror("open");
        exit(2);
    }

    return fd;
}

static void drain(void)
{
    int fd = open_dev(O_RDWR | O_NONBLOCK);
    char buf[CAPACITY];

    while (read(fd, buf, sizeof(buf)) > 0)
        ;

    close(fd);
}

static pid_t start_child(void)
{
    pid_t pid = fork();

    if (pid < 0) {
        perror("fork");
        exit(2);
    }

    return pid;
}

static int child_ok(pid_t pid)
{
    int status;

    if (waitpid(pid, &status, 0) != pid)
        return 0;

    return WIFEXITED(status) &&
           WEXITSTATUS(status) == 0;
}

/* T13: Blocking Read */
static void test_block_read(void)
{
    drain();

    int fd = open_dev(O_RDWR);
    char buf[16] = {0};

    pid_t pid = start_child();

    if (pid == 0) {
        sleep(2);

        ssize_t n = write(fd, "HELLO", 5);

        close(fd);
        _exit(n == 5 ? 0 : 1);
    }

    double start = now();

    errno = 0;
    ssize_t n = read(fd, buf, 5);
    int err = errno;

    double elapsed = now() - start;

    int ok = child_ok(pid);

    printf("read=%zd errno=%d time=%.3f s\n",
           n, err, elapsed);

    close(fd);

    if (n == -1 && err == ETIMEDOUT) {
        printf("[FAIL] T13 Reader timed out\n");
        exit(42);
    }

    result("T13 Blocking Read",
           ok &&
           n == 5 &&
           memcmp(buf, "HELLO", 5) == 0 &&
           elapsed >= 1.5 &&
           elapsed < 8.0);
}

/* T14: Blocking Write */
static void test_block_write(void)
{
    drain();

    int fd = open_dev(O_RDWR);
    char buf[CAPACITY];

    memset(buf, 'A', sizeof(buf));

    if (write(fd, buf, sizeof(buf)) != CAPACITY) {
        result("T14 Blocking Write", 0);
        close(fd);
        return;
    }

    pid_t pid = start_child();

    if (pid == 0) {
        sleep(2);

        ssize_t n = read(fd, buf, CAPACITY);

        close(fd);
        _exit(n == CAPACITY ? 0 : 1);
    }

    double start = now();

    ssize_t n = write(fd, "HELLO", 5);

    double elapsed = now() - start;

    int ok = child_ok(pid);

    printf("write=%zd time=%.3f s\n",
           n, elapsed);

    close(fd);

    int check = open_dev(O_RDWR | O_NONBLOCK);

    char out[8] = {0};
    ssize_t received = read(check, out, 5);

    result("T14 Blocking Write",
           ok &&
           n == 5 &&
           received == 5 &&
           memcmp(out, "HELLO", 5) == 0 &&
           elapsed >= 1.5 &&
           elapsed < 8.0);

    close(check);
}

/* T15: Interrupt blocked reader */
static void test_signal_read(void)
{
    drain();

    int fd = open_dev(O_RDWR);
    char c;

    interrupted = 0;

    alarm(2);

    errno = 0;
    ssize_t n = read(fd, &c, 1);
    int err = errno;

    alarm(0);

    printf("read=%zd errno=%d signal=%d\n",
           n, err, (int)interrupted);

    result("T15 Signal Read",
           n == -1 &&
           err == EINTR &&
           interrupted == 1);

    close(fd);
}

/* T16: Interrupt blocked writer */
static void test_signal_write(void)
{
    drain();

    int fd = open_dev(O_RDWR);
    char buf[CAPACITY];

    memset(buf, 'B', sizeof(buf));

    if (write(fd, buf, sizeof(buf)) != CAPACITY) {
        result("T16 Signal Write", 0);
        close(fd);
        return;
    }

    interrupted = 0;

    alarm(2);

    errno = 0;
    ssize_t n = write(fd, "X", 1);
    int err = errno;

    alarm(0);

    printf("write=%zd errno=%d signal=%d\n",
           n, err, (int)interrupted);

    char out[CAPACITY];

    int check = open_dev(O_RDWR | O_NONBLOCK);
    ssize_t count = read(check, out, sizeof(out));

    result("T16 Signal Write",
           n == -1 &&
           err == EINTR &&
           interrupted == 1 &&
           count == CAPACITY &&
           memcmp(buf, out, CAPACITY) == 0);

    close(check);
    close(fd);
}

/* T17: Wake reader on last writer close */
static void test_eof(void)
{
    drain();

    int wr = open_dev(O_WRONLY);
    int rd = open_dev(O_RDONLY);

    pid_t pid = start_child();

    if (pid == 0) {
        close(rd);
        sleep(2);
        close(wr);
        _exit(0);
    }

    close(wr);

    char c;

    double start = now();

    ssize_t n = read(rd, &c, 1);

    double elapsed = now() - start;

    int ok = child_ok(pid);

    printf("EOF read=%zd time=%.3f s\n",
           n, elapsed);

    result("T17 EOF Wakeup",
           ok &&
           n == 0 &&
           elapsed >= 1.5 &&
           elapsed < 8.0);

    close(rd);
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);

    struct sigaction sa = {0};

    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGALRM, &sa, NULL) < 0) {
        perror("sigaction");
        return 2;
    }

    printf("================================\n");
    printf(" SBPIPE BLOCKING AND SIGNAL TEST\n");
    printf("================================\n");

    test_block_read();

    if (argc == 2 &&
        strcmp(argv[1], "--read-only") == 0)
        return failed ? 1 : 0;

    test_block_write();
    test_signal_read();
    test_signal_write();
    test_eof();

    printf("================================\n");
    printf("TOTAL  : %d\n", passed + failed);
    printf("PASSED : %d\n", passed);
    printf("FAILED : %d\n", failed);
    printf("================================\n");

    return failed ? 1 : 0;
}
