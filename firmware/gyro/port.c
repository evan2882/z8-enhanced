/* SPDX-License-Identifier: GPL-3.0-only */
/* C3.11, 04.99.g9 with the 04.98 Open Gate video path. Original calls and
 * both continuations of the frame scheduler are checked at build time. */
#include "gyro.h"
#include "z8_nf_shared.h"

extern int32_t real_open(const char *, uint32_t, uint32_t, uint32_t);
extern uint32_t real_close(int32_t);
extern void real_history(const void *);
extern void real_config_tick(void);
extern void *camera_allocate(uint32_t size, uint32_t pool);
extern void camera_time(uint64_t *us);
extern int32_t camera_open(const char *, uint32_t, uint32_t);
extern uint32_t camera_write(int32_t, const void *, uint32_t, uint32_t *, void *);
extern uint32_t camera_close(int32_t);
extern void camera_lock(void *);
extern void camera_unlock(void *);
extern uint32_t locked_rename(const char *, const char *);

#define REGISTER(type, addr) ((volatile const type *)(uintptr_t)(addr))
#define RX UINT64_C(0xA03B8B040)
#define FILE_LOCK ((void *)(uintptr_t)UINT64_C(0xA02E81DD8))
#define TIME_RING REGISTER(uint64_t, UINT64_C(0xA03B92810))
#define NEXT_TIME REGISTER(uint8_t, UINT64_C(0xA03B92A38))
#define FORMAT REGISTER(uint32_t, UINT64_C(0xA03D5C014))
#define OPEN_GATE REGISTER(uint8_t, UINT64_C(0xA03D5C02B))
#define FRAME_SIZE REGISTER(uint32_t, UINT64_C(0xA03D5C274))
#define FRAME_RATE REGISTER(uint32_t, UINT64_C(0xA03D5C27C))
#define VR_PENDING REGISTER(uint8_t, UINT64_C(0xA045A4EB8))
#define VR_STATE REGISTER(uint32_t, UINT64_C(0xA03B934E0))
#define VR_QUEUE REGISTER(uint32_t, UINT64_C(0xA03B934B0))
#define VR_COMPLETE REGISTER(uint32_t, UINT64_C(0xA03B91804))
#define VR_BUSY REGISTER(uint8_t, UINT64_C(0xA03B9180C))
#define CARD_IO ((volatile uint32_t *)(uintptr_t)Z8_NF_PB_IO_INFLIGHT_VA)
#define ROOT ((Root *)(uintptr_t)Z8_NF_NRAW_LOGGER_VA)
#define READY UINT32_C(0x31525947)
#define DISABLED UINT32_C(0x21465947)

typedef struct {
    Logger *logger;
    uint32_t marker, bytes;
} Root;
_Static_assert(sizeof(Root) == 16 && Z8_NF_NRAW_LOGGER_VA + sizeof(Root) <=
               Z8_NF_REGISTRY_ROOT_VA, "shared RAM layout");

static inline Logger *state(void) {
    if (LOAD(&ROOT->marker) != READY || ROOT->bytes != sizeof(Logger)) return NULL;
    return ROOT->logger;
}

uint32_t nraw_card(void) {
    return LOAD(&z8_nf_ctrl()->card_change_seen);
}
uint32_t nraw_standby(void) {
    return LOAD(REGISTER(uint32_t, Z8_NF_STANDBY_EPOCH_VA));
}
int nraw_enabled(void) {
    const volatile Z8NfControlState *s = z8_nf_ctrl();
    return !z8_nf_is_safe_bypass() && LOAD(&s->boot_phase) == Z8_NF_BOOT_ACTIVE &&
           !(LOAD(&s->save_dirty_mask) & Z8_NF_ACT_REPROBE) &&
           !LOAD(REGISTER(uint32_t, Z8_NF_STANDBY_QUIESCE_VA));
}

/* Same banked format fields used by 04.76's half_og macro, plus rate. */
int nraw_sync_mode(void) {
    if (*FORMAT != 6 || *OPEN_GATE != 1 || *FRAME_SIZE != 4) return SYNC_OPEN;
    uint32_t code = *FRAME_RATE;
    return code == 4 ? SYNC_2997 : code == 0 ? SYNC_11988 : SYNC_OPEN;
}

/* Nikon's one-shot alarm API. An alarm consumes one ID only after an
 * explicit opt-in and a live stream. Never borrow the camera's VR timer.
 * 40177094 copies these three words. 401775ac passes context to callback. */
typedef struct {
    uint64_t attributes;
    Logger *context;
    void (*callback)(Logger *);
} AlarmConfig;
_Static_assert(sizeof(AlarmConfig) == 24, "alarm ABI");
extern int32_t alarm_create(const AlarmConfig *);
extern int32_t alarm_start_task(int32_t id, uint32_t delay);
extern int32_t alarm_start_irq(int32_t id, uint32_t delay);
extern uint32_t real_frame(const uint32_t *, void *);
extern void real_notify(void);
extern uint32_t vr_expired(void);

