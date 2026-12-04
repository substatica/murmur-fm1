/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* The murmuration: a flock of birds, one per grain slot, that decides where each grain reads and where it sits in
 * the stereo field. Included by grain.c (one unit); no hardware, no libm.
 *
 * Space: x across the selected window of the buffer (-1 .. +1 = POSITION -/+ WIDTH / 2), y across the stereo field
 * (-1 left .. +1 right, scaled by SPREAD). Each new grain takes the next bird in turn: its x is where the grain
 * starts reading, its y the grain's pan. So the grains sound the flock's shape as it moves.
 *
 * The birds follow Reynolds' boids rules (cohesion, alignment, separation), plus what makes a murmuration rather
 * than a swarm: a wandering attractor the flock chases, a turning force around it so the flock wheels, a soft wall
 * at the window's edges, and a little noise. SWIRL scales the forces and the top speed: 0 freezes the flock where it
 * is (grains still come from its frozen shape), 1 is a fast, restless flock. Updated every FL_EVERY chunks. */
#define FL_N GR_MAX_GRAINS
#define FL_EVERY 4u                              /* chunks of 32 frames between updates: ~344 Hz */
#define FL_DT ((float)(FL_EVERY * 32u) / 44100.0f)
/* the rules' weights (tuned by eye on tests/render's flock trace: a loose, wheeling sheet that fills much of the
 * window, not a tight ball) */
#define FL_COHESION 0.35f                        /* toward the flock's centre */
#define FL_ALIGN 1.6f                            /* to the flock's mean velocity */
#define FL_ATTRACT 0.5f                          /* toward the wandering attractor */
#define FL_SEP 0.05f                             /* away from close neighbours .. */
#define FL_SEP_R2 0.12f                          /* .. closer than sqrt of this (about a sixth of the window) */

typedef struct {
    float x, y, vx, vy;
} bird_t;

static struct {
    bird_t b[FL_N];
    float ax, ay;                                 /* the attractor */
    float ph1, ph2, turn;                         /* its wander, and which way the flock wheels (+-1, drifting) */
    uint32_t rng, next, tick;
    float center, width;                          /* POSITION and WIDTH this chunk (0..1) */
    uint8_t of_slot[FL_N];                        /* the bird each grain slot was started from */
} F;

static inline float fl_rand(void)                 /* -0.5 .. 0.5 */
{
    F.rng = F.rng * 1664525u + 1013904223u;
    return (float)(int32_t)(F.rng >> 8) * (1.0f / 16777216.0f) - 0.5f;
}

/* sin on [-pi, pi], parabolic with a correction: error < 0.001 */
static float fl_sin(float x)
{
    float y;
    while (x > 3.14159265f)
        x -= 6.2831853f;
    while (x < -3.14159265f)
        x += 6.2831853f;
    y = 1.27323954f * x - 0.40528473f * x * (x < 0.0f ? -x : x);
    return 0.225f * (y * (y < 0.0f ? -y : y) - y) + y;
}

static float fl_sqrt(float v)                     /* Newton from a bit-level guess; v >= 0 */
{
    union { float f; uint32_t u; } c = {v};
    float r;
    if (v <= 0.0f)
        return 0.0f;
    c.u = 0x1FBD1DF5u + (c.u >> 1);
    r = c.f;
    r = 0.5f * (r + v / r);
    return 0.5f * (r + v / r);
}

static void flock_init(uint32_t seed)
{
    uint32_t i;
    F.rng = seed ^ 0xB1E55EDu;
    for (i = 0; i < FL_N; i++) {                  /* a loose ring of birds, drifting */
        float a = 6.2831853f * (float)i / (float)FL_N;
        F.b[i].x = 0.5f * fl_sin(a + 1.5707963f) + 0.2f * fl_rand();
        F.b[i].y = 0.5f * fl_sin(a) + 0.2f * fl_rand();
        F.b[i].vx = 0.2f * fl_rand();
        F.b[i].vy = 0.2f * fl_rand();
        F.of_slot[i] = (uint8_t)i;
    }
    F.ax = F.ay = 0.0f;
    F.ph1 = 0.0f;
    F.ph2 = 1.7f;
    F.turn = 1.0f;
    F.next = 0;
    F.tick = 0;
    F.center = 0.25f;
    F.width = 0.2f;
}

