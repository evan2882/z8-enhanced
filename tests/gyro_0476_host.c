/* SPDX-License-Identifier: GPL-3.0-only */
#include "gyro.h"
#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* In-memory fault injector. Never opens a host path or reads a device. */
static Logger g;
static char movie[32] = "A:\\DCIM\\100NCZ_8\\DSC_0896.NEV";
static char text[16 * 1024 * 1024], note[1300];
static unsigned open_fd, blocks, renames, fail_open, fail_write, fail_close, workers;
static uint32_t card, power;
static int enabled;
static int og_2997;
static uint64_t us;
static size_t size;
static int inject;

uint32_t nraw_card(void) { return card; }
uint32_t nraw_standby(void) { return power; }
int nraw_enabled(void) { return enabled; }
int nraw_sync_mode(void) { return og_2997; }
uint64_t nraw_now(void) { return us; }

int32_t nraw_create(const char *path) {
    assert(!open_fd && workers && enabled);
    assert(strlen(path) == 29);
    if (!strcmp(path + 26, "GCT")) {
        if (fail_open) return fail_open == 1 ? -1 : NRAW_BAD_FD;
        size = 0;
        open_fd = 41;
    } else {
        assert(!strcmp(path + 26, "GYR"));
        open_fd = 42;
    }
    return (int32_t)open_fd;
}

uint32_t nraw_write(int32_t fd, const void *p, uint32_t n, uint32_t *done) {
    assert(workers && open_fd == (unsigned)fd && n <= NRAW_BLOCK && n > 0);
    assert(p == g.dma && ((uintptr_t)p % 64) == 0);
    assert(((const char *)p)[n - 1] == '\n');
    *done = n;
    if (fd == 42) {
        assert(n < sizeof(note));
        memcpy(note, p, n);
        note[n] = 0;
        return 0;
    }
    assert(fd == 41 && size + n < sizeof(text));
    if (fail_write) {
        if (fail_write == 1) *done = n - 1;
        if (fail_write == 2) *done = 0;
        if (fail_write == 3) *done = n + 1;
        return fail_write == 4 ? 2 : 0;
    }
    if (inject) {
        /* Simulate the recorder continuing during a slow worker write. */
        inject = 0;
        for (int i = 0; i < 300; ++i) {
            us += 20000;
            gyro_sample(&g, LOAD(&g.active), us, -8, 3, 11);
        }
        gyro_closed(&g, 99, 0);
    }
    ++blocks;
    memcpy(text + size, p, n);
    size += n;
    text[size] = 0;
    return 0;
}

uint32_t nraw_close(int32_t fd) {
    assert(workers && open_fd == (unsigned)fd);
    open_fd = 0;
    return fail_close && fd == 41 ? 1 : 0;
}

int nraw_publish(const Take *t, const char *stage, const char *dest) {
    assert(!open_fd && workers && t->closed && !t->close_rc);
    assert(t->card == card && t->standby == power && enabled);
    assert(!strncmp(stage, dest, 26) && !strcmp(stage + 26, "GCT") && !strcmp(dest + 26, "GCSV"));
    assert(!strncmp(text, "GYROFLOW IMU LOG\n", 17));
    ++renames;
    return 1;
}

static void visit(void) {
    workers = 1;
    gyro_step(&g);
    workers = 0;
}

static void drain(void) {
    for (unsigned i = 0; i < 256 && g.consumed != g.opened; ++i) visit();
    assert(!g.active && g.consumed == g.opened && g.head == g.tail && !open_fd);
}

static void fresh(void) {
    memset(&g, 0xa5, sizeof g);
    gyro_init(&g);
    note[0] = text[0] = 0;
    size = renames = open_fd = blocks = 0;
    fail_open = fail_write = fail_close = inject = 0;
    enabled = 1;
    og_2997 = 0;
    card = power = 1;
    us = 10000000000ull;
}

static void samples(unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        us += 20000;
        gyro_sample(&g, g.active, us, 32767, -32768, (int16_t)(i % 100));
    }
}

static unsigned rows(unsigned period) {
    char *p = strstr(text, "t,gx,gy,gz\n");
    assert(p);
    p += strlen("t,gx,gy,gz\n");
    unsigned count = 0;
    uint64_t last = 0;
    while (*p) {
        char *end;
        uint64_t ts = strtoull(p, &end, 10);
        assert(ts > last && *end == ',');
        if (period && count) assert(ts - last == period);
        last = ts;
        p = end + 1;
        for (int i = 0; i < 3; ++i) {
            long val = strtol(p, &end, 10);
            assert(end != p && *end == (i == 2 ? '\n' : ','));
            assert(val >= -3491000 && val <= 3491000);
            p = end + 1;
        }
        ++count;
    }
    return count;
}