#define VR_ENABLED REGISTER(uint32_t, UINT64_C(0xA0298205C))
#define VR_ROUTE REGISTER(uint32_t, UINT64_C(0xA045A58E0))
#define VR_TIMERS REGISTER(uint32_t, UINT64_C(0xA045B6FA4))
#define VR_RECEIVER REGISTER(uint64_t, UINT64_C(0xA045B6DE0))
#define VR_TARGET UINT64_C(0x4106B2C4)
#define LV_STATE REGISTER(uint32_t, UINT64_C(0xA03BC1EA4))

/* Observe a live period event including routes where the original
 * notification is rate-limited. Always run the complete frame update. */
uint32_t nraw_frame_hook(const uint32_t *event, void *callback) {
    Logger *g = state();
    uint32_t token = g ? LOAD(&g->active) : 0;
    if (!token) return real_frame(event, callback);
    RateClock *a = &g->clock;
    __atomic_fetch_add(&a->in_frame, 1u, __ATOMIC_ACQ_REL);
    if (event[0] == 0 && event[4] >= 8000 && event[4] <= 42000) {
        SAVE(&a->frame_us, nraw_now());
        SAVE(&a->frame_token, token);
    } else SAVE(&a->frame_token, 0u);
    uint32_t rc = real_frame(event, callback);
    __atomic_fetch_sub(&a->in_frame, 1u, __ATOMIC_RELEASE);
    return rc;
}

static int eligible(const Logger *g, uint32_t token, uint64_t now) {
    const RateClock *a = &g->clock;
    const Take *t = &g->take[(token >> 1) % NRAW_TAKES];
    return token && token == LOAD(&g->active) && token == LOAD(&g->observed) &&
           token == LOAD(&a->permitted) &&
           token == LOAD(&a->frame_token) && now - LOAD(&a->frame_us) <= 100000 &&
           nraw_enabled() && nraw_card() == LOAD(&t->card) &&
           nraw_standby() == LOAD(&t->standby) && *FORMAT == 6 &&
           *LV_STATE == 9 && *VR_ENABLED == 1 && *VR_ROUTE - 1u < 3 &&
           !*VR_TIMERS && *VR_RECEIVER == VR_TARGET &&
           LOAD(&g->head) - LOAD(&g->tail) < NRAW_RING - NRAW_DRAIN;
}

/* Only the two ordinary frame notices share this gate. Keep native setup,
 * special notifications, the independent Nikon timer and all completions.
 * The short lease expires even if our alarm never fires again. */
void nraw_notify_hook(void) {
    Logger *g = state();
    uint32_t token = g ? LOAD(&g->clock.owner) : 0;
    if (token && token == LOAD(&g->active) && LOAD(&g->clock.in_frame)) {
        uint64_t now = nraw_now(), service = LOAD(&g->clock.service_us);
        if (service && now - service <= 11000 && now - LOAD(&g->clock.sample_us) <= 15000 &&
            eligible(g, token, now) && token == LOAD(&g->clock.owner)) return;
    }
    real_notify();
}

static int settled(const Logger *g, uint64_t sample) {
    uint32_t done = LOAD(VR_COMPLETE);
    uint8_t idx = LOAD(NEXT_TIME);
    return sample && TIME_RING[(idx - 1u) & 7u] == sample &&
           !*VR_PENDING && *VR_STATE == 2 && VR_QUEUE[0] == VR_QUEUE[1] &&
           !*VR_BUSY && VR_COMPLETE[1] == done && LOAD(VR_COMPLETE) == done &&
           LOAD(NEXT_TIME) == idx && sample == LOAD(&g->clock.sample_us);
}

/* A wake in the kernel's alarm callback is delay+1 ticks away. Schedule
 * timer notifications on a 25/3 ms grid. The request timestamp is later
 * than the notification by a variable dispatcher delay. Charging this delay
 * again on every wake led to repeated extra ticks on the g3 timing model.
 * Never allow two outstanding requests or post catch-up bursts. */
enum {
    STOP_CONTEXT = 1, STOP_GRANULARITY, STOP_LATE, STOP_BUSY, STOP_ARM,
    STOP_SHORT, STOP_RACE, STOP_LIMIT, STOP_NO_ID
};

