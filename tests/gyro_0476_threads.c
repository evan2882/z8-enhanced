/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the recorder, Body VR callback and writer on independent threads.
 * All time and file operations are simulated. Run with ThreadSanitizer. */
#include "gyro.h"
#include <assert.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>

enum { CLIPS = 512, MOVIE_FD = 7, DATA_FD = 9 };
#define START (UINT32_MAX - 42u)
static Logger g;
static uint32_t ready;
static uint64_t clock_us;       /* recorder only */
static unsigned published, rows, total, extra, busy; /* writer only */

static uint32_t ticket(unsigned i) { return ((START + i) << 1) | 1u; }
static uint64_t origin(unsigned i) { return (i + 100u) * UINT64_C(100000000); }
static unsigned length(unsigned i) { return 9 + (i * 7919) % 2800; }
static int16_t pitch(unsigned i) { return (int16_t)(100 + 17 * i); }

static void filename(char *s, unsigned i, const char *ext) {
    int n = snprintf(s, 32, "%c:\\DCIM\\100NCZ_8\\DSC_%04u.%s", 'A' + (i & 1), i, ext);
    assert(n > 0 && n < 32);
}

uint32_t nraw_card(void) { return 1; }
uint32_t nraw_standby(void) { return 0; }
int nraw_enabled(void) { return 1; }
int nraw_sync_mode(void) { return 0; }
uint64_t nraw_now(void) { return clock_us; }

int32_t nraw_create(const char *path) {
    char expected[32];
    filename(expected, published, "GCT");
    assert(!busy && !strcmp(path, expected));
    busy = 1;
    rows = 0;
    return DATA_FD;
}

uint32_t nraw_write(int32_t fd, const void *p, uint32_t n, uint32_t *done) {
    char block[NRAW_BLOCK + 1];
    assert(fd == DATA_FD && busy && p == g.dma && n && n <= NRAW_BLOCK);
    sched_yield();
    memcpy(block, p, n);
    block[n] = 0;
    char *next = block;
    if (!rows) {
        char expected[32];
        filename(expected, published, "NEV");
        assert(strstr(block, expected + 17));
        next = strstr(block, "t,gx,gy,gz\n");
        assert(next);
        next += strlen("t,gx,gy,gz\n");
    }
    while (*next) {
        uint64_t us;
        int x, y, z, used;
        assert(sscanf(next, "%" SCNu64 ",%d,%d,%d%n", &us, &x, &y, &z, &used) == 4);
        assert(next[used] == '\n' && us == 11000 + rows * 20000);
        int expected = (int)((pitch(published) * INT64_C(213052887) + 10000000) / 20000000);
        assert(x == expected && y == -expected && z == 0);
        next += used + 1;
        ++rows;
    }
    assert(next == block + n);
    *done = n;
    return 0;
}

uint32_t nraw_close(int32_t fd) {
    assert(busy && fd == DATA_FD);
    busy = 0;
    return 0;
}

int nraw_publish(const Take *t, const char *stage, const char *dest) {
    char expected[32];
    assert(!busy && LOAD(&t->closed) && t->token == ticket(published));
    filename(expected, published, "GCT");
    assert(!strcmp(expected, stage));
    filename(expected, published, "GCSV");
    assert(!strcmp(expected, dest));
    unsigned count = length(published);
    /* One optional completion may race the file close. No mixed samples. */
    assert(rows == count - 1 || rows == count);
    extra += rows == count;
    total += rows;
    ++published;
    return 1;
}

static void *recorder(void *ignored) {
    (void)ignored;
    for (unsigned i = 0; i < CLIPS; ++i) {
        while (START + i - LOAD(&g.consumed) >= NRAW_TAKES) sched_yield();
        char name[32];
        filename(name, i, "NEV");
        clock_us = origin(i);
        gyro_opened(&g, name, MOVIE_FD);
        assert(LOAD(&g.active) == ticket(i));
        while (LOAD(&ready) != i + 1) sched_yield();
        clock_us += 1000 + (length(i) + 1) * 20000;
        gyro_closed(&g, MOVIE_FD, 0);
    }
    return NULL;
}

static void *sensor(void *ignored) {
    (void)ignored;
    for (unsigned i = 0; i < CLIPS; ++i) {
        uint32_t tag = ticket(i);
        while (LOAD(&g.active) != tag) sched_yield();
        unsigned count = length(i);
        for (unsigned j = 0; j <= count; ++j) {
            while (LOAD(&g.head) - LOAD(&g.tail) >= NRAW_RING - 1) sched_yield();
            if (j == count) {
                SAVE(&ready, i + 1);
                if (i & 1) sched_yield();
            }
            gyro_sample(&g, tag, origin(i) + 1000 + j * 20000, pitch(i), -pitch(i), 0);
        }
    }
    return NULL;
}

static void *writer(void *ignored) {
    (void)ignored;
    while (published < CLIPS) {
        gyro_step(&g);
        sched_yield();
    }
    return NULL;
}

int main(void) {
    gyro_init(&g);
    g.opened = g.consumed = START;
    g.head = g.tail = g.sequence = UINT32_MAX - 200;
    pthread_t threads[3];
    assert(!pthread_create(&threads[0], NULL, recorder, NULL));
    assert(!pthread_create(&threads[1], NULL, sensor, NULL));
    assert(!pthread_create(&threads[2], NULL, writer, NULL));
    for (unsigned i = 0; i < 3; ++i) assert(!pthread_join(threads[i], NULL));
    assert(!g.active && !g.refused && !g.dropped && !busy && g.consumed == g.opened);
    assert(g.head - g.tail <= 1);
    printf("%u clips, %u rows, %u concurrent final samples included, no drops\n",
           published, total, extra);
}