static void names(void) {
    fresh();
    for (size_t i = 0; i < strlen(movie); ++i) {
        char *short_name = malloc(i + 1);
        memcpy(short_name, movie, i);
        short_name[i] = 0;
        gyro_opened(&g, short_name, 99);
        free(short_name);
        assert(!g.active);
    }
    gyro_opened(&g, NULL, 99);
    gyro_opened(&g, movie, -1);
    gyro_opened(&g, movie, NRAW_BAD_FD);
    gyro_opened(&g, "B:/DCIM/100NCZ_8/DSC_0896.NEV.tmp", 99);
    gyro_opened(&g, "C:/DCIM/100NCZ_8/DSC_0896.NEV", 99);
    gyro_opened(&g, "A:/DCIM/100NCZ_8/DSC_08,6.NEV", 99);
    assert(!g.active);
    gyro_opened(&g, "b:/dcim/101NCZ_8/_FP12345.nev", 0);
    assert(g.active && !strcmp(g.take[0].path, "B:\\dcim\\101NCZ_8\\_FP12345.nev"));
    gyro_opened(&g, movie, 99);
    gyro_closed(&g, 99, 0);
    assert(g.active && g.refused == 1);
    gyro_closed(&g, 0, 0);
    drain();
    assert(!renames && strstr(note, "replies=0\n"));
}

static void rollover(void) {
    fresh();
    g.head = g.tail = UINT32_MAX - 2;
    g.opened = g.consumed = UINT32_MAX - 1;
    g.sequence = UINT32_MAX - 2;
    uint32_t stale = 0;
    for (int i = 0; i < 4; ++i) {
        gyro_opened(&g, movie, 99);
        assert(g.active != 0);
        gyro_sample(&g, stale, us, 0, 0, 0);
        stale = g.active;
        samples(11);
        gyro_closed(&g, 99, 0);
    }
    gyro_opened(&g, movie, 99);
    assert(!g.active && g.refused == 1);
    drain();
    assert(renames == 4 && rows(20000) == 10 && !note[0]);
}

static void errors(void) {
    for (unsigned i = 1; i <= 7; ++i) {
        fresh();
        if (i <= 2) fail_open = i;
        else if (i <= 6) fail_write = i - 2;
        else fail_close = 1;
        gyro_opened(&g, movie, 99);
        samples(12);
        gyro_closed(&g, 99, 0);
        drain();
        assert(!renames && strstr(note, i <= 2 ? "error=1\n" : i <= 6 ? "error=2\n" : "error=3\n"));
    }
    fresh();
    gyro_opened(&g, movie, 99);
    samples(2);
    gyro_closed(&g, 99, 0);
    drain();
    assert(!renames && strstr(note, "valid_intervals=1\n"));
    fresh();
    gyro_opened(&g, movie, 99);
    samples(6);
    ++card;
    gyro_opened(&g, movie, 77);
    samples(9);
    gyro_closed(&g, 77, 0);
    drain();
    assert(renames == 1 && rows(20000) == 8);
    fresh();
    gyro_opened(&g, movie, 99);
    samples(1800);
    visit();
    assert(open_fd == 41 && !renames);
    enabled = 0;
    visit();
    gyro_closed(&g, 99, 0);
    drain();
    assert(!renames && !note[0]);
}

static void timing(void) {
    fresh();
    gyro_opened(&g, movie, 99);
    gyro_sample(&g, g.active, us - 1000, 5, 6, 7);
    const unsigned pair[] = {1000, 2000, 200000, 200001, 1999, 0, 20000, 20000};
    for (unsigned i = 0; i < sizeof(pair)/sizeof(*pair); ++i) {
        us += pair[i];
        gyro_sample(&g, g.active, us, INT16_MIN, 0, INT16_MAX);
    }
    gyro_closed(&g, 99, 0);
    drain();
    assert(renames == 1 && rows(0) == 3);
    assert(strstr(note, "invalid_time=1\n") && strstr(note, "gaps=2\n"));
    assert(strstr(text, "\n2000,-") && strstr(text, "\n103000,-"));
}

static void congestion(void) {
    fresh();
    gyro_opened(&g, movie, 99);
    samples(NRAW_RING + 2);
    assert(g.dropped == 2 && !blocks);
    visit();
    samples(9);
    gyro_closed(&g, 99, 0);
    drain();
    assert(rows(0) == NRAW_RING + 6 + 1);
    assert(strstr(note, "overflow=2\n") && strstr(note, "gaps=1\n"));
    fresh();
    gyro_opened(&g, movie, 99);
    samples(1500);
    inject = 1;
    visit();
    assert(!inject && !g.active);
    drain();
    assert(renames == 1 && rows(20000) == 1799);
}

/* Sweep all admitted intervals. A late first observation exercises 20-digit
 * timestamps. Use all signed 16-bit roll values and extreme pitch and yaw. */