static void alarm_tick(Logger *g) {
    if (!g || state() != g) return;
    RateClock *a = &g->clock;
    uint32_t token = LOAD(&a->owner);
    if (!token) return;
    uint64_t now = nraw_now(), sample = LOAD(&a->sample_us);
    uint64_t service = LOAD(&a->service_us);
    uint32_t reason = STOP_CONTEXT, ticks;
    if (!eligible(g, token, now) || (vr_expired() & 1u)) goto stop;
    if (!a->started) {
        reason = STOP_GRANULARITY;
        if (now - a->armed_us < 6500 || now - a->armed_us > 9500) goto stop;
        a->started = 1;
        a->deadline3 = now * 3;
    }
    if (now - a->armed_us > 11500 || now - sample > 55000) {
        reason = STOP_LATE;
        goto pause;
    }

    /* For an observed completion belonging to this alarm cycle, measure
     * spacing from the previous post. Bound the credit for queue latency.
     * On entry from native timing, wait from the request itself. */
    int owned = service && sample >= service && sample - service <= 2500;
    if (LOAD(&a->in_frame) || !settled(g, sample) || sample == a->previous ||
        (service && now - service < 7500) || now - sample < (owned ? 5500u : 7500u)) {
        if (++a->slips > 3) {
            reason = STOP_BUSY;
            goto pause;
        }
        SAVE(&a->retries, LOAD(&a->retries) + 1);
        ticks = 1;
        goto arm;
    }
    if (service && (sample <= a->previous || sample - a->previous < 6200)) {
        reason = STOP_SHORT;
        goto pause;
    }
    if (service && sample >= service) {
        uint32_t delay = (uint32_t)(sample - service);
        SAVE(&a->delay_total, LOAD(&a->delay_total) + delay);
        SAVE(&a->delay_count, LOAD(&a->delay_count) + 1);
        if (delay > LOAD(&a->peak_delay)) SAVE(&a->peak_delay, delay);
    }
    SAVE(&a->service_us, now);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!eligible(g, token, now)) goto stop;
    if (LOAD(&a->in_frame) || !settled(g, sample)) {
        reason = STOP_RACE;
        goto pause;
    }
    a->slips = 0;
    a->previous = sample;
    real_notify();
    SAVE(&a->posts, LOAD(&a->posts) + 1);
    /* Retain the phase through a short retry. After a long interruption
     * restart the grid instead of trying to recover elapsed samples. */
    if (now * 3 > a->deadline3 + 6000) a->deadline3 = now * 3;
    a->deadline3 += 25000;
    uint64_t remaining = a->deadline3 - now * 3;
    ticks = (uint32_t)((remaining + 1500) / 3000);
    if (ticks < 8) ticks = 8;
    if (ticks > 9) ticks = 9;
arm:
    a->armed_us = now;
    if (token != LOAD(&g->active)) goto stop;
    if (!alarm_start_irq(a->id, ticks - 1)) return;
    reason = STOP_ARM;
    goto stop;
pause:
    /* Release the native gate. Restart only from the worker after a new
     * frame AND a new completed native request beyond the cooldown. */
    a->resume_after = now + 20000;
    a->recover_token = token;
stop:
    if (token == LOAD(&g->active)) SAVE(&a->reason, reason);
    SAVE(&a->service_us, 0);
    SAVE(&a->owner, 0u);
}

/* The worker owns tail. Published entries remain immutable until it
 * advances tail. Leave a verified full-rate stream entirely frame-driven. */
static int full_rate(const Logger *g, uint32_t token) {
    uint32_t head = LOAD(&g->head);
    if (head - LOAD(&g->tail) < 6) return 0;
    uint64_t first = 0, last = 0;
    for (uint32_t i = 6; i; --i) {
        const Motion *m = &g->samples[(head - i) % NRAW_RING];
        if (m->token != token || (last && (m->us - last < 6000 || m->us - last > 11000)))
            return 0;
        if (!last) first = m->us;
        last = m->us;
    }
    return last - first >= 40000 && last - first <= 43500;
}

/* Sole task-context starter. An alarm callback publishes its restart
 * fields by releasing owner. No file operations run in alarm context. */
static void start_clock(Logger *g) {
    RateClock *a = &g->clock;
    uint32_t token = LOAD(&g->active);
    if (!token || LOAD(&a->owner) || LOAD(&a->frame_token) != token ||
        LOAD(&g->observed) != token) return;
    Take *t = &g->take[(token >> 1) % NRAW_TAKES];
    if (LOAD(&g->consumed) % NRAW_TAKES != (token >> 1) % NRAW_TAKES ||
        t->token != token || LOAD(&t->closed) || g->out.error) return;
    if (a->checked != token) {
        if (g->out.replies) return; /* header already decided */
        a->checked = token;
        SAVE(&a->permitted, 0u);
        if (t->card != nraw_card() || t->standby != nraw_standby() || !nraw_enabled()) return;
        char path[] = "A:\\GYRO120.ON";
        path[0] = t->path[0];
        int32_t fd = camera_open(path, 0, 0x20);
        if (fd < 0 || fd == NRAW_BAD_FD || camera_close(fd)) return;
        if (token != LOAD(&g->active) || t->card != nraw_card() ||
            t->standby != nraw_standby() || !nraw_enabled()) return;
        a->recover_token = a->window_restarts = a->restarts = 0;
        a->window_start = t->start;
        a->posts = a->retries = a->reason = a->peak_delay = a->delay_count = 0;
        a->delay_total = 0;
        SAVE(&a->permitted, token);
        t->trial = 1;
    }
    if (LOAD(&a->permitted) != token) return;
    int retry = a->attempted == token;
    if (retry && a->recover_token != token) return;
    uint64_t now = nraw_now();
    if (!eligible(g, token, now) || !settled(g, LOAD(&a->sample_us))) return;
    if (retry) {
        if (now < a->resume_after || LOAD(&a->frame_us) < a->resume_after ||
            LOAD(&a->sample_us) < a->resume_after) return;
        if (now - a->window_start >= 2000000) {
            a->window_start = now;
            a->window_restarts = 0;
        }
        if (a->window_restarts >= 3) {
            a->recover_token = 0;
            SAVE(&a->reason, STOP_LIMIT);
            return;
        }
        ++a->window_restarts;
        ++a->restarts;
    } else if (*FRAME_RATE == 0 && *VR_ROUTE == 1 &&
               (now - t->start < 60000 || full_rate(g, token))) return;
    a->recover_token = 0;
    a->attempted = token;
    if (!a->id) {
        const AlarmConfig config = {0, g, alarm_tick};
        int32_t id = alarm_create(&config);
        a->id = id > 0 ? id : -1;
    }
    if (a->id <= 0) {
        SAVE(&a->reason, STOP_NO_ID);
        return;
    }
    if (token != LOAD(&g->active)) return;
    a->previous = 0;
    a->slips = a->started = 0;
    a->armed_us = nraw_now();
    SAVE(&a->service_us, 0);
    SAVE(&a->owner, token);
    if (alarm_start_task(a->id, 7)) {
        SAVE(&a->reason, STOP_ARM);
        SAVE(&a->owner, 0u);
    }
}