static void flock_step(float swirl)
{
    float cx = 0.0f, cy = 0.0f, mvx = 0.0f, mvy = 0.0f, vmax, k, dt = FL_DT;
    uint32_t i, j;
    if (swirl <= 0.001f)
        return;                                   /* frozen in place */
    k = swirl * swirl * 4.0f + swirl;             /* the forces' scale */
    vmax = 0.15f + 2.6f * swirl;                  /* window-widths a second (the window is 2 wide) */
    /* the attractor wanders a slow Lissajous; the turning direction drifts and now and then reverses */
    F.ph1 += dt * (0.21f + 0.9f * swirl);
    F.ph2 += dt * (0.13f + 0.7f * swirl);
    if (F.ph1 > 6.2831853f)
        F.ph1 -= 6.2831853f;
    if (F.ph2 > 6.2831853f)
        F.ph2 -= 6.2831853f;
    F.ax = 0.55f * fl_sin(F.ph1);
    F.ay = 0.45f * fl_sin(F.ph2);
    F.turn += (fl_sin(F.ph1 * 0.5f + F.ph2) - F.turn) * dt * 0.2f;
    for (i = 0; i < FL_N; i++) {
        cx += F.b[i].x;
        cy += F.b[i].y;
        mvx += F.b[i].vx;
        mvy += F.b[i].vy;
    }
    cx *= 1.0f / FL_N;
    cy *= 1.0f / FL_N;
    mvx *= 1.0f / FL_N;
    mvy *= 1.0f / FL_N;
    for (i = 0; i < FL_N; i++) {
        bird_t *b = &F.b[i];
        float fx, fy, dx = b->x - F.ax, dy = b->y - F.ay, sp;
        fx = (cx - b->x) * FL_COHESION + (mvx - b->vx) * FL_ALIGN + (F.ax - b->x) * FL_ATTRACT;
        fy = (cy - b->y) * FL_COHESION + (mvy - b->vy) * FL_ALIGN + (F.ay - b->y) * FL_ATTRACT;
        fx += -dy * 2.2f * F.turn;                /* wheel around the attractor */
        fy += dx * 2.2f * F.turn;
        for (j = 0; j < FL_N; j++) {              /* separation: push off close neighbours */
            float qx, qy, d2;
            if (j == i)
                continue;
            qx = b->x - F.b[j].x;
            qy = b->y - F.b[j].y;
            d2 = qx * qx + qy * qy;
            if (d2 < FL_SEP_R2) {
                float s = FL_SEP / (d2 + 0.01f);
                fx += qx * s;
                fy += qy * s;
            }
        }
        if (b->x > 0.92f)                         /* soft walls: the window's edges and the stereo field's */
            fx -= (b->x - 0.92f) * 40.0f;
        else if (b->x < -0.92f)
            fx -= (b->x + 0.92f) * 40.0f;
        if (b->y > 0.92f)
            fy -= (b->y - 0.92f) * 40.0f;
        else if (b->y < -0.92f)
            fy -= (b->y + 0.92f) * 40.0f;
        fx += fl_rand() * 3.0f;
        fy += fl_rand() * 3.0f;
        b->vx += fx * k * dt;
        b->vy += fy * k * dt;
        sp = fl_sqrt(b->vx * b->vx + b->vy * b->vy);
        if (sp > vmax) {
            b->vx *= vmax / sp;
            b->vy *= vmax / sp;
        }
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        if (b->x > 1.0f) b->x = 1.0f, b->vx = -b->vx * 0.5f;
        if (b->x < -1.0f) b->x = -1.0f, b->vx = -b->vx * 0.5f;
        if (b->y > 1.0f) b->y = 1.0f, b->vy = -b->vy * 0.5f;
        if (b->y < -1.0f) b->y = -1.0f, b->vy = -b->vy * 0.5f;
    }
}

/* a bird's place in the buffer: 0 = newest .. 1 = oldest */
static float flock_pos(const bird_t *b)
{
    float p = F.center + b->x * F.width * 0.5f;
    return p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
}

/* cloud_dsp.c's CL_FLOCK_NEXT: the next bird in turn gives the new grain in slot `slot` its position and pan */
static void flock_next(int32_t *pos, int32_t *pan, uint32_t slot)
{
    uint32_t i = F.next++ % FL_N;
    const bird_t *b = &F.b[i];
    float y = b->y < -1.0f ? -1.0f : b->y > 1.0f ? 1.0f : b->y;
    *pos = (int32_t)(flock_pos(b) * 65535.0f);
    *pan = (int32_t)(y * 32767.0f);
    if (slot < FL_N)
        F.of_slot[slot] = (uint8_t)i;
}
