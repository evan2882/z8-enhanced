/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_NRAW_GYRO_H
#define Z8_NRAW_GYRO_H

#include <stdint.h>
#include <stddef.h>

#define LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define SAVE(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
/* Balance the two producers. Keep the existing 4096-byte write ceiling. */
#define NRAW_RING 2048u
#define NRAW_DRAIN 512u
#define NRAW_TAKES 4u
#define NRAW_BLOCK 4096u
#define NRAW_PAIR 4096u
#define NRAW_BAD_FD 0x7fff0000

/* Only the Type-3 completion task publishes samples. No read of a Take is
 * required in that task. A token protects the last in-flight publication
 * when the file closes or another take starts on a different CPU. */
typedef struct {
    uint64_t us;
    uint32_t token, sequence;
    int16_t pitch, yaw, roll;
} Motion;

enum { SYNC_OPEN, SYNC_2997, SYNC_11988 };

/* Serialized by the existing native file lock. The writer observes immutable
 * open fields after "opened", and immutable end fields after "closed". */
typedef struct {
    uint64_t start, stop;
    int32_t movie;
    uint32_t token, card, standby, dropped_start, sync_mode;
    uint32_t trial, estimate, independent; /* worker only after open, before the first drain */
    char path[32];
    uint32_t end, dropped_end, close_rc, closed;
} Take;

typedef struct {
    uint8_t *data;
    uint32_t length;
} Buffer;

typedef struct {
    int32_t history[3], sign;
    uint32_t rise, fall, width, index;
} Turn;

typedef struct {
    uint64_t prev, high, origin;
    uint32_t seq, replies, rows, invalid, gaps;
    uint32_t near_limit[3];
    int32_t fd;
    uint32_t error;
    Buffer raw, extra;
    Turn turn[3];
    uint32_t continuous, changed, pending, extra_error;
    int32_t extra_fd;
    uint32_t raw_rows, raw_status;
} Output;

/* One persistent one-shot alarm. Only the worker starts a chain. A
 * callback releases owner after its last use, or hands off to the next
 * callback. No handle, name or path is accessed from the timer. */
typedef struct {
    uint64_t frame_us, sample_us, service_us;
    uint32_t frame_token, owner, in_frame;
    int32_t id;
    uint32_t checked, permitted, attempted;
    uint64_t deadline3, armed_us, previous;
    uint32_t started, slips, recover_token;
    uint64_t resume_after, window_start;
    uint32_t window_restarts, restarts;
    /* IRQ counters published to the worker for a compact end-of-take report. */
    uint32_t posts, retries, reason, peak_delay;
    uint64_t delay_total;
    uint32_t delay_count;
} RateClock;

/* Single producer in the posture task. A request is odd while armed,
 * even while the task owns the sensor, and zero after release. */
enum { RAW_RING = 1024, FIFO_BATCH = 24 };
enum { RAW_IDLE, RAW_NO_TASK, RAW_VARIANT, RAW_BUS, RAW_ID, RAW_CONFIG,
       RAW_WARMUP, RAW_LIVE, RAW_INVALID, RAW_FULL, RAW_RESTORE, RAW_BUSY, RAW_LATE,
       RAW_BACKLOG, RAW_PACKET, RAW_CLOCK };
typedef struct {
    uint64_t us;
    int32_t axis[3]; /* Four-packet sum or 4x single direct sample. */
} Reading;
typedef struct {
    uint32_t gate, token, head, tail, status, identity, config, restored;
    uint32_t card, standby, handle, little, powered, cancel;
    uint64_t ready, due3, poll, next, check, anchor;
    /* fifo = 0 for direct reads, 1 while owned, 2 after verified cleanup. */
    uint32_t fifo, format, packets, backlog, slow, peak_us, phase_error, wait_flags;
    uint8_t burst[8 * FIFO_BATCH];
    Reading ring[RAW_RING];
} Posture;

typedef struct {
    uint32_t active, opened, consumed, refused;
    uint32_t head, tail, sequence, dropped;
    uint32_t observed;
    RateClock clock;
    Take take[NRAW_TAKES];
    Output out;
    Posture imu;
    _Alignas(64) uint8_t dma[2 * NRAW_PAIR];
    Motion samples[NRAW_RING];
} Logger;

_Static_assert(sizeof(Logger) + 63 <= 104 * 1024, "heap limit");
_Static_assert((NRAW_RING & (NRAW_RING - 1u)) == 0, "power of two");
_Static_assert((NRAW_TAKES & (NRAW_TAKES - 1u)) == 0, "power of two");

/* Platform services. No display, settings, VR or recording control calls. */
uint64_t nraw_now(void);
uint32_t nraw_card(void);
uint32_t nraw_standby(void);
int nraw_enabled(void);
int nraw_sync_mode(void);
int32_t nraw_create(const char *name);
uint32_t nraw_write(int32_t fd, const void *p, uint32_t n, uint32_t *done);
uint32_t nraw_close(int32_t fd);
int nraw_publish(const Take *t, const char *stage, const char *dest);

void gyro_init(Logger *g);
void gyro_opened(Logger *g, const char *path, int32_t fd);
void gyro_closed(Logger *g, int32_t fd, uint32_t result);
void gyro_sample(Logger *g, uint32_t token, uint64_t us, int16_t pitch, int16_t yaw, int16_t roll);
void gyro_step(Logger *g);
#endif