static void precision(void) {
    fresh();
    uint64_t start = us;
    gyro_opened(&g, movie, 99);
    uint64_t first = us = UINT64_MAX - UINT64_C(25000000000);
    gyro_sample(&g, g.active, us, 0, 0, 0);
    for (unsigned dt = 2000; dt <= 200000; ++dt) {
        us += dt;
        gyro_sample(&g, g.active, us, INT16_MIN, dt < 4000 ? INT16_MIN : INT16_MAX,
                    (int)(dt % 65536) - 32768);
        if (!(dt % 40)) visit();
    }
    gyro_closed(&g, 99, 0);
    drain();
    assert(renames == 1 && !note[0] && !g.dropped && rows(0) == 198001);
    const char *columns = "t,gx,gy,gz\n";
    const char *p = strstr(text, columns) + strlen(columns);
    double worst = 0;
    size_t longest = 0;
    uint64_t last = first;
    for (unsigned dt = 2000; dt <= 200000; ++dt) {
        char *end;
        const char *line = p;
        uint64_t t = strtoull(p, &end, 10);
        assert(t == last - start + dt / 2 && *end == ',');
        last += dt;
        int counts[] = {-32768, dt < 4000 ? -32768 : 32767, (int)(dt % 65536) - 32768};
        for (unsigned i = 0; i < 3; ++i) {
            p = end + 1;
            long v = strtol(p, &end, 10);
            assert(p != end && *end == (i == 2 ? '\n' : ','));
            /* Independent floating-point reference for the provisional gain. */
            double exact = counts[i] * (3.141592653589793 / (180 * 8192)) * 1e6 / dt;
            double err = v * 1e-5 - exact;
            if (err < 0) err = -err;
            if (err > worst) worst = err;
        }
        p = end + 1;
        if ((size_t)(p - line) > longest) longest = p - line;
    }
    assert(!*p && longest == 48 && worst < 0.00000504);
    printf("198001 durations, %zu-byte maximum row, %.10g rad/s peak error\n", longest, worst);
}

static void alignment(void) {
    /* Change the first request phase, cadence, clip length, and sequence
     * continuity. The selection uses physical timestamps, never row 11. */
    for (unsigned k = 0; k < 8; ++k) {
        fresh();
        og_2997 = k != 0;
        g.head = g.tail = UINT32_MAX - 5u;
        g.sequence = UINT32_MAX - 3u;
        gyro_opened(&g, movie, 99);
        og_2997 = !og_2997; /* capture the format once at NEV open */
        unsigned count = k == 4 ? 12 : (k == 7 ? 1300 : 32);
        unsigned first = k == 2 ? 64000 : k == 6 ? 100000 : 30000;
        unsigned step = k == 3 ? 20000 : 33367;
        for (unsigned i = 0; i < count; ++i) {
            us += i ? step : first;
            if (k == 5 && i == 4) ++g.sequence;
            gyro_sample(&g, g.active, us, i, 4, -8);
            visit();
        }
        gyro_closed(&g, 99, 0);
        drain();
        assert(renames == 1 && strstr(text, "orientation,yxz\n"));
        if (k == 1 || k == 2 || k == 7) {
            unsigned skip = k == 2 ? 9 : 10;
            char header[100];
            snprintf(header, sizeof header, "sync,estimated_2997\norigin_us,%u\n",
                     first + skip * step + step / 2);
            assert(strstr(text, header) && strstr(text, "t,gx,gy,gz\n0,"));
            char *data = strstr(text, "t,gx,gy,gz\n") + strlen("t,gx,gy,gz\n");
            for (unsigned j = 0; j < count - skip - 1; ++j) {
                assert(*data && strtoull(data, NULL, 10) == j * step);
                data = strchr(data, '\n') + 1;
            }
            assert(!*data && !note[0]);
        } else {
            assert(strstr(text, "sync,NEV_open\n") && !strstr(text, "origin_us,"));
            assert(rows(0) == count - 1 - (k == 5));
            if (k == 5) assert(strstr(note, "gaps=1\n"));
        }
    }
}

static void long_take(void) {
    fresh();
    gyro_opened(&g, movie, 99);
    for (unsigned i = 0; i < 7200; ++i) {
        samples(50);
        visit();
    }
    assert(blocks && !renames && !g.dropped && g.active);
    gyro_closed(&g, 99, 0);
    drain();
    assert(renames == 1 && rows(20000) == 359999 && !note[0]);
    printf("Two hours at 50 Hz: %u rows, %zu bytes, %u blocks, %u drops\n",
           rows(20000), size, blocks, g.dropped);
}

int main(void) {
    names(); rollover(); timing(); errors(); congestion(); precision(); alignment(); long_take();
    printf("Host tests passed. Logger uses %zu bytes plus alignment.\n", sizeof(Logger));
}