/* Only reached for a previously skipped route 2/3 frame. Keep both
 * the 15 ms minimum request spacing and the period check. A late, failed,
 * still-pending or stale reply forfeits the additional opportunity.
 * No direct transport calls, timer changes or writes to Nikon state. */
__attribute__((used)) static int faster_frame(uint64_t now, const uint32_t *event, uint32_t elapsed) {
    uint32_t period = event[4];
    if (elapsed < 15000 || event[0] ||
        !((period >= 16500 && period <= 16900 && *FRAME_RATE == 2) ||
          (period >= 19800 && period <= 20200 && *FRAME_RATE == 3))) return 0;
    Logger *g = state();
    if (!g) return 0;
    uint32_t token = LOAD(&g->active);
    if (!token || token != LOAD(&g->observed) || !nraw_enabled() || *FORMAT != 6) return 0;
    const Take *t = &g->take[(token >> 1) % NRAW_TAKES];
    if (nraw_card() != LOAD(&t->card) || nraw_standby() != LOAD(&t->standby) ||
        LOAD(&g->head) - LOAD(&g->tail) >= NRAW_RING - NRAW_DRAIN) return 0;
    uint32_t done = LOAD(VR_COMPLETE);
    uint8_t idx = LOAD(NEXT_TIME);
    uint64_t last = TIME_RING[(idx - 1u) & 7u];
    return now - last >= 15000 && now - last <= elapsed &&
           !*VR_PENDING && *VR_STATE == 2 && VR_QUEUE[0] == VR_QUEUE[1] &&
           !*VR_BUSY && VR_COMPLETE[1] == done && LOAD(VR_COMPLETE) == done &&
           LOAD(NEXT_TIME) == idx && token == LOAD(&g->active);
}

/* 41086520 replaces B.LO after CMP w8,w9. Native >=30001 us always
 * falls through to the original BL. At this point x19 holds the event
 * and [sp] holds the current 64-bit clock. Both successors treat x0..x17
 * and NZCV as dead. Preserve callee-saved registers, LR and alignment. */
__attribute__((naked)) void nraw_rate_gate(void) {
    __asm__ volatile(
        "b.hs 1f\n"
        "ldr x0, [sp]\n"
        "mov x1, x19\n"
        "mov w2, w8\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl faster_frame\n"
        "ldp x29, x30, [sp], #16\n"
        "cbnz w0, 1f\n"
        "b rate_skip\n"
        "1: b rate_notify\n");
}

uint64_t nraw_now(void) {
    uint64_t us;
    camera_time(&us);
    return us;
}

int32_t nraw_create(const char *path) {
    /* Create new. Never truncate, open an existing file for write, or remove. */
    return camera_open(path, 0x101, 0x20);
}

uint32_t nraw_write(int32_t fd, const void *p, uint32_t n, uint32_t *done) {
    /* 04.76 routes this entry through cardslot/hook_write, including cache
     * clean. Supply the original DMA address for an alternate cached mapping. */
    uintptr_t a = (uintptr_t)p;
    if (a >= UINT64_C(0xC00000000) && a < UINT64_C(0x1000000000)) {
        for (uintptr_t line = a; line < a + n; line += 64)
            __asm__ volatile("dc cvac, %0" : : "r"(line) : "memory");
        __asm__ volatile("dsb sy" : : : "memory");
        a -= UINT64_C(0x400000000);
    }
    return camera_write(fd, (const void *)a, n, done, NULL);
}

uint32_t nraw_close(int32_t fd) {
    return camera_close(fd);
}

/* The wrapper at 0x402dd9fc allows replacing a destination. Keep its
 * exact same file lock across a non-creating lookup and the rename, with
 * only the native inner routines inside. Never call a locking wrapper here.
 * Any result other than an explicit missing file leaves the stage alone. */
