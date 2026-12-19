/*
 * LDD Final Project - SBPipe
 * Functional Test Program
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <sys/mman.h>

#define DEV0 "/dev/sbpipe0"
#define DEV1 "/dev/sbpipe1"
#define CAPACITY 4096

static int passed = 0;
static int failed = 0;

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

static int open_device(const char *path)
{
    int fd = open(path, O_RDWR | O_NONBLOCK);

    if (fd < 0) {
        perror(path);
        exit(2);
    }

    return fd;
}

static void drain(int fd)
{
    char buf[CAPACITY];

    while (read(fd, buf, sizeof(buf)) > 0)
        ;
}

static void test_fifo(int fd)
{
    char buf[16] = {0};

    drain(fd);

    int ok =
        write(fd, "ABC", 3) == 3 &&
        write(fd, "DEF", 3) == 3 &&
        read(fd, buf, 6) == 6 &&
        memcmp(buf, "ABCDEF", 6) == 0;

    result("T01 FIFO ordering", ok);
}

static void test_independent(int fd0, int fd1)
{
    char a[8] = {0};
    char b[8] = {0};

    drain(fd0);
    drain(fd1);

    int ok =
        write(fd0, "ABC", 3) == 3 &&
        write(fd1, "XYZ", 3) == 3 &&
        read(fd0, a, 3) == 3 &&
        read(fd1, b, 3) == 3 &&
        memcmp(a, "ABC", 3) == 0 &&
        memcmp(b, "XYZ", 3) == 0;

    result("T02 Independent devices", ok);
}

static void test_empty(int fd)
{
    char c;

    drain(fd);

    errno = 0;
    ssize_t n = read(fd, &c, 1);
    int err = errno;

    printf("read=%zd errno=%d\n", n, err);

    result("T03 Nonblocking read",
           n == -1 && err == EAGAIN);
}

static void test_full(int fd)
{
    char buf[CAPACITY];

    memset(buf, 'A', sizeof(buf));
    drain(fd);

    ssize_t n = write(fd, buf, sizeof(buf));

    errno = 0;
    ssize_t r = write(fd, "B", 1);
    int err = errno;

    printf("filled=%zd write=%zd errno=%d\n",
           n, r, err);

    result("T04 Nonblocking write",
           n == CAPACITY &&
           r == -1 &&
           err == EAGAIN);

    drain(fd);
}

static void test_wrap(int fd)
{
    unsigned char input[CAPACITY + 64];
    unsigned char output[CAPACITY + 64];

    for (size_t i = 0; i < sizeof(input); i++)
        input[i] = (unsigned char)(i % 251);

    memset(output, 0, sizeof(output));
    drain(fd);

    int ok =
        write(fd, input, CAPACITY - 6)
            == CAPACITY - 6 &&
        read(fd, output, CAPACITY - 10)
            == CAPACITY - 10 &&
        write(fd, input + CAPACITY - 6, 64)
            == 64 &&
        read(fd, output + CAPACITY - 10, 68)
            == 68 &&
        memcmp(input, output, CAPACITY + 58)
            == 0;

    result("T05 Ring buffer wrap-around", ok);

    drain(fd);
}

static void test_partial_write(int fd)
{
    char buf[CAPACITY];

    memset(buf, 'P', sizeof(buf));
    drain(fd);

    ssize_t a = write(fd, buf, CAPACITY - 100);
    ssize_t b = write(fd, buf, 200);

    printf("initial=%zd partial=%zd\n", a, b);

    result("T06 Partial write",
           a == CAPACITY - 100 &&
           b == 100);

    drain(fd);
}

static void test_atomic(int fd)
{
    char buf[CAPACITY];
    char out[CAPACITY];

    memset(buf, 'A', sizeof(buf));
    memset(out, 0, sizeof(out));

    drain(fd);

    ssize_t a = write(fd, buf, CAPACITY - 32);

    char small[64];
    memset(small, 'B', sizeof(small));

    errno = 0;
    ssize_t b = write(fd, small, sizeof(small));
    int err = errno;

    ssize_t c = read(fd, out, sizeof(out));

    printf("atomic write=%zd errno=%d remaining=%zd\n",
           b, err, c);

    result("T07 Atomic write 64 bytes",
           a == CAPACITY - 32 &&
           b == -1 &&
           err == EAGAIN &&
           c == CAPACITY - 32 &&
           memcmp(buf, out, CAPACITY - 32) == 0);

    drain(fd);
}

static void test_seek(int fd)
{
    errno = 0;

    off_t r = lseek(fd, 0, SEEK_SET);
    int err = errno;

    printf("lseek=%lld errno=%d\n",
           (long long)r, err);

    result("T08 Non-seekable device",
           r == -1 && err == ESPIPE);
}

static void test_fault(int fd)
{
    char out[16] = {0};

    drain(fd);

    void *bad = mmap(NULL, 4096, PROT_NONE,
                     MAP_PRIVATE | MAP_ANONYMOUS,
                     -1, 0);

    if (bad == MAP_FAILED) {
        perror("mmap");
        result("T09 EFAULT protection", 0);
        return;
    }

    ssize_t a = write(fd, "HELLO", 5);

    errno = 0;
    ssize_t b = write(fd, bad, 5);
    int write_err = errno;

    errno = 0;
    ssize_t c = read(fd, bad, 5);
    int read_err = errno;

    ssize_t d = read(fd, out, sizeof(out));

    printf("write_errno=%d read_errno=%d\n",
           write_err, read_err);

    result("T09 EFAULT protection",
           a == 5 &&
           b == -1 &&
           write_err == EFAULT &&
           c == -1 &&
           read_err == EFAULT &&
           d == 5 &&
           memcmp(out, "HELLO", 5) == 0);

    munmap(bad, 4096);
    drain(fd);
}

static void test_poll(int fd)
{
    struct pollfd p;
    char buf[CAPACITY];

    memset(buf, 'X', sizeof(buf));

    drain(fd);

    p.fd = fd;
    p.events = POLLIN | POLLOUT;
    p.revents = 0;

    int ok = poll(&p, 1, 0) == 1 &&
             (p.revents & POLLOUT) &&
             !(p.revents & POLLIN);

    printf("empty poll=0x%x\n", p.revents);

    ok = ok && write(fd, "A", 1) == 1;

    p.revents = 0;

    ok = ok &&
         poll(&p, 1, 0) == 1 &&
         (p.revents & POLLIN) &&
         (p.revents & POLLOUT);

    printf("partial poll=0x%x\n", p.revents);

    ok = ok &&
         write(fd, buf, CAPACITY - 1)
             == CAPACITY - 1;

    p.revents = 0;

    ok = ok &&
         poll(&p, 1, 0) == 1 &&
         (p.revents & POLLIN) &&
         !(p.revents & POLLOUT);

    printf("full poll=0x%x\n", p.revents);

    result("T10 Poll readiness", ok);

    drain(fd);
}

static void test_zero(int fd)
{
    char c = 'A';

    drain(fd);

    ssize_t a = write(fd, &c, 0);
    ssize_t b = read(fd, &c, 0);

    result("T11 Zero-length I/O",
           a == 0 && b == 0);
}

static void test_eof(void)
{
    char c;

    int fd = open(DEV0, O_RDONLY | O_NONBLOCK);

    if (fd < 0) {
        perror(DEV0);
        result("T12 EOF without writers", 0);
        return;
    }

    ssize_t n = read(fd, &c, 1);

    printf("EOF read=%zd\n", n);

    result("T12 EOF without writers", n == 0);

    close(fd);
}

int main(void)
{
    setbuf(stdout, NULL);

    printf("====================================\n");
    printf("       LDD FINAL PROJECT - SBPIPE\n");
    printf("       FUNCTIONAL TEST SUITE\n");
    printf("====================================\n");

    int fd0 = open_device(DEV0);
    int fd1 = open_device(DEV1);

    test_fifo(fd0);
    test_independent(fd0, fd1);
    test_empty(fd0);
    test_full(fd0);
    test_wrap(fd0);
    test_partial_write(fd0);
    test_atomic(fd0);
    test_seek(fd0);
    test_fault(fd0);
    test_poll(fd0);
    test_zero(fd0);

    drain(fd0);
    drain(fd1);

    close(fd0);
    close(fd1);

    test_eof();

    printf("====================================\n");
    printf("TOTAL  : %d\n", passed + failed);
    printf("PASSED : %d\n", passed);
    printf("FAILED : %d\n", failed);
    printf("====================================\n");

    return failed == 0 ? 0 : 1;
}
