/* SPDX-License-Identifier: GPL-3.0-only */
#include "gyro.h"

/* ASCII DCF only. Test in order so short strings stop at their terminator.
 * Allow Nikon custom prefixes, both separators and either physical volume. */
static int upper(char c) {
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int movie_name(const char *p) {
    if (!p || (upper(p[0]) != 'A' && upper(p[0]) != 'B') || p[1] != ':' ||
        (p[2] != '\\' && p[2] != '/') || upper(p[3]) != 'D' || upper(p[4]) != 'C' ||
        upper(p[5]) != 'I' || upper(p[6]) != 'M' || p[7] != p[2]) return 0;
    for (unsigned i = 8; i < 25; ++i) {
        int c = upper(p[i]);
        if (i == 16) {
            if (c != p[2]) return 0;
        } else if ((c < '0' || c > '9') && (c < 'A' || c > 'Z') && c != '_' && c != '-') {
            return 0;
        }
    }
    return p[25] == '.' && upper(p[26]) == 'N' && upper(p[27]) == 'E' &&
           upper(p[28]) == 'V' && p[29] == 0;
}

static void reset(Output *w) {
    w->prev = w->high = w->origin = 0;
    w->seq = w->replies = w->rows = w->invalid = w->gaps = w->raw.length = w->extra.length = w->error = 0;
    w->raw_rows = w->raw_status = w->continuous = w->changed = w->pending = w->extra_error = 0;
    w->extra_fd = -1;
    w->near_limit[0] = w->near_limit[1] = w->near_limit[2] = 0;
    w->fd = -1;
}

void gyro_init(Logger *g) {
    /* Unpublished entries never need initialization. */
    g->active = g->opened = g->consumed = g->refused = 0;
    g->head = g->tail = g->sequence = g->dropped = g->observed = 0;
    RateClock *a = &g->clock;
    a->frame_us = a->sample_us = a->service_us = 0;
    a->frame_token = a->owner = a->in_frame = 0;
    a->id = 0;
    a->checked = a->permitted = a->attempted = 0;
    g->imu.gate = g->imu.status = 0;
    g->imu.fifo = g->imu.packets = g->imu.backlog = g->imu.slow = 0;
    g->imu.peak_us = g->imu.phase_error = g->imu.wait_flags = 0;
    g->imu.identity = g->imu.config = g->imu.restored = 0;
    g->out.raw.data = g->dma;
    g->out.extra.data = g->dma + NRAW_PAIR;
    reset(&g->out);
}

static int current(const Take *t) {
    return t->card == nraw_card() && t->standby == nraw_standby() && nraw_enabled();
}

static void finish(Logger *g, Take *t, uint32_t rc) {
    SAVE(&g->active, 0u);
    t->stop = nraw_now();
    t->end = LOAD(&g->head);
    t->dropped_end = LOAD(&g->dropped);
    t->close_rc = rc;
    SAVE(&t->closed, 1u);
}

void gyro_opened(Logger *g, const char *path, int32_t fd) {
    if (fd < 0 || fd == NRAW_BAD_FD || !movie_name(path) || !nraw_enabled()) return;
    uint32_t n = LOAD(&g->opened);
    if (LOAD(&g->active)) {
        Take *old = &g->take[(n - 1) % NRAW_TAKES];
        /* After ejection an old handle may never receive a close. Never
         * carry its data onto replacement media or interrupt a live take. */
        if (current(old)) {
            ++g->refused;
            return;
        }
        finish(g, old, 1);
    }
    if (n - LOAD(&g->consumed) >= NRAW_TAKES) {
        ++g->refused;
        return;
    }
    Take *t = &g->take[n % NRAW_TAKES];
    t->movie = fd;
    t->token = (n << 1) | 1u;
    /* The frame scheduler may be finishing its last eligibility check. */
    SAVE(&t->card, nraw_card());
    SAVE(&t->standby, nraw_standby());
    t->start = nraw_now();
    t->sync_mode = nraw_sync_mode();
    t->trial = t->estimate = t->independent = 0;
    t->dropped_start = LOAD(&g->dropped);
    for (unsigned i = 0; i < 30; ++i) t->path[i] = path[i] == '/' ? '\\' : path[i];
    t->path[0] = (char)upper(path[0]);
    SAVE(&t->closed, 0u);
    SAVE(&g->opened, n + 1);
    SAVE(&g->active, t->token);
}

void gyro_closed(Logger *g, int32_t fd, uint32_t result) {
    if (!LOAD(&g->active)) return;
    Take *t = &g->take[(LOAD(&g->opened) - 1) % NRAW_TAKES];
    if (fd == t->movie) finish(g, t, result);
}

void gyro_sample(Logger *g, uint32_t token, uint64_t us, int16_t pitch, int16_t yaw, int16_t roll) {
    uint32_t h = LOAD(&g->head);
    uint32_t sequence = ++g->sequence;
    if (h - LOAD(&g->tail) >= NRAW_RING) {
        SAVE(&g->dropped, LOAD(&g->dropped) + 1);
        return;
    }
    Motion *m = &g->samples[h % NRAW_RING];
    m->pitch = pitch;
    m->yaw = yaw;
    m->roll = roll;
    m->us = us;
    m->sequence = sequence;
    m->token = token;
    if (token && token == LOAD(&g->active)) {
        SAVE(&g->head, h + 1);
        SAVE(&g->clock.sample_us, us);
        SAVE(&g->observed, token);
    }
}

/* The rest runs only on the existing card worker. Rows are always complete.
 * One visit consumes at most 256 inputs and submits at most one data block. */
enum { ERR_CREATE = 1, ERR_WRITE, ERR_CLOSE, ERR_EPOCH, ERR_MOVIE, ERR_PUBLISH };
enum { LINE_MAX_BYTES = 48, STEP_SAMPLES = 256 };
_Static_assert(NRAW_BLOCK <= 2 * NRAW_PAIR && NRAW_PAIR % 64 == 0, "DMA layout");
_Static_assert(384u + 2u * LINE_MAX_BYTES < NRAW_PAIR, "header and initial pair");

/* Gyroflow sets the first sample to zero on import. Pick the midpoint
 * nearest the measured video start, rather than shifting all timestamps
 * by a constant. A trial may transition from frame timing to the alarm
 * once during warmup. Require stable spacing around the selected sample.
 * The head snapshot protects published entries until tail advances. */
static uint64_t estimate_origin(const Logger *g, const Take *t, uint32_t tail, uint32_t head) {
    if (!t->sync_mode || (t->sync_mode == SYNC_11988 && !t->trial)) return 0;
    /* g3 video fits on the two 4.1K 3:2 takes. The first target is
     * 381555 us (old origin) - 30000 us (project offset). At 119.88p
     * the match is already relative to NEV open. Choose real rows. */
    uint64_t fast_target = t->sync_mode == SYNC_11988 ? 333000 : 351555;
    uint64_t target = 379000;
    uint64_t last = 0, best = 0, error = 17001;
    uint32_t seq = 0, fast = 0, transitions = 0;
    for (unsigned i = 0; i < 72 && tail != head; ++i, ++tail) {
        const Motion *m = &g->samples[tail % NRAW_RING];
        if (m->token != t->token || m->us < t->start || !m->us) continue;
        if (last) {
            uint64_t dt = m->us - last;
            if (m->sequence - seq != 1) return 0;
            if (t->trial && dt >= 6200 && dt <= 11000) {
                if (!fast) {
                    if (m->us - t->start > 270000) return 0;
                    target = fast_target;
                    best = 0;
                    error = 5501;
                }
                ++fast;
            } else if (fast || dt < 31000 || dt > 35500) {
                if (!t->trial || fast || ++transitions > 1 || dt < 7000 || dt > 45000 ||
                    m->us - t->start > 270000) return 0;
            } else if (transitions) {
                return 0;
            }
            uint64_t mid = last - t->start + dt / 2;
            if (mid > target + 17000) {
                if (fast) return fast >= 8 ? best : 0;
                return t->sync_mode == SYNC_2997 ? best : 0;
            }
            uint64_t diff = mid > target ? mid - target : target - mid;
            if (diff < error) {
                error = diff;
                best = mid;
            }
        } else if (m->us - t->start > 80000) return 0;
        last = m->us;
        seq = m->sequence;
    }
    return 0;
}

static void literal(Buffer *b, const char *p) {
    while (*p) b->data[b->length++] = (uint8_t)*p++;
}

static void number(Buffer *b, uint64_t value) {
    char rev[20];
    unsigned n = 0;
    do {
        rev[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n) b->data[b->length++] = (uint8_t)rev[--n];
}

static int32_t rate(int16_t delta, int64_t factor) {
    /* Q32, half up. Bounds at 2 ms keep the product in int64. */
    return (int32_t)(((int64_t)delta * factor + (INT64_C(1) << 31)) >> 32);
}

static int64_t scale(uint64_t dt) {
    int64_t d = (int64_t)dt * 1000;
    return ((INT64_C(213052887) << 32) + d / 2) / d;
}

static void row(Buffer *b, uint64_t time, const int32_t xyz[3]) {
    number(b, time);
    for (unsigned i = 0; i < 3; ++i) {
        int32_t v = xyz[i];
        literal(b, v < 0 ? ",-" : ",");
        number(b, (uint32_t)(v < 0 ? -v : v));
    }
    literal(b, "\n");
}

/* File order is pitch, yaw, roll. Gyroflow applies the signs and
 * permutation in the orientation field. DSC_0906 measured -yaw, -pitch, -roll. */
static void begin_log(Buffer *b, const Take *t, uint64_t origin, int estimate) {
    literal(b, "GYROFLOW IMU LOG\nversion,1.3\nid,");
    literal(b, estimate ? "Z8_BodyVR_turn_estimate" : "Z8_BodyVR_capture");
    literal(b, "\nvendor,Nikon\norientation,yxz\ntscale,0.000001\ngscale,0.00001\n"
               "mode,video\nsrc,");
    literal(b, estimate ? "body_plus_estimate" : "body");
    literal(b, "\nibis_comp,0\nfirmware,04.99.g9\ncalibration,");
    literal(b, estimate ? "turn_estimate" : "provisional");
    literal(b, "\nsync,");
    if (origin) {
        literal(b, t->sync_mode == SYNC_11988 ? "estimated_11988" : "estimated_2997");
        literal(b, "\norigin_us,");
        number(b, origin);
    } else literal(b, "NEV_open");
    if (t->trial) literal(b, "\nrequested_hz,120");
    literal(b, "\nclock,request_midpoint_us\nvideofilename,");
    literal(b, t->path + 17);
    literal(b, "\nt,gx,gy,gz\n");
}

/* All thresholds use the serialized GCSV unit, 1e-5 rad/s. Only the
 * optional estimate sees these bounds. Keep wider measured rates intact. */
enum {
    LOW = 111702, HIGH = 116937, LIMIT = 113446, SHOULDER = 38398,
    ONE_DPS = 1745, SLOPE_CAP = 43633, ADD_CAP = 209440, MAX_TURN = 96
};

static uint32_t slope(int32_t near, int32_t mid, int32_t far) {
    if (near < SHOULDER || near >= LOW || near - mid < -ONE_DPS ||
        mid - far < -ONE_DPS || near - far < 2 * ONE_DPS) return 0;
    int32_t v = (near - far) / 2;
    return v > SLOPE_CAP ? SLOPE_CAP : (uint32_t)v;
}

/* Called only at the leading edge. The producer cannot reuse any entry
 * in [tail,head) until the worker releases tail. Require two measured
 * shoulders, no sequence gaps, and 7-11 ms spacing throughout. */
static void detect_turn(const Logger *g, Turn *p, unsigned axis, uint32_t tail,
                        uint32_t head, int32_t value) {
    int sign = value < 0 ? -1 : 1;
    int32_t mag = sign * value;
    if (mag < LOW || mag > HIGH) return;
    uint32_t rise = slope(sign * p->history[2], sign * p->history[1], sign * p->history[0]);
    if (!rise) return;
    const Motion *prev = &g->samples[tail % NRAW_RING];
    uint32_t width = 1, right = 0;
    int hit = mag >= LIMIT;
    int32_t end[3];
    while (++tail != head && width <= MAX_TURN) {
        const Motion *m = &g->samples[tail % NRAW_RING];
        uint64_t dt = m->us - prev->us;
        if (m->token != prev->token || m->sequence - prev->sequence != 1 ||
            dt < 7000 || dt > 11000) return;
        int16_t delta = axis == 0 ? m->pitch : (axis == 1 ? m->yaw : m->roll);
        int32_t v = sign * rate(delta, scale(dt));
        prev = m;
        if (!right && v >= LOW && v <= HIGH) {
            ++width;
            if (v >= LIMIT) hit = 1;
            continue;
        }
        if (!hit || width < 4 || v >= LOW || v <= -LOW) return;
        end[right++] = v;
        if (right == 3) {
            uint32_t fall = slope(end[0], end[1], end[2]);
            if (!fall) return;
            p->rise = rise;
            p->fall = fall;
            p->width = width;
            p->sign = sign;
            p->index = 0;
            return;
        }
    }
}

static int32_t turn_rate(Turn *p, int32_t v) {
    p->history[0] = p->history[1];
    p->history[1] = p->history[2];
    p->history[2] = v;
    if (!p->width) return v;
    /* Cubic Hermite excess above the measured plateau, sampled at cell
     * centers. Dampen slopes by 25% and cap the effective span at 32.
     * The largest numerator fits in 64 bits, including a 96-row turn. */
    uint32_t n = p->width, d = 2 * n, x = 2 * p->index + 1, y = d - x;
    uint64_t a = (uint64_t)x * y * (p->rise * y + p->fall * x);
    uint32_t add = (uint32_t)(a * 3 * (n < 32 ? n : 32) / (4 * d * d * d));
    if (++p->index == n) p->width = 0;
    return v + p->sign * (int32_t)(add > ADD_CAP ? ADD_CAP : add);
}

static void consume(Logger *g, const Take *t, uint32_t tail, uint32_t head, int paired) {
    const Motion *m = &g->samples[tail % NRAW_RING];
    Output *w = &g->out;
    if (m->token != t->token || m->us < t->start || !m->us) {
        w->continuous = 0;
        return;
    }
    ++w->replies;
    if (m->us <= w->high) {
        ++w->invalid;
        w->continuous = 0;
        w->prev = 0;
        return;
    }
    uint64_t last = w->prev;
    uint32_t steps = m->sequence - w->seq;
    w->high = w->prev = m->us;
    w->seq = m->sequence;
    if (!last) return;  /* first observation anchors this take */
    uint64_t dt = m->us - last;
    if (steps != 1 || dt < 2000 || dt > 200000) {
        ++w->gaps;
        w->continuous = 0;
        return;
    }
    uint64_t midpoint = last - t->start + dt / 2;
    if (midpoint < w->origin) return;
    if (!w->rows) {
        begin_log(&w->raw, t, w->origin, 0);
        if (paired) begin_log(&w->extra, t, w->origin, 1);
    }
    int64_t factor = scale(dt);
    /* A near-limit flag is diagnostic only. Keep all counts and timestamps,
     * including values above the plateau observed on the physical body. */
    if (t->trial) {
        int32_t xyz[] = {m->pitch, m->yaw, m->roll};
        for (unsigned i = 0; i < 3; ++i) {
            uint32_t mag = xyz[i] < 0 ? -xyz[i] : xyz[i];
            if ((uint64_t)mag * 1000000 >= 65u * 8192u * dt) ++w->near_limit[i];
        }
    }
    int32_t v[] = {rate(m->pitch, factor), rate(m->yaw, factor), rate(m->roll, factor)};
    row(&w->raw, midpoint - w->origin, v);
    if (paired) {
        if (dt < 7000 || dt > 11000) w->continuous = 0;
        else {
            for (unsigned i = 0; i < 3; ++i) {
                Turn *p = &w->turn[i];
                if (!w->continuous) {
                    p->history[0] = p->history[1] = p->history[2] = 0;
                    p->width = 0;
                }
                if (w->continuous >= 3 && !p->width) detect_turn(g, p, i, tail, head, v[i]);
                int32_t update = turn_rate(p, v[i]);
                if (update != v[i]) ++w->changed;
                v[i] = update;
            }
            if (w->continuous < 3) ++w->continuous;
        }
        row(&w->extra, midpoint - w->origin, v);
    }
    ++w->rows;
}

static void path_for(const Take *t, int extra, const char *ext, char name[32]) {
    for (unsigned i = 0; i < 25; ++i) name[i] = t->path[i];
    unsigned i = 25;
    if (extra) name[i++] = t->independent ? 'R' : 'E';
    name[i++] = '.';
    while (*ext) name[i++] = *ext++;
    name[i] = 0;
}

static int32_t create_sidecar(const Take *t, int extra, const char *ext) {
    char name[32];
    path_for(t, extra, ext, name);
    if (!current(t)) return -1;
    int32_t fd = nraw_create(name);
    return fd == NRAW_BAD_FD ? -1 : fd;
}

static int write_block(const Buffer *b, const Take *t, int32_t fd) {
    uint32_t done = 0;
    return current(t) && !nraw_write(fd, b->data, b->length, &done) && done == b->length;
}

static void flush(Buffer *b, const Take *t, int extra, int32_t *fd, uint32_t *error) {
    if (*fd < 0) *fd = create_sidecar(t, extra, "GCT");
    if (*fd < 0) *error = ERR_CREATE;
    else if (!write_block(b, t, *fd)) *error = ERR_WRITE;
    b->length = 0;
}

static void close_stage(const Take *t, int32_t *fd, uint32_t *error) {
    if (*fd < 0) return;
    if (t->card == nraw_card() && nraw_close(*fd) != 0 && !*error) *error = ERR_CLOSE;
    *fd = -1;
}

static int publish(const Take *t, int extra) {
    char stage[32], dest[32];
    path_for(t, extra, "GCT", stage);
    path_for(t, extra, "GCSV", dest);
    return nraw_publish(t, stage, dest);
}

/* G8 calibration for the DSC_0911 body. Fixed for the whole take, so
 * motion at startup cannot become the zero point. Only the card worker
 * uses it. Q14 coefficients include the small cross-axis terms, with
 * intercepts in Q14 counts. Output Q4 counts to retain sensor resolution.
 * The sum of four readings needs 64-bit products at the range limits.
 * Divide once after calibration. This preserves quarter-count input steps.
 * Gyroflow applies xYz once to yield pan left, tilt down, roll CCW. */
static void aligned_rate(const Reading *r, int32_t v[3]) {
    static const int16_t matrix[3][3] = {
        {17062, 476, -257}, {302, 16116, 81}, {-295, -104, 16482}
    };
    static const int32_t intercept[3] = {6300217, 377177, 223922};
    for (unsigned i = 0; i < 3; ++i) {
        int64_t sum = (int64_t)intercept[i] * 4;
        for (unsigned j = 0; j < 3; ++j) sum += (int64_t)matrix[i][j] * r->axis[j];
        v[i] = (int32_t)((sum + 2048) >> 12);
    }
}

/* The secondary DMA buffer belongs to either E or R, never both.
 * The IMU's private queue has its own producer and actual timestamps. */
static int drain_imu(Logger *g, const Take *t, int closed) {
    Posture *q = &g->imu;
    Output *w = &g->out;
    Buffer *b = &w->extra;
    if (w->raw_status == RAW_BUSY) return 0;
    if (closed || w->error || w->extra_error) {
        SAVE(&q->cancel, 1u);
        uint32_t armed = t->token;
        /* Only the producer may release a claimed request. */
        __atomic_compare_exchange_n(&q->gate, &armed, 0u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    }
    if (w->error) return 0;
    int busy = LOAD(&q->gate) != 0;
    if (closed && busy && nraw_now() - t->stop < 150000) return 1;
    if (closed) w->raw_status = busy ? RAW_BUSY : LOAD(&q->status);
    if (w->extra_error) return 0;
    uint32_t head = LOAD(&q->head), tail = LOAD(&q->tail);
    /* Limit formatting after a worker pause. Recording never drains this queue. */
    if (head - tail > 128u) head = tail + 128u;
    while (tail != head) {
        const Reading *r = &q->ring[tail++ % RAW_RING];
        if (r->us < t->start || (closed && r->us > t->stop)) continue;
        if (!w->raw_rows) {
            literal(b, "GYROFLOW IMU LOG\nversion,1.3\nid,Z8_posture_ICM42605\nvendor,TDK\n"
                       "orientation,xYz\ntscale,0.000001\ngscale,0.00006657902725\n"
                       "mode,video\nsrc,posture_gyro\nibis_comp,0\nfirmware,04.99.g9\n"
                       "calibration,z8_0911_v1\nsync,NEV_open\nrequested_hz,");
            literal(b, LOAD(&q->fifo) ? "250\nclock,fifo_estimated_us" : "120\nclock,read_midpoint_us");
            literal(b, "\nvideofilename,");
            literal(b, t->path + 17);
            literal(b, "\nt,gx,gy,gz\n");
        }
        int32_t v[3];
        aligned_rate(r, v);
        row(b, r->us - t->start, v);
        ++w->raw_rows;
        if (b->length > NRAW_PAIR - LINE_MAX_BYTES) break;
    }
    SAVE(&q->tail, tail);
    if (b->length && w->raw_rows >= 2 && (closed || b->length > NRAW_PAIR - LINE_MAX_BYTES)) {
        flush(b, t, 1, &w->extra_fd, &w->extra_error);
        if (w->extra_error) {
            SAVE(&q->cancel, 1u);
            close_stage(t, &w->extra_fd, &w->extra_error);
        }
        return 1;
    }
    return 0;
}

/* Record timing counters at close for marked trials, or diagnose an
 * incomplete take. The same worker owns the card vote and all I/O. */
static void report(Logger *g, const Take *t) {
    Output *w = &g->out;
    int32_t fd = create_sidecar(t, 0, "GYR");
    if (fd < 0) return;
    Buffer *b = &w->raw;
    b->length = 0;
    literal(b, "Z8 04.99.g9 Body VR\nmovie="); literal(b, t->path + 17);
    literal(b, "\nfile_open_us="); number(b, t->start);
    literal(b, "\nfile_close_us="); number(b, t->stop);
    literal(b, "\nreplies="); number(b, w->replies);
    literal(b, "\nvalid_intervals="); number(b, w->rows);
    literal(b, "\ninvalid_time="); number(b, w->invalid);
    literal(b, "\ngaps="); number(b, w->gaps);
    literal(b, "\noverflow="); number(b, t->dropped_end - t->dropped_start);
    literal(b, "\nerror="); number(b, w->error);
    if (t->trial) {
        const RateClock *a = &g->clock;
        literal(b, "\nalarm_posts="); number(b, LOAD(&a->posts));
        literal(b, "\nshort_retries="); number(b, LOAD(&a->retries));
        literal(b, "\nrestarts="); number(b, a->restarts);
        literal(b, "\nlast_stop="); number(b, LOAD(&a->reason));
        literal(b, "\nmeasured_delays="); number(b, LOAD(&a->delay_count));
        literal(b, "\ndelay_sum_us="); number(b, LOAD(&a->delay_total));
        literal(b, "\npeak_delay_us="); number(b, LOAD(&a->peak_delay));
        literal(b, "\nnear_limit_pitch="); number(b, w->near_limit[0]);
        literal(b, "\nnear_limit_yaw="); number(b, w->near_limit[1]);
        literal(b, "\nnear_limit_roll="); number(b, w->near_limit[2]);
    }
    if (t->estimate) {
        literal(b, "\nestimated_axes="); number(b, w->changed);
        literal(b, "\nestimate_error="); number(b, w->extra_error);
    }
    if (t->independent) {
        const Posture *q = &g->imu;
        literal(b, "\nraw_status="); number(b, w->raw_status);
        literal(b, "\nraw_id="); number(b, LOAD(&q->identity));
        literal(b, "\nraw_config="); number(b, LOAD(&q->config));
        literal(b, "\nraw_restored="); number(b, LOAD(&q->restored));
        literal(b, "\nraw_rows="); number(b, w->raw_rows);
        literal(b, "\nraw_error="); number(b, w->extra_error);
        literal(b, "\nraw_fifo="); number(b, LOAD(&q->fifo));
        literal(b, "\nraw_packets="); number(b, LOAD(&q->packets));
        literal(b, "\nraw_backlog="); number(b, LOAD(&q->backlog));
        literal(b, "\nraw_slow="); number(b, LOAD(&q->slow));
        literal(b, "\nraw_peak_us="); number(b, LOAD(&q->peak_us));
        literal(b, "\nraw_phase_us="); number(b, LOAD(&q->phase_error));
        literal(b, "\nraw_wait_flags="); number(b, LOAD(&q->wait_flags));
    }
    literal(b, "\n");
    (void)write_block(b, t, fd);
    if (t->card == nraw_card()) (void)nraw_close(fd);
}

void gyro_step(Logger *g) {
    uint32_t n = LOAD(&g->consumed);
    if (n == LOAD(&g->opened)) return;
    Take *t = &g->take[n % NRAW_TAKES];
    Output *w = &g->out;
    uint32_t closed = LOAD(&t->closed);
    uint32_t head = closed ? t->end : LOAD(&g->head);
    if (!closed && LOAD(&t->closed)) return; /* re-read the frozen end next visit */
    uint32_t tail = LOAD(&g->tail);
    if (!current(t)) w->error = ERR_EPOCH;
    if (closed && t->close_rc) w->error = ERR_MOVIE;
    if (t->independent && drain_imu(g, t, closed)) return;
    /* Write the raw block first. Keep its file and power vote live while
     * the independent estimate block waits for the next worker visit. */
    if (!w->error && w->pending) {
        flush(&w->extra, t, 1, &w->extra_fd, &w->extra_error);
        w->pending = 0;
        if (w->extra_error) close_stage(t, &w->extra_fd, &w->extra_error);
        if (!closed || tail != head) return;
    }
    if (!w->error && !closed && head - tail < NRAW_DRAIN) return;
    if (!w->error) {
        if (!w->replies) w->origin = estimate_origin(g, t, tail, head);
        int paired = t->estimate && !w->extra_error;
        uint32_t capacity = (paired || t->independent) ? NRAW_PAIR : NRAW_BLOCK;
        int full = 0;
        for (unsigned i = 0; i < STEP_SAMPLES && tail != head; ++i) {
            consume(g, t, tail, head, paired);
            ++tail;
            full = w->raw.length > capacity - LINE_MAX_BYTES ||
                   (paired && w->extra.length > capacity - LINE_MAX_BYTES);
            if (full) break;
        }
        if (w->rows >= 2 && w->raw.length && (full || (closed && tail == head))) {
            flush(&w->raw, t, 0, &w->fd, &w->error);
            w->pending = paired && !w->error;
        }
    }
    if (w->error) {
        if (t->independent) (void)drain_imu(g, t, closed);
        tail = head;
    }
    SAVE(&g->tail, tail);
    if (!w->error && (w->pending || !closed || tail != head)) return;
    close_stage(t, &w->extra_fd, &w->extra_error);
    close_stage(t, &w->fd, &w->error);
    if (!closed || tail != head) return;
    if (current(t) && !w->error && w->rows >= 2) {
        if (!publish(t, 0)) w->error = ERR_PUBLISH;
        else if ((t->estimate || w->raw_rows >= 2) && !w->extra_error && !publish(t, 1)) w->extra_error = ERR_PUBLISH;
    }
    if (current(t) && w->error != ERR_EPOCH && w->error != ERR_MOVIE &&
        (t->trial || w->rows < 2 || w->error || w->invalid || w->gaps || t->dropped_end != t->dropped_start))
        report(g, t);
    reset(w);
    SAVE(&g->consumed, n + 1);
}