int nraw_publish(const Take *t, const char *stage, const char *dest) {
    int ok = 0;
    camera_lock(FILE_LOCK);
    if (nraw_enabled() && t->card == nraw_card() && t->standby == nraw_standby()) {
        int32_t fd = real_open(dest, 0, 0x20, 0);
        if (fd >= 0 && fd != NRAW_BAD_FD) {
            (void)real_close(fd);
        } else if ((uint32_t)fd == UINT32_C(0x80000010) && nraw_enabled() &&
                   t->card == nraw_card() && t->standby == nraw_standby()) {
            ok = locked_rename(stage, dest) == 0;
        }
    }
    camera_unlock(FILE_LOCK);
    return ok;
}

/* 0x408b687c and 0x408b6b18 are tail calls inside the card lock. The
 * special fourth argument differs. Preserve all arguments and return value. */
int32_t nraw_open_hook(const char *path, uint32_t flags, uint32_t attr, uint32_t special) {
    int32_t fd = real_open(path, flags, attr, special);
    if (fd >= 0 && (flags & 0x100u) && (flags & 3u)) {
        Logger *g = state();
        if (g) gyro_opened(g, path, fd);
    }
    return fd;
}

uint32_t nraw_close_hook(int32_t fd) {
    uint32_t rc = real_close(fd);
    Logger *g = state();
    if (g) gyro_closed(g, fd, rc);
    return rc;
}

/* The original history routine advances the request index. Observe the
 * current time first. RX begins eight bytes before the retained D0 slot. */
void nraw_reply_hook(const void *reply) {
    Logger *g = state();
    if (g && (uintptr_t)reply == RX) {
        uint32_t token = LOAD(&g->active);
        if (token) {
            const volatile int16_t *p = (const volatile int16_t *)reply;
            uint64_t us = TIME_RING[*NEXT_TIME & 7u];
            gyro_sample(g, token, us, p[0x3a / 2], p[0x22 / 2], p[0x52 / 2]);
        }
    }
    real_history(reply);
}

/* Posture task only. Nikon selects address 0x1d or 0x68 from a board
 * input at 40c8b284. The existing read at 40c8bd24 requests six bytes
 * at 1f on the latter variant. Never change the stock read or its buffer. */
#define IMU_VARIANT REGISTER(uint8_t, UINT64_C(0xA02E55FC0))
#define IMU_HANDLE REGISTER(uint32_t, UINT64_C(0xA02E55FB0))
typedef struct {
    uint32_t mode, device;
    uint8_t *tx, *rx;
    uint32_t tx_len, rx_len;
} Transfer;
_Static_assert(sizeof(Transfer) == 32 && offsetof(Transfer, rx) == 16, "I2C ABI");
extern int imu_open(uint32_t);
extern int imu_close(uint32_t);
extern int imu_transfer(uint32_t, const Transfer *);
extern int posture_delay(uint32_t);

static int exchange(Posture *q, uint8_t reg, uint8_t *data, uint32_t len) {
    if (*IMU_VARIANT != 1 || *IMU_HANDLE != q->handle) return 0;
    uint8_t tx[2] = {reg, 0};
    Transfer t = {1, 0x68, tx, data, 1, len};
    /* No writes to range, ODR, accelerometer, interrupts or bank. */
    if (!len) {
        if (reg != 0x4e && !(reg == 0x16 && (*data == 0 || *data == 0x80)) &&
            !(reg == 0x5f && (*data == 0 || *data == 0x42)) &&
            !(reg == 0x4b && *data == 2)) return 0;
        tx[1] = *data;
        t.rx = NULL;
        t.tx_len = 2;
    }
    if (imu_open(q->handle)) return 0;
    int result = imu_transfer(q->handle, &t);
    return !imu_close(q->handle) && !result;
}

static int wanted(Logger *g, Posture *q) {
    return LOAD(&g->active) == q->token && !LOAD(&q->cancel) &&
           q->card == nraw_card() && q->standby == nraw_standby() && nraw_enabled();
}

static unsigned probe(Logger *g, Posture *q) {
    if (*IMU_VARIANT != 1) return RAW_VARIANT;
    uint32_t handle = *IMU_HANDLE;
    if (handle >> 16 >= 4 || (handle & 0xffff) != 0x80) return RAW_BUS;
    q->handle = handle;
    uint8_t id[2], cfg[4], fifo;
    if (!exchange(q, 0x75, id, 2)) return RAW_BUS;
    SAVE(&q->identity, id[0]);
    if (id[0] != 0x42 || id[1] != 0) return RAW_ID;
    if (!exchange(q, 0x4c, cfg, 4) || !exchange(q, 0x16, &fifo, 1)) return RAW_BUS;
    SAVE(&q->config, (uint32_t)cfg[2] | ((uint32_t)cfg[3] << 8));
    /* DS-000292. Require active LN accel, default 2000 dps / 1 kHz
     * gyro setup and bypassed FIFO. Refuse standby and unknown modes. */
    if ((cfg[2] & ~0x2c) != 3 || ((cfg[2] & 12) && (cfg[2] & 12) != 12) ||
        cfg[3] != 6 || (fifo & 0xc0)) return RAW_CONFIG;
    q->little = !(cfg[0] & 16);
    if (!wanted(g, q)) return RAW_NO_TASK;
    if (!(cfg[2] & 12)) {
        uint8_t on = cfg[2] | 12;
        q->powered = 1;
        int ok = exchange(q, 0x4e, &on, 0);
        q->ready = nraw_now() + 60000;
        /* Also observe the quiet interval on an uncertain write. */
        posture_delay(1);
        if (!ok) return RAW_BUS;
    } else q->ready = nraw_now();
    q->format = cfg[0];
    q->poll = q->ready;
    q->check = 0;
    return RAW_WARMUP;
}

/* The 0x40d2d654 wrapper discards the kernel sleep result. Its return
 * value is the context query at 0x40183490, not a transfer error. */
static int put_reg(Posture *q, uint8_t reg, uint8_t value) {
    return exchange(q, reg, &value, 0);
}

static int matches(Posture *q, uint8_t reg, uint8_t value) {
    uint8_t actual;
    return exchange(q, reg, &actual, 1) && actual == value;
}

/* Restore only a register we still recognize. This also handles a write
 * that reached the device but returned a transport error. */
static int undo(Posture *q, uint8_t reg, uint8_t old, uint8_t ours) {
    uint8_t v;
    return exchange(q, reg, &v, 1) && (v == old ||
           (v == ours && put_reg(q, reg, old) && matches(q, reg, old)));
}

static void release_sensor(Posture *q) {
    if (q->powered && nraw_now() < q->ready) return;
    if (q->powered || LOAD(&q->fifo)) {
        int bank = matches(q, 0x76, 0);
        if (LOAD(&q->fifo)) {
            uint8_t count[2];
            /* Stop production before clearing our remaining packets. Never
             * reset the sensor, switch banks, or flush another user's FIFO. */
            if (bank && undo(q, 0x16, 0, 0x80) && undo(q, 0x5f, 0, 0x42) &&
                put_reg(q, 0x4b, 2) && !posture_delay(1) &&
                exchange(q, 0x2e, count, 2) && !(count[0] | count[1]))
                SAVE(&q->fifo, 2u);
            else SAVE(&q->status, RAW_RESTORE);
        }
        if (q->powered) {
            uint8_t old = (uint8_t)LOAD(&q->config);
            if (bank && undo(q, 0x4e, old, old | 12)) SAVE(&q->restored, 1u);
            else SAVE(&q->status, RAW_RESTORE);
            q->powered = 0;
        }
    }
    SAVE(&q->gate, 0u);
}

static unsigned get16(const uint8_t *p, unsigned little) {
    return (p[little] << 8) | p[little ^ 1];
}

/* Each complete FIFO group contributes exactly four packets. The head
 * stays private until the last packet, including across bus transfers.
 * The first packet of the next take overwrites any partial group.
 * Direct reads use phase 4 and keep their original midpoint and scale. */
static int submit(Logger *g, Posture *q, const uint8_t *data, uint64_t us, unsigned phase) {
    uint32_t h = LOAD(&q->head);
    if (h - LOAD(&q->tail) >= RAW_RING) return RAW_FULL;
    Reading *r = &q->ring[h % RAW_RING];
    for (unsigned i = 0; i < 3; ++i) {
        int16_t v = (int16_t)get16(data + 2*i, q->little);
        if (v == INT16_MIN) return RAW_INVALID;
        r->axis[i] = phase == 4 ? 4 * v : (phase ? r->axis[i] : 0) + v;
    }
    if (!phase) r->us = us;
    if (phase < 3) return RAW_LIVE;
    r->us = phase == 4 ? us : r->us + (us - r->us) / 2;
    if (wanted(g, q)) SAVE(&q->head, h + 1);
    return RAW_LIVE;
}

/* DS-000292 section 6, gyro-only packet 2, 8 bytes. Never repurpose
 * an active FIFO. With incompatible defaults keep live register reads.
 * Only claim an empty, bypassed FIFO without routed FIFO interrupts. */
static int start_fifo(Logger *g, Posture *q) {
    uint8_t fields, mode, irq[4], count[2];
    if (!exchange(q, 0x16, &mode, 1) || !exchange(q, 0x5f, &fields, 1) ||
        !exchange(q, 0x65, irq, 4) || !exchange(q, 0x2e, count, 2)) return RAW_BUS;
    if (mode & 0xc0) return RAW_CONFIG;
    if (mode || fields || ((irq[0] | irq[3]) & 6) ||
        (q->format & 0x80) || count[0] || count[1]) return RAW_LIVE;
    if (!wanted(g, q)) return RAW_WARMUP;
    SAVE(&q->fifo, 1u);
    if (!put_reg(q, 0x5f, 0x42) || !matches(q, 0x5f, 0x42) ||
        !put_reg(q, 0x16, 0x80) || !matches(q, 0x16, 0x80)) return RAW_BUS;
    q->next = 0;
    q->anchor = nraw_now();
    q->poll = q->anchor + 14000;
    return RAW_WARMUP;
}

static void maximum(uint32_t *field, uint32_t value) {
    if (value > LOAD(field)) SAVE(field, value);
}

/* At 1 kHz the chip keeps recording through task stalls. Latch the
 * depth before popping anything, even for a partial read. Packet 2
 * carries no timestamp. Estimate the time of the oldest unread packet
 * using the depth and count-read midpoint, with half a tick of phase.
 * Limit drift correction to 3% per packet. Average four consecutive 1 kHz
 * readings per row, independent of task wakeups and video fps. */
static int read_fifo(Logger *g, Posture *q) {
    uint8_t count[2];
    uint64_t before = nraw_now();
    if (!exchange(q, 0x2e, count, 2)) return RAW_BUS;
    uint64_t after = nraw_now();
    unsigned n = get16(count, !(q->format & 32));
    if (!(q->format & 64)) {
        if (n % 8) return RAW_PACKET;
        n /= 8;
    }
    maximum(&q->backlog, n);
    if (n > 192) return RAW_BACKLOG;
    if (after - q->anchor > 180000) return RAW_CLOCK;
    if (!n || (!q->next && after - before > 4000)) {
        if (q->next && after > q->next + 20000)
            return RAW_CLOCK;
        q->poll = after + 4000;
        return LOAD(&q->status);
    }
    int step = 1000;
    if (after - before <= 4000) {
        uint64_t oldest = before + (after - before) / 2 + 500 - 1000 * n;
        if (!q->next) {
            if (oldest + 10000 < q->anchor || oldest > q->anchor + 10000) return RAW_CLOCK;
            q->next = oldest;
        }
        q->anchor = after;
        int64_t phase = (int64_t)(oldest - q->next);
        uint64_t error = phase < 0 ? -phase : phase;
        if (error > 10000) return RAW_CLOCK;
        maximum(&q->phase_error, (uint32_t)error);
        int adjust = (int)phase / 32;
        step += adjust < -30 ? -30 : adjust > 30 ? 30 : adjust;
    }
    unsigned batch = n > FIFO_BATCH ? FIFO_BATCH : n;
    if (!wanted(g, q)) return LOAD(&q->status);
    if (!exchange(q, 0x30, q->burst, 8 * batch)) return RAW_BUS;
    uint32_t total = LOAD(&q->packets);
    int status = LOAD(&q->status);
    for (unsigned i = 0; i < batch; ++i) {
        const uint8_t *p = q->burst + 8*i;
        if ((p[0] & 0xfc) != 0x20 || ((p[0] & 1) && (total || i))) return RAW_PACKET;
        status = submit(g, q, p + 1, q->next, (total + i) & 3u);
        if (status != RAW_LIVE) return status;
        q->next += step;
    }
    SAVE(&q->packets, total + batch);
    /* Aim for 14 queued packets. Bound each bus transfer and yield
     * between batches even when draining a backlog. */
    uint64_t soon = nraw_now() + 1000;
    q->poll = q->next + 13500 > soon ? q->next + 13500 : soon;
    return status;
}

static int read_rate(Logger *g, Posture *q) {
    uint64_t now = nraw_now();
    if (now >= q->check) {
        uint8_t cfg[4];
        if (!matches(q, 0x76, 0) || !exchange(q, 0x4c, cfg, 4)) return RAW_BUS;
        if (cfg[0] != q->format || cfg[2] != ((uint8_t)LOAD(&q->config) | 12) ||
            cfg[3] != 6) return RAW_CONFIG;
        if (!q->check) {
            int rc = start_fifo(g, q);
            if (rc != RAW_LIVE && rc != RAW_WARMUP) return rc;
            q->check = now + 500000;
            if (rc == RAW_WARMUP) return rc;
            q->anchor = nraw_now();
            q->due3 = q->anchor * 3;
        } else {
            if (LOAD(&q->fifo) && (!matches(q, 0x16, 0x80) || !matches(q, 0x5f, 0x42)))
                return RAW_CONFIG;
            q->check = now + 500000;
        }
    }
    if (!wanted(g, q)) return LOAD(&q->status);
    if (LOAD(&q->fifo)) return read_fifo(g, q);
    uint8_t data[6];
    uint64_t start = nraw_now();
    if (!exchange(q, 0x25, data, 6)) return RAW_BUS;
    uint64_t end = nraw_now();
    /* Do not publish an uncertain midpoint. Resume on the same grid
     * after occasional delays. No bursts of back-to-back reads. */
    uint64_t earliest = start + 6500;
    if (earliest < end + 1000) earliest = end + 1000;
    q->due3 += 25000;
    if (q->due3 < earliest * 3)
        q->due3 += ((earliest * 3 - q->due3 + 24999) / 25000) * 25000;
    q->poll = (q->due3 + 2) / 3;
    if (end - start > 4000) return end - q->anchor > 180000 ? RAW_CLOCK : LOAD(&q->status);
    q->anchor = end;
    return submit(g, q, data, start + (end - start) / 2, 4);
}

/* Split only the posture task's periodic delay. No bus transactions in
 * the alarm, recorder, VR path or card worker. Never loop to catch up. */
int nraw_posture_hook(uint32_t ms) {
    Logger *g = state();
    if (!g) return posture_delay(ms);
    Posture *q = &g->imu;
    uint32_t gate = LOAD(&q->gate);
    if (!gate) return posture_delay(ms);
    uint64_t until = nraw_now() + (uint64_t)ms * 1000;
    if (gate & 1u) {
        if (!__atomic_compare_exchange_n(&q->gate, &gate, 2u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return posture_delay(ms);
        if (wanted(g, q)) SAVE(&q->status, probe(g, q));
    }
    for (unsigned i = 0; i < 32; ++i) {
        uint32_t status = LOAD(&q->status);
        if (!wanted(g, q) || (status != RAW_WARMUP && status != RAW_LIVE)) {
            release_sensor(q);
            break;
        }
        uint64_t now = nraw_now();
        if (now >= until) return 0;
        if (now >= q->poll) {
            SAVE(&q->status, read_rate(g, q));
            uint32_t service = (uint32_t)(nraw_now() - now);
            maximum(&q->peak_us, service);
            if (service > 4000) SAVE(&q->slow, LOAD(&q->slow) + 1);
            continue;
        }
        uint64_t wake = q->poll;
        if (wake >= until) break;
        int rc = posture_delay((uint32_t)((wake - now + 999) / 1000));
        if (rc) {
            SAVE(&q->wait_flags, LOAD(&q->wait_flags) + 1);
            return rc;
        }
    }
    uint64_t now = nraw_now();
    return now < until ? posture_delay((uint32_t)((until - now + 999) / 1000)) : 0;
}

static int marker(const Take *t, char *path) {
    path[0] = t->path[0];
    int32_t fd = camera_open(path, 0, 0x20);
    return fd >= 0 && fd != NRAW_BAD_FD && !camera_close(fd);
}

static void arm_secondary(Logger *g, Take *t) {
    char raw[] = "A:\\GYRORAW.ON", estimate[] = "A:\\GYROEST.ON";
    if (!marker(t, raw)) {
        if (t->card == nraw_card() && t->standby == nraw_standby() && nraw_enabled())
            t->estimate = marker(t, estimate);
        return;
    }
    Posture *q = &g->imu;
    t->independent = 1;
    if (LOAD(&q->gate) || LOAD(&g->active) != t->token || LOAD(&q->status) == RAW_RESTORE) {
        g->out.raw_status = RAW_BUSY;
        return;
    }
    q->head = q->tail = q->identity = q->config = q->restored = q->cancel = 0;
    q->fifo = q->packets = q->backlog = q->slow = 0;
    q->peak_us = q->phase_error = q->wait_flags = 0;
    q->card = t->card;
    q->standby = t->standby;
    q->token = t->token;
    q->powered = 0;
    q->status = RAW_NO_TASK;
    SAVE(&q->gate, t->token);
}

/* Sole initializer and sole consumer, on the already-running Layer 0 task.
 * Allocate at most once after activation. No new task or blocking producer. */
void nraw_worker_hook(void) {
    real_config_tick();
    Logger *g = state();
    if (!g) {
        if (LOAD(&ROOT->marker) != 0 || !nraw_enabled()) return;
        void *raw = camera_allocate(sizeof(Logger) + 63u, 0);
        if (!raw) {
            SAVE(&ROOT->marker, DISABLED);
            return;
        }
        g = (Logger *)(((uintptr_t)raw + 63u) & ~(uintptr_t)63u);
        gyro_init(g);
        ROOT->logger = g;
        ROOT->bytes = sizeof(Logger);
        SAVE(&ROOT->marker, READY);
    }
    if (LOAD(&g->consumed) == LOAD(&g->opened)) return;
    /* Participate in the existing power-off drain. A live stage retains
     * one vote across worker visits. With quiesce set, only such a stage
     * needs service: gyro_step discards its queue and closes its handle.
     * The barrier pairs with the one in live_runtime_power_off_sync. */
    if (g->out.fd < 0 && g->out.extra_fd < 0) {
        if (LOAD(REGISTER(uint32_t, Z8_NF_STANDBY_QUIESCE_VA))) return;
        __atomic_fetch_add(CARD_IO, 1u, __ATOMIC_ACQ_REL);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
    Take *t = &g->take[LOAD(&g->consumed) % NRAW_TAKES];
    int marked = t->trial;
    start_clock(g);
    /* A new GYRO120 trial gets one optional probe after starting its
     * normal clock. Missing or unreadable markers leave raw logging alone. */
    if (!marked && t->trial && nraw_enabled() && t->card == nraw_card() &&
        t->standby == nraw_standby()) {
        arm_secondary(g, t);
    }
    gyro_step(g);
    if (g->out.error) SAVE(&g->clock.permitted, 0u);
    if (g->out.fd < 0 && g->out.extra_fd < 0) __atomic_fetch_sub(CARD_IO, 1u, __ATOMIC_RELEASE);
}
