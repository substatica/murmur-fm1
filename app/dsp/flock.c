/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 murmur contributors */
/* The murmuration: a flock of birds, one per grain slot, that decides where each grain reads and where it sits in
 * the stereo field. Included by grain.c (one unit); no hardware, no libm.
 *
 * Space: x across the selected window of the buffer (-1 .. +1 = POSITION -/+ WIDTH / 2), y across the stereo field
 * (-1 left .. +1 right, scaled by SPREAD). Each new grain takes the next bird in turn: its x is where the grain
 * starts reading, its y the grain's pan. So the grains sound the flock's shape as it moves.
 *
 * STARLING (the default species) flies by its own rules, after the StarDisplay model (star_accel, below). The other
 * species: the birds follow Reynolds' boids rules (cohesion, alignment, separation), each with its neighbours rather than
 * the whole flock (so turns and thickenings ripple through it), plus what makes a murmuration rather than a swarm: a
 * wandering attractor the flock chases, a turning force around it so the flock wheels, a minimum speed (they never
 * hover), and a little noise. No walls: the flock may swoop out past the window's edges (or the stereo field's) and
 * is drawn gently back; a bird out there is not drawn and gives no grains (flock_next takes the next one in). SWIRL scales the forces and the top speed: 0 freezes the flock where it
 * is (grains still come from its frozen shape), 1 is a fast, restless flock. Updated every FL_EVERY chunks.
 *
 * FORM: the flock in 3D. Turned up from 0 the birds are drawn from the free murmuration into a formation (the
 * first eighth of the knob), then through a series of them, morphing from one to the next: SPHERE, TORUS (a coil
 * round a ring), HELIX (a double one), KNOT (a trefoil), CUBE, LISSAJOUS (a 3D Lissajous figure), WAVE (a sheet
 * with a ripple running across it), GYRO (three crossed rings, each spinning its own way), BLOOM (six petals,
 * cupping open and closed), VORTEX (a spinning funnel, faster at its narrow end), GALAXY (a two-armed spiral disc,
 * its arms winding and unwinding), HYPER (a tesseract turning through the fourth dimension, its inner and outer
 * cubes trading places), ICOSA (a breathing icosahedron, a smaller one spinning inside it), MOBIUS (a Möbius strip,
 * the birds running along its two edges and swapping through the twist), HOPF (three linked rings of the Hopf
 * fibration, turning in 4D so they slide through one another). The birds flow
 * along the curves, the formation tumbles about three axes, and it is seen in perspective; SWIRL sets the speed of
 * all of it. The projection is what sounds: x where the grain reads, y its pan, and its depth z its level (near:
 * full, far: 0.6). At FORM 0 nothing of this applies: the free flock, flat, at full level, as before. */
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
#define FL_NEAR_R2 0.36f                         /* neighbours: closer than sqrt of this (0.6: a third of the window) */
#define FL_OUT 1.0f                              /* past this (x or y) a bird is out of the window: unseen, silent */

#define FL_SHAPES GR_FORMS                       /* SPHERE .. GALAXY, HYPER ICOSA MOBIUS HOPF (fl_shape) */

typedef struct {
    float x, y, vx, vy;
    float z;                                     /* depth (FORM): -1 near .. +1 far, 0 in the free flock */
} bird_t;

static struct {
    bird_t b[FL_N];
    float ax, ay;                                 /* the attractor */
    float ph1, ph2, turn;                         /* its wander, and which way the flock wheels (+-1, drifting) */
    uint32_t rng, next, tick;
    float center, width;                          /* POSITION and WIDTH this chunk (0..1) */
    float form;                                   /* FORM this chunk (0..1) */
    float morph;                                  /* MORPH this chunk (0..1; 0: FORM rules) */
    uint8_t auto_a, auto_b;                       /* MORPH: from state a to state b (FL_FREE: the free flock) */
    float auto_m, auto_hold, auto_hold_for;       /* .. how far (0..1), held how long, to hold how long (s) */
    uint8_t shape_now;                            /* the formation nearest now (0..FL_SHAPES-1), for the screen */
    uint8_t motion;                               /* MODE: FL_FLOCK, or a playhead: FL_FWD, FL_REV */
    float scatter;                                /* SCATTER (0..1): each grain's start drawn at random along the path */
    uint8_t contain;                              /* OPTIONS' BIRDS: 1 INSIDE (kept in the window), 0 FREE (may fly out) */
    uint8_t s0, s1;                               /* the formation's two shapes and their mix, as last targeted */
    float sm;
    float off[FL_N], hgt[FL_N];                   /* GOOSE: each follower's lazy drift from its place in the V.
                                                   * STARLING: each bird's interaction radius, and its bank (sin, + left) */
    float st_o[FL_N], st_y[FL_N];                 /* FWD / REV: each star's place round the playhead (-1 .. 1), pan.
                                                   * STARLING, free (never at once): each bird's steering, x and y, as
                                                   * last worked out (ST_EVERY) */
    int8_t st_v[FL_N];                            /* .. its speed against the playhead (+-127: +-0.7; 0: to place) */
    float sweep_s;                                /* SPEED: one sweep of the window, seconds */
    float play_x;                                 /* the playhead, -1 (newest edge) .. +1 (oldest) */
    float strength;                               /* how far the birds are held to the formation (0 free .. 1) */
    float rot[3], flow;                           /* the formation's three rotation angles, its flow along the curve */
    uint8_t of_slot[FL_N];                        /* the bird each grain slot was started from */
    /* SPECIES (the free flock's, below) */
    uint8_t species, leader, sp_n;                      /* the species; GOOSE: the bird at the V's point */
    uint8_t slot[FL_N], at[FL_N];                 /* GOOSE: each bird's place in the V (0 the point, odd one arm, even
                                                   * the other, front to back), and the bird in each place */
    uint8_t lag[FL_N];                            /* DUNLIN: when the turn reaches each bird (10 ms steps) */
    float sp_t, sp_next;                          /* the species' clock (s, kept under 256: sp_prep), and its next event
                                                   * (a wave, a turn, a swap) */
    float sk_ph, arm_ph;                          /* STARLING's skitter in the wave (~6 Hz), GOOSE's arms opening and
                                                   * closing: their phases (0 .. 2 pi) */
    float wave_x, wave_v;                         /* STARLING: the agitation wave's place across, and its speed (0: none) */
    float h0x, h0y, h1x, h1y, turn_t0;            /* DUNLIN: the heading before the turn and after it, and when */
    float vhx, vhy;                               /* GOOSE: the V's heading, lagging the leader's (~1.2 s) */
    float g_u, g_wait, g_d, g_y0, g_y1;           /* GOOSE: the pass (the leader's way along it, the wait off the window
                                                   * after it, its way: -1 FORWARD, toward the newest, +1 back; its
                                                   * height in and out) */
    uint8_t g_on;                                 /* .. 0: not flying passes yet (the next starts one, the V placed) */
    uint8_t sp_was;                               /* the species last step (a change: off, hgt afresh) */
    uint8_t st_ok, st_ph;                         /* STARLING: the steering in st_o / st_y is current (0: all afresh
                                                   * next step), and which quarter of the birds works theirs out next */
    float roost_u, roost_a;                       /* SWALLOW: how far down the funnel (0..1, round), its turn */
    float vmax;                                   /* (this step's top speed) */
} F;

static inline float fl_rand(void)                 /* -0.5 .. 0.5 */
{
    F.rng = F.rng * 1664525u + 1013904223u;
    return (float)(int32_t)(F.rng >> 8) * (1.0f / 16777216.0f) - 0.5f;
}

/* sin on [-pi, pi], parabolic with a correction: error < 0.001. Further out, x is brought in a turn at a time, so every
 * phase given it wraps: one that ran on (a clock's, times a rate) cost more each second it ran. (fl_sin, fl_cos and
 * fl_sqrt always inlined: on the FM-1 fl_shape, left in the flash, calls them too, and a direct call from there does not
 * reach the engine's RAM code) */
static inline __attribute__((always_inline)) float fl_sin(float x)
{
    float y;
    while (x > 3.14159265f)
        x -= 6.2831853f;
    while (x < -3.14159265f)
        x += 6.2831853f;
    y = 1.27323954f * x - 0.40528473f * x * (x < 0.0f ? -x : x);
    return 0.225f * (y * (y < 0.0f ? -y : y) - y) + y;
}

static inline __attribute__((always_inline)) float fl_sqrt(float v)   /* Newton from a bit-level guess; v >= 0 */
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

static float fl_rsqrt(float v)                    /* 1/sqrt(v), no division: a bit-level guess and two Newton steps
                                                   * (error < 0.0005%); v > 0 */
{
    union { float f; uint32_t u; } c = {v};
    float h = 0.5f * v, r;
    c.u = 0x5F375A86u - (c.u >> 1);
    r = c.f;
    r *= 1.5f - h * r * r;
    return r * (1.5f - h * r * r);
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
        F.b[i].z = 0.0f;
        F.of_slot[i] = (uint8_t)i;
    }
    F.form = F.strength = F.morph = 0.0f;
    F.auto_a = F.auto_b = 0;                      /* (MORPH starts from the sphere, held briefly) */
    F.auto_m = 1.0f;
    F.auto_hold = 0.0f;
    F.auto_hold_for = 2.0f;
    F.shape_now = 0;
    F.motion = 0;
    F.sweep_s = 2.0f;
    F.play_x = 1.0f;
    F.scatter = 0.0f;
    F.s0 = F.s1 = 0;
    F.sm = 0.0f;
    for (i = 0; i < FL_N; i++) {
        F.off[i] = F.hgt[i] = 0.0f;
        F.st_v[i] = 0;                            /* (FWD / REV: each star placed at random when it's first needed) */
    }
    F.rot[0] = F.rot[1] = F.rot[2] = F.flow = 0.0f;
    F.ax = F.ay = 0.0f;
    F.ph1 = 0.0f;
    F.ph2 = 1.7f;
    F.turn = 1.0f;
    F.next = 0;
    F.tick = 0;
    F.species = 0;
    F.leader = F.sp_n = F.g_on = 0;
    F.sp_was = 0xFFu;
    F.st_ok = F.st_ph = 0;
    F.g_d = F.g_u = F.g_wait = 0.0f;
    for (i = 0; i < FL_N; i++)
        F.slot[i] = F.at[i] = (uint8_t)i;
    F.sp_t = 0.0f;
    F.sp_next = 3.0f;
    F.sk_ph = F.arm_ph = 0.0f;
    F.wave_v = 0.0f;
    F.wave_x = 0.0f;
    F.h0x = F.h1x = 1.0f;
    F.vhx = 1.0f;
    F.vhy = 0.0f;
    F.h0y = F.h1y = 0.0f;
    F.turn_t0 = -10.0f;
    F.roost_u = F.roost_a = 0.0f;
    F.vmax = 1.0f;
    for (i = 0; i < FL_N; i++)
        F.lag[i] = 0;
    F.center = 0.25f;
    F.width = 0.2f;
}

/* ------------------------------------------------------------- FORM --- */
static inline __attribute__((always_inline)) float fl_cos(float x) { return fl_sin(x + 1.5707963f); }

/* the cube's 24 points: its 8 corners, its 12 edges' middles, 4 of its faces' middles */
static const int8_t FL_CUBE[24][3] = {
    {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1},
    {0, -1, -1}, {1, 0, -1}, {0, 1, -1}, {-1, 0, -1}, {0, -1, 1}, {1, 0, 1}, {0, 1, 1}, {-1, 0, 1},
    {-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {-1, 0, 0},
};
_Static_assert(FL_N == 24, "FL_CUBE has a point a bird");

/* bird i's place on formation s (0..FL_SHAPES-1), the birds flowing along it by `flow` (radians); about +-0.85.
 * (flow wraps at 20 pi: every multiple of it here is a multiple of 0.1, so nothing jumps at the wrap) */
static void fl_shape(uint32_t s, float fi, float flow, float *p)   /* fi: the place along it, 0 .. FL_N (fractional) */
{
    uint32_t i = (uint32_t)fi % FL_N;
    float u = fi / (float)FL_N, th = 6.2831853f * u;
    switch (s) {
    case 0: {                                     /* SPHERE: a Fibonacci spiral over it, turning */
        float yy = 1.0f - 2.0f * (fi - (float)(uint32_t)(fi / (float)FL_N) * (float)FL_N + 0.5f) / (float)FL_N, r;
        yy = yy < -1.0f ? -1.0f : yy > 1.0f ? 1.0f : yy;
        r = fl_sqrt(1.0f - yy * yy);
        float a = fi * 2.3999632f + flow;
        p[0] = 0.8f * r * fl_cos(a);
        p[1] = 0.8f * yy;
        p[2] = 0.8f * r * fl_sin(a);
        break;
    }
    case 1: {                                     /* TORUS: a coil five times round a ring, running along it */
        float t = th + flow * 0.5f, psi = 5.0f * t, rr = 0.55f + 0.25f * fl_cos(psi);
        p[0] = rr * fl_cos(t);
        p[1] = rr * fl_sin(t);
        p[2] = 0.25f * fl_sin(psi);
        break;
    }
    case 2: {                                     /* HELIX: two strands, a turn and a half, twisting */
        float v = (fi - (float)(i & 1u)) * 0.5f / (float)(FL_N / 2), a = v * 9.424778f + flow + (i & 1u ? 3.1415927f : 0.0f);
        p[0] = 1.5f * (v - 0.46f);
        p[1] = 0.45f * fl_cos(a);
        p[2] = 0.45f * fl_sin(a);
        break;
    }
    case 3: {                                     /* KNOT: a trefoil, the birds travelling round it */
        float t = th + flow * 0.3f;
        p[0] = 0.27f * (fl_sin(t) + 2.0f * fl_sin(2.0f * t));
        p[1] = 0.27f * (fl_cos(t) - 2.0f * fl_cos(2.0f * t));
        p[2] = -0.35f * fl_sin(3.0f * t);
        break;
    }
    case 4:                                       /* CUBE: corners, edges, faces (rigid: it only tumbles) */
        p[0] = 0.5f * (float)FL_CUBE[i][0];
        p[1] = 0.5f * (float)FL_CUBE[i][1];
        p[2] = 0.5f * (float)FL_CUBE[i][2];
        break;
    case 5: {                                     /* LISSAJOUS: 3 : 2 : 5, its phases drifting */
        p[0] = 0.8f * fl_sin(3.0f * th + flow);
        p[1] = 0.8f * fl_sin(2.0f * th);
        p[2] = 0.8f * fl_sin(5.0f * th + 0.7f * flow);
        break;
    }
    case 6: {                                     /* WAVE: a 6 x 4 sheet, a ripple running across it on a slant */
        float c = (float)(i % 6u), r = (float)(i / 6u), x = -0.75f + 0.3f * c, z = -0.45f + 0.3f * r;
        p[0] = x;
        p[1] = 0.32f * fl_sin(2.6f * x + 1.8f * z - 2.0f * flow);
        p[2] = z;
        break;
    }
    case 7: {                                     /* GYRO: three crossed rings of 8, each spinning, the middle one the
                                                   * other way and faster */
        uint32_t k = i / 8u;
        float a = 6.2831853f * (fi - (float)(k * 8u)) / 8.0f + flow * (k == 0u ? 1.0f : k == 1u ? -1.5f : 0.7f);
        float ca = 0.72f * fl_cos(a), sa = 0.72f * fl_sin(a);
        p[0] = k == 2u ? 0.0f : ca;
        p[1] = k == 0u ? sa : k == 1u ? 0.0f : ca;
        p[2] = k == 0u ? 0.0f : sa;
        break;
    }
    case 8: {                                     /* BLOOM: six petals (|sin 3t|), the birds running round them, the
                                                   * petals cupping up and down as it breathes */
        float t = th + flow * 0.2f, s3 = fl_sin(3.0f * t), r = 0.85f * (s3 < 0.0f ? -s3 : s3);
        p[0] = r * fl_cos(t);
        p[1] = r * fl_sin(t);
        p[2] = 0.6f * fl_sin(flow * 0.7f) * (r * r - 0.25f);
        break;
    }
    case 9: {                                     /* VORTEX: a funnel, narrow at one end, three turns down it, spinning
                                                   * faster toward the narrow end */
        float r = 0.12f + 0.6f * u, a = 18.849556f * u + flow * (2.0f - 1.4f * u);
        p[0] = 1.5f * (u - 0.5f);
        p[1] = r * fl_cos(a);
        p[2] = r * fl_sin(a);
        break;
    }
    case 11: {                                    /* HYPER: a tesseract. Birds 0..15 its corners (+-1 by the bits of i),
                                                   * 16..23 the middles of its 8 cubic cells; turned in the x-w and z-w
                                                   * planes, then seen in perspective from the fourth dimension (near
                                                   * in w: bigger), so the inner cube swells out to become the outer */
        float v[4], a = flow * 0.5f, b = flow * 0.3f, ca = fl_cos(a), sa = fl_sin(a), cb = fl_cos(b), sb = fl_sin(b);
        float x, w, z, d;
        if (i < 16u) {
            uint32_t k;
            for (k = 0; k < 4u; k++)
                v[k] = i & (1u << k) ? 1.0f : -1.0f;
        } else {
            uint32_t c = i - 16u;
            v[0] = v[1] = v[2] = v[3] = 0.0f;
            v[c >> 1] = c & 1u ? 1.0f : -1.0f;
        }
        x = v[0] * ca - v[3] * sa;                /* x-w */
        w = v[0] * sa + v[3] * ca;
        z = v[2] * cb - w * sb;                   /* z-w */
        w = v[2] * sb + w * cb;
        d = 1.9f / (3.2f - w);
        p[0] = 0.52f * x * d;
        p[1] = 0.52f * v[1] * d;
        p[2] = 0.52f * z * d;
        break;
    }
    case 12: {                                    /* ICOSA: birds 0..11 an icosahedron's corners (0, +-1, +-phi,
                                                   * cycled), breathing out and in; 12..23 a small one inside, spinning
                                                   * the other way */
        uint32_t j = i % 12u, c = j >> 2;
        float q[3], e0 = j & 1u ? -1.0f : 1.0f, e1 = j & 2u ? -1.6180340f : 1.6180340f;
        q[c] = 0.0f;
        q[(c + 1u) % 3u] = e0;
        q[(c + 2u) % 3u] = e1;
        if (i < 12u) {
            float r = 0.42f * (1.0f + 0.18f * fl_sin(flow * 0.7f));   /* (1.902: the corners' radius) */
            p[0] = q[0] * r;
            p[1] = q[1] * r;
            p[2] = q[2] * r;
        } else {
            float a = -flow * 0.8f, ca = fl_cos(a), sa = fl_sin(a), r = 0.16f;
            p[0] = (q[0] * ca - q[2] * sa) * r;
            p[1] = q[1] * r;
            p[2] = (q[0] * sa + q[2] * ca) * r;
        }
        break;
    }
    case 13: {                                    /* MOBIUS: a strip with a half twist; even birds along one edge, odd
                                                   * the other, running round it (a lap: each comes back on the other
                                                   * edge, as on a Mobius strip) */
        float side = i & 1u ? -0.28f : 0.28f, t = 6.2831853f * (fi - (float)(i & 1u)) / (float)FL_N + flow * 0.2f;
        float h = 0.5f * t, rr = 0.58f + side * fl_cos(h);
        p[0] = rr * fl_cos(t);
        p[1] = rr * fl_sin(t);
        p[2] = side * fl_sin(h);
        break;
    }
    case 14: {                                    /* HOPF: three fibres of the Hopf fibration (circles on the 3-sphere,
                                                   * each linked through the others), 8 birds running round each; the
                                                   * 3-sphere turned in the y-w plane and seen from the fourth
                                                   * dimension, so the rings swell, shrink and slide through each other */
        static const float ETA[3] = {0.35f, 0.8f, 1.25f}, OFF[3] = {0.0f, 2.094395f, 4.188790f};
        uint32_t k = i / 8u;
        float t = 6.2831853f * (fi - (float)(k * 8u)) / 8.0f + flow * 0.5f, ce = fl_cos(ETA[k]), se = fl_sin(ETA[k]);
        float x1 = ce * fl_cos(t + OFF[k]), x2 = ce * fl_sin(t + OFF[k]), x3 = se * fl_cos(t), x4 = se * fl_sin(t);
        float a = flow * 0.4f, ca = fl_cos(a), sa = fl_sin(a), y = x2 * ca - x4 * sa, w = x2 * sa + x4 * ca;
        float d = 0.95f / (1.6f - w);
        p[0] = x1 * d;
        p[1] = y * d;
        p[2] = x3 * d;
        break;
    }
    case 10: {                                    /* GALAXY: two arms (odd and even birds) out from the middle of a disc,
                                                   * turning, their winding breathing in and out */
        float v = (fi - (float)(i & 1u)) / (float)(FL_N - 2), r = 0.1f + 0.75f * v;
        float a = (3.5f + 1.5f * fl_sin(flow * 0.3f)) * v + (i & 1u ? 3.1415927f : 0.0f) + flow * 0.6f;
        p[0] = r * fl_cos(a);
        p[1] = r * fl_sin(a);
        p[2] = 0.1f * fl_sin(2.0f * a) * (1.0f - v);
        break;
    }
    default:
        p[0] = p[1] = p[2] = 0.0f;
        break;
    }
}

/* FORM 0..1 -> how strongly the birds keep to a formation, and which (0 .. FL_SHAPES-1, fractional: a morph) */
static void fl_form_map(float form, float *strength, float *shape)
{
    *strength = form * 8.0f > 1.0f ? 1.0f : form * 8.0f;
    *shape = form <= 0.125f ? 0.0f : (form - 0.125f) / 0.875f * (float)(FL_SHAPES - 1);
}

/* MORPH: the flock wanders between the formations by itself. States 0..FL_SHAPES-1 the formations, FL_SHAPES the free
 * flock; from one state to another (any other, at random) the birds glide straight there, eased in and out, then
 * hold it. MORPH 0..1: the holds from ~12 s down to ~1 s, the glides from ~6 s down to ~1 s (each hold +-40 %, at
 * random). Runs whatever SWIRL is (SWIRL moves the shapes; MORPH changes them) */
#define FL_FREE FL_SHAPES
static void fl_auto_step(float morph, float dt)
{
    if (F.auto_m < 1.0f) {                        /* gliding */
        F.auto_m += dt / (0.8f + 5.2f * (1.0f - morph));
        if (F.auto_m > 1.0f)
            F.auto_m = 1.0f;
        return;
    }
    F.auto_hold += dt;
    if (F.auto_hold < F.auto_hold_for)
        return;
    F.auto_a = F.auto_b;                          /* the next destination: any other state */
    F.auto_b = (uint8_t)((F.auto_a + 1u + (uint32_t)((fl_rand() + 0.5f) * (float)FL_SHAPES * 0.999f)) %
                         (FL_SHAPES + 1u));
    F.auto_m = 0.0f;
    F.auto_hold = 0.0f;
    F.auto_hold_for = (0.6f + 11.4f * (1.0f - morph)) * (1.0f + 0.8f * fl_rand());
}

/* the formation now: strength, and the two shapes morphed between (m: 0 all s0 .. 1 all s1) */
static void fl_formation(float morph, float *strength, uint32_t *s0, uint32_t *s1, float *m)
{
    if (morph > 0.001f) {                         /* MORPH: between two states, eased */
        float e = F.auto_m * F.auto_m * (3.0f - 2.0f * F.auto_m);
        uint32_t a = F.auto_a, b = F.auto_b;
        float sa = a == FL_FREE ? 0.0f : 1.0f, sb = b == FL_FREE ? 0.0f : 1.0f;
        *strength = sa + (sb - sa) * e;
        *s0 = a == FL_FREE ? b : a;               /* (to or from the free flock: one shape, faded in or out) */
        *s1 = b == FL_FREE ? *s0 : b;
        *m = e;
    } else {                                      /* FORM: the knob, neighbours morphed */
        float shape;
        fl_form_map(F.form, strength, &shape);
        *s0 = (uint32_t)shape;
        *s1 = *s0 + 1u < FL_SHAPES ? *s0 + 1u : *s0;
        *m = shape - (float)*s0;
    }
    F.shape_now = (uint8_t)(*m < 0.5f ? *s0 : *s1);
}

/* every bird's target: the formation (two morphed), turned about x, y and z, in perspective -> x, y in the window
 * and the stereo field (-1..1), z its depth */
/* the point fi (0 .. FL_N, fractional) along the formation (two morphed), turned by rot[] (cos, sin of each angle),
 * in perspective -> t: x, y in the window and the stereo field (-1..1), z its depth */
static void fl_point(uint32_t s0, uint32_t s1, float m, float fi, const float *rot, float *t)
{
    float p[3], q[3], x, y, z, d;
    GR_FAR(fl_shape)(s0, fi, F.flow, p);
    if (m > 0.0f && s1 != s0) {
        GR_FAR(fl_shape)(s1, fi, F.flow, q);
        p[0] += (q[0] - p[0]) * m;
        p[1] += (q[1] - p[1]) * m;
        p[2] += (q[2] - p[2]) * m;
    }
    y = p[1] * rot[0] - p[2] * rot[1];            /* about x */
    z = p[1] * rot[1] + p[2] * rot[0];
    x = p[0] * rot[2] + z * rot[3];               /* about y */
    z = -p[0] * rot[3] + z * rot[2];
    d = x * rot[4] - y * rot[5];                  /* about z */
    y = x * rot[5] + y * rot[4];
    x = d;
    d = 1.0f / (1.0f + 0.35f * z);                /* perspective: near is bigger */
    x *= d * 1.05f;
    y *= d * 1.05f;
    t[0] = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
    t[1] = y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y;
    t[2] = z < -1.0f ? -1.0f : z > 1.0f ? 1.0f : z;
}

static void fl_rot(float *rot)                    /* the formation's turn now: cos, sin about x, y, z */
{
    uint32_t k;
    for (k = 0; k < 3u; k++) {
        rot[2u * k] = fl_cos(F.rot[k]);
        rot[2u * k + 1u] = fl_sin(F.rot[k]);
    }
}

/* every bird's target: its own point along the formation */
static void fl_targets(uint32_t s0, uint32_t s1, float m, float t[FL_N][3])
{
    uint32_t i;
    float rot[6];
    fl_rot(rot);
    F.s0 = (uint8_t)s0;                           /* (kept for flock_next: SCATTER's points along the same path) */
    F.s1 = (uint8_t)s1;
    F.sm = m;
    for (i = 0; i < FL_N; i++)
        fl_point(s0, s1, m, (float)i, rot, t[i]);
}

/* MODE FWD / REV: plain scanning granular, seen as flying through a field of stars. A playhead sweeps the window,
 * FORWARD from its oldest edge to its newest (then round again), REVERSE the other way, one sweep in SPEED's seconds.
 * The birds are stars round it (SWIRL the field's width, curved: 0 a tight playhead, wide from early on, .. the whole
 * window either side), each at
 * a random place and pan, each at its own speed: the near ones (drawn larger, a little louder) pass faster than the
 * playhead, the far ones slower, so the field shifts against itself (parallax), never a grid moving as one. A star
 * that leaves the field comes back at its other edge as a new one: a new pan, speed and depth. Each grain still
 * plays forwards; only where they start moves (and SCATTER, flock_next, throws each one further along the path) */
#define FL_FLOCK 0
#define FL_FWD 1
#define FL_REV 2
static void fl_star(uint32_t i, float o)          /* star i, new, at o round the playhead */
{
    int32_t v = (int32_t)(fl_rand() * 254.0f);
    F.st_o[i] = o;
    F.st_y[i] = fl_rand() * 1.9f;
    F.st_v[i] = (int8_t)(v == 0 ? 1 : v < -127 ? -127 : v > 127 ? 127 : v);
}

static void fl_motion_step(float swirl, float dt)
{
    uint32_t i;
    float u = 1.0f - swirl, dx = 2.0f * dt / (F.sweep_s > 0.05f ? F.sweep_s : 0.05f);
    float sc = 1.0f - 0.95f * u * u * u;          /* the field's width: 0.05 (SWIRL 0, a tight playhead), half the
                                                   * window by 0.2, 0.8 at its default 0.4: spread, not bunched */
    float dir = F.motion == FL_FWD ? -1.0f : 1.0f; /* (x: -1 newest .. +1 oldest; forward plays toward the newest) */
    F.play_x += dir * dx;
    if (F.play_x < -1.0f)
        F.play_x += 2.0f;
    if (F.play_x > 1.0f)
        F.play_x -= 2.0f;
    F.strength = 0.0f;
    for (i = 0; i < FL_N; i++) {
        bird_t *b = &F.b[i];
        float v, o, x;
        if (F.st_v[i] == 0)
            fl_star(i, fl_rand() * 2.0f);
        /* its speed against the playhead's: up to 0.7 of it either way across the whole field (narrower, as SWIRL
         * narrows it), and a drift of its own, so a slow sweep still moves */
        v = (float)F.st_v[i] * (0.7f / 127.0f);
        o = F.st_o[i] + dir * v * (dx + 0.08f * dt);
        if (o > 1.0f)                             /* out of the field: a new star at its other edge */
            fl_star(i, o - 2.0f);
        else if (o < -1.0f)
            fl_star(i, o + 2.0f);
        else
            F.st_o[i] = o;
        F.st_y[i] += fl_rand() * 0.06f * dt;      /* (a faint shimmer up and down the stereo field) */
        x = F.play_x + F.st_o[i] * sc;
        while (x > 1.0f)                          /* round the window, as the playhead */
            x -= 2.0f;
        while (x < -1.0f)
            x += 2.0f;
        b->x = x;
        b->y = F.st_y[i] < -1.0f ? -1.0f : F.st_y[i] > 1.0f ? 1.0f : F.st_y[i];
        b->z = -(float)F.st_v[i] * (0.9f / 127.0f);   /* (depth: the fast ones near, -0.9, the slow ones far) */
        b->vx = b->vy = 0.0f;
    }
}

/* SPECIES: how the free flock flies (MODE MURMUR; it gives way as FORM draws the birds into a formation). From
 * what is known of each (docs/SOURCES.md 19), simplified:
 *   STARLING  the murmuration, flown by the rules of Hemelrijk's StarDisplay model (star_accel), and now and then
 *             an agitation wave: a band of birds skittering side to side sweeps across the flock (as when a falcon
 *             is near), the grains in it fluttering across the stereo field
 *   DUNLIN    a tight, fast flock that turns all at once: one bird turns and the turn sweeps through the rest in
 *             well under a second; each bird flashes (its grains louder) as it turns
 *   GOOSE     a V, flying passes: in from off the window, across, off the other side, and back the other way;
 *             the grains come down the V from its point, one arm then the other, as the wingbeats ripple down
 *             it: a strum
 *   PIGEON    a hierarchy: one leader, each other bird following the one above it, so every move echoes down the
 *             ranks a little later
 *   JACKDAW   pairs: each bird flies beside its mate, so the grains come in twos, a little apart
 *   SWALLOW   a funnel: the flock circles, spiralling in and faster, down into the roost (the grains drawn to one
 *             place), then bursts out again */
#define SP_STARLING 0
#define SP_DUNLIN 1
#define SP_GOOSE 2
#define SP_PIGEON 3
#define SP_JACKDAW 4
#define SP_SWALLOW 5
#define SP_N 6

static void sp_unit(float *x, float *y)          /* to length 1 (or along x, if nothing) */
{
    float l = fl_sqrt(*x * *x + *y * *y);
    if (l < 1e-6f) {
        *x = 1.0f;
        *y = 0.0f;
        return;
    }
    *x /= l;
    *y /= l;
}

/* GOOSE flies passes: the V comes in from off the window on one side, flies straight across (a gentle slant up or
 * down the stereo field) and off the other; when the last bird is out, a second or two later it comes back the other
 * way, as if it had turned round out of sight. FORWARD (toward the newest) then back, in turn. The leader is on the
 * pass's path; the others follow in the V (sp_target). From 1.25 outside the window to 2.05 past it: all of the V in
 * at the start and out at the end */
#define GOOSE_IN 1.25f
#define GOOSE_LEN 3.3f
static int sp_target(uint32_t i, float *tx, float *ty);
static void goose_path(float u, float *x, float *y, float *hx, float *hy)
{
    float s = u / GOOSE_LEN, dy;
    s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
    *x = F.g_d * (u - GOOSE_IN);
    *y = F.g_y0 + (F.g_y1 - F.g_y0) * s * s * (3.0f - 2.0f * s);
    dy = (F.g_y1 - F.g_y0) * 6.0f * s * (1.0f - s) / GOOSE_LEN;
    *hx = F.g_d;
    *hy = dy;
    sp_unit(hx, hy);
}

/* turned round, off the window: the other way now (the first pass FORWARD), a new height; the lead passed on (the
 * front bird of one arm, each arm in turn, takes the point; that arm moves up a place, the old leader to its back:
 * no bird changes sides); the V placed, all of it out of sight, flying */
static void goose_turn(void)
{
    uint32_t s0 = 1u + (F.sp_n++ & 1u), last = s0, s1, i;
    uint8_t old = F.at[0];
    float x, y, hx, hy, sp = 0.25f + 0.5f * F.vmax;
    if (F.g_on == 1u && F.g_d != 0.0f) {          /* (not the first pass) */
        while (last + 2u < FL_N)
            last += 2u;
        for (s1 = s0; s1 <= last; s1 += 2u) {
            uint32_t to = s1 == s0 ? 0u : s1 - 2u;
            F.at[to] = F.at[s1];
            F.slot[F.at[to]] = (uint8_t)to;
        }
        F.at[last] = old;
        F.slot[old] = (uint8_t)last;
        F.leader = F.at[0];
    }
    F.g_d = F.g_d < 0.0f ? 1.0f : -1.0f;          /* (0, before the first: FORWARD) */
    F.g_u = 0.0f;
    F.g_wait = 0.0f;
    F.g_y0 = fl_rand() * 0.8f;                    /* (-0.4 .. 0.4) */
    F.g_y1 = fl_rand() * 0.8f;
    goose_path(0.0f, &x, &y, &hx, &hy);
    F.vhx = hx;
    F.vhy = hy;
    F.b[F.leader].x = x;
    F.b[F.leader].y = y;
    for (i = 0; i < FL_N; i++) {
        bird_t *b = &F.b[i];
        float tx, ty;
        if (i != F.leader && sp_target(i, &tx, &ty)) {
            b->x = tx;
            b->y = ty;
        }
        b->vx = hx * sp;
        b->vy = hy * sp;
    }
}

/* the species' events and clocks, once a step */
static void sp_prep(float swirl, float dt)
{
    float pace = 0.3f + swirl;                    /* (SWIRL: how often things happen, as how fast they fly) */
    uint32_t i;
    F.sp_t += dt;
    if (F.sp_t >= 256.0f) {                       /* (the clock kept under 256 s, and the times read against it moved
                                                   * with it: run on, at 65,536 s (~18 h) its float's step passed twice
                                                   * dt, adding dt changed nothing, and it stopped, and the waves and
                                                   * turns with it. A wave or turn due, or one under way, moves exactly;
                                                   * one long past stays past) */
        F.sp_t -= 256.0f;
        F.sp_next = F.sp_next > 256.0f ? F.sp_next - 256.0f : 0.0f;
        F.turn_t0 = F.turn_t0 > 246.0f ? F.turn_t0 - 256.0f : -10.0f;
    }
    F.sk_ph += dt * 38.0f;                        /* (their own phases, not the clock times a rate: run on, that made
    F.arm_ph += dt * 0.23f;                        * fl_sin slower by the second, and VAST's waves overran in ~10 min) */
    if (F.sk_ph > 6.2831853f)
        F.sk_ph -= 6.2831853f;
    if (F.arm_ph > 6.2831853f)
        F.arm_ph -= 6.2831853f;
    if (F.species != SP_GOOSE)
        F.g_on = 0;                               /* (GOOSE again later: a new pass, from off the window) */
    switch (F.species) {
    case SP_STARLING:
        if (F.wave_v != 0.0f) {                   /* a wave crossing: until it is past the far side */
            F.wave_x += F.wave_v * dt;
            if (F.wave_x > 1.4f || F.wave_x < -1.4f)
                F.wave_v = 0.0f;
        } else if (F.sp_t >= F.sp_next) {         /* the next, from one side or the other, every 4 .. 10 s */
            F.wave_v = (fl_rand() > 0.0f ? 1.0f : -1.0f) * (1.2f + 1.6f * swirl);
            F.wave_x = F.wave_v > 0.0f ? -1.4f : 1.4f;
            F.sp_next = F.sp_t + (7.0f + 6.0f * fl_rand()) / pace;
        }
        break;
    case SP_DUNLIN:
        if (F.sp_t >= F.sp_next) {                /* a turn: to a new heading, from one bird, out through the rest */
            float mx = 0.0f, my = 0.0f, tx, ty, a = fl_rand() * 2.0f, c = fl_cos(a), sn = fl_sin(a);
            uint32_t k = (uint32_t)((fl_rand() + 0.5f) * (float)(FL_N - 1));
            float hx, hy;
            for (i = 0; i < FL_N; i++) {
                mx += F.b[i].x * (1.0f / FL_N);
                my += F.b[i].y * (1.0f / FL_N);
            }
            tx = F.ax - mx;                       /* (from the flock toward the attractor, give or take 60 degrees) */
            ty = F.ay - my;
            sp_unit(&tx, &ty);
            hx = tx * c - ty * sn;
            hy = tx * sn + ty * c;
            F.h0x = F.h1x;                        /* (from the last turn's heading: well under way by now) */
            F.h0y = F.h1y;
            F.h1x = hx;
            F.h1y = hy;
            F.turn_t0 = F.sp_t;
            k = k < FL_N ? k : FL_N - 1u;
            for (i = 0; i < FL_N; i++) {          /* the wave: 0.4 s across the whole window */
                float qx = F.b[i].x - F.b[k].x, qy = F.b[i].y - F.b[k].y, d = fl_sqrt(qx * qx + qy * qy) * 0.2f;
                d = d > 2.5f ? 2.5f : d;
                F.lag[i] = (uint8_t)(d * 100.0f);
            }
            F.sp_next = F.sp_t + (1.6f + 1.2f * fl_rand()) / pace;
        }
        break;
    case SP_GOOSE:
        if (!F.g_on) {                            /* (just turned GOOSE: a pass begins, off the window) */
            F.g_on = 1;
            goose_turn();
        } else if (F.g_wait > 0.0f) {             /* off the window, turning round unseen: then back the other way */
            F.g_wait -= dt;
            if (F.g_wait <= 0.0f)
                goose_turn();
        } else {
            F.g_u += (0.25f + 0.5f * F.vmax) * dt; /* (SWIRL: their speed, a pass in ~10 s .. 2 s) */
            if (F.g_u >= GOOSE_LEN)
                F.g_wait = (1.0f + fl_rand() + 0.5f) / (0.5f + 0.5f * pace);   /* (1 .. 2 s at noon) */
        }
        {                                         /* the V turns lazily after its leader: its heading eased toward
                                                   * the leader's over ~1.2 s, never swung round at once */
            float lx = F.b[F.leader].vx, ly = F.b[F.leader].vy, kh = dt / 1.2f;
            sp_unit(&lx, &ly);
            F.vhx += (lx - F.vhx) * kh;
            F.vhy += (ly - F.vhy) * kh;
            if (F.vhx * F.vhx + F.vhy * F.vhy < 1e-4f)
                F.vhx = lx, F.vhy = ly;
            sp_unit(&F.vhx, &F.vhy);
        }
        for (i = 0; i < FL_N; i++) {              /* each follower's lazy drift from its place: a slow random walk
                                                   * (off: along the arm, hgt: out from it; FWD / REV's, unused here) */
            F.off[i] += fl_rand() * 1.6f * dt - F.off[i] * 0.25f * dt;
            F.hgt[i] += fl_rand() * 1.6f * dt - F.hgt[i] * 0.25f * dt;
            F.off[i] = F.off[i] < -0.5f ? -0.5f : F.off[i] > 0.5f ? 0.5f : F.off[i];
            F.hgt[i] = F.hgt[i] < -0.5f ? -0.5f : F.hgt[i] > 0.5f ? 0.5f : F.hgt[i];
        }
        break;
    case SP_SWALLOW: {
        float r;
        F.roost_u += dt * pace / 12.0f;           /* down the funnel in ~10 s, out in ~3 */
        if (F.roost_u >= 1.0f)
            F.roost_u -= 1.0f;
        r = F.roost_u < 0.75f ? 0.9f - 0.84f * F.roost_u / 0.75f : 0.06f + 0.84f * (F.roost_u - 0.75f) / 0.25f;
        F.roost_a += dt * (0.6f + 1.6f * swirl) * 0.4f / (r + 0.15f);   /* (faster as it narrows) */
        if (F.roost_a > 6.2831853f)
            F.roost_a -= 6.2831853f;
        break;
    }
    default: break;
    }
}

/* GOOSE's leader: on the pass's path (held at its end while the V turns round, out of sight) */
static void goose_lead(bird_t *b, float dt)
{
    float x, y, hx, hy, sp = 0.25f + 0.5f * F.vmax;
    goose_path(F.g_u, &x, &y, &hx, &hy);
    b->vx = hx * sp;
    b->vy = hy * sp;
    b->x = x - b->vx * dt;                        /* (the step after this adds the speed back) */
    b->y = y - b->vy * dt;
}

/* a bird's own forces from its species (added to the boids' ones) */
static void sp_force(uint32_t i, const bird_t *b, float *fx, float *fy)
{
    switch (F.species) {
    case SP_STARLING:
        if (F.wave_v != 0.0f) {                   /* in the band: skittering, side to side, each its own way */
            float d = b->x - F.wave_x;
            if (d < 0.2f && d > -0.2f) {
                float z = fl_sin(F.sk_ph + (float)i * 2.1f) * (1.0f - d * d * 25.0f);
                *fy += z * 30.0f;
            }
        }
        break;
    case SP_DUNLIN: {                             /* the heading it has turned to (or not yet), at speed; tight */
        int turned = F.sp_t - F.turn_t0 >= (float)F.lag[i] * 0.01f;
        float hx = turned ? F.h1x : F.h0x, hy = turned ? F.h1y : F.h0y;
        *fx += (hx * F.vmax * 0.8f - b->vx) * 3.0f;
        *fy += (hy * F.vmax * 0.8f - b->vy) * 3.0f;
        break;
    }
    case SP_PIGEON:
        if (i == 0u) {                            /* the leader: decided, straight for the attractor */
            *fx += (F.ax - b->x) * 1.5f;
            *fy += (F.ay - b->y) * 1.5f;
        } else {                                  /* each after the one above it, a little behind */
            const bird_t *u = &F.b[(i - 1u) / 2u];
            float dx = u->vx, dy = u->vy;
            sp_unit(&dx, &dy);
            *fx += (u->x - dx * 0.1f - b->x) * 4.0f + (u->vx - b->vx) * 2.0f;
            *fy += (u->y - dy * 0.1f - b->y) * 4.0f + (u->vy - b->vy) * 2.0f;
        }
        break;
    case SP_JACKDAW:
        if (i & 1u) {                             /* beside its mate (the bird before it), matching it */
            const bird_t *m = &F.b[i - 1u];
            float dx = m->vx, dy = m->vy;
            sp_unit(&dx, &dy);
            *fx += (m->x - dy * 0.07f - b->x) * 14.0f + (m->vx - b->vx) * 5.0f;
            *fy += (m->y + dx * 0.07f - b->y) * 14.0f + (m->vy - b->vy) * 5.0f;
        }
        break;
    default: break;
    }
}

/* a bird's place, for the species that fly in a shape (GOOSE's V, SWALLOW's funnel): 1, and where; else 0 */
static int sp_target(uint32_t i, float *tx, float *ty)
{
    if (F.species == SP_GOOSE) {
        const bird_t *l = &F.b[F.leader];
        uint32_t r = F.slot[i];
        float dx = F.vhx, dy = F.vhy, k = (float)((r + 1u) / 2u), side = (r & 1u) ? 1.0f : -1.0f;
        if (r == 0u)
            return 0;                             /* (the leader flies free) */
        {                                         /* loose: uneven spacing, each bird drifting, the arms opening and
                                                   * closing out of step (never a ruled V); turned by the V's lagging
                                                   * heading (sp_prep), not the leader's own, so it swings round
                                                   * slowly, and the birds further back come round later still */
            float arm = 1.0f + 0.3f * fl_sin(F.arm_ph + side * 1.3f);
            float along = k * 0.065f * (1.0f + 0.35f * F.off[i]) + F.off[i] * 0.06f;
            float out = side * k * 0.05f * arm + F.hgt[i] * 0.09f;
            *tx = l->x - dx * along - dy * out;
            *ty = l->y - dy * along + dx * out;
        }
        return 1;
    }
    if (F.species == SP_SWALLOW) {
        float u = F.roost_u, r = u < 0.75f ? 0.9f - 0.84f * u / 0.75f : 0.06f + 0.84f * (u - 0.75f) / 0.25f;
        float a = F.roost_a + 6.2831853f * (float)i / (float)FL_N;
        r *= 0.7f + 0.3f * (float)((i * 7u) % FL_N) / (float)FL_N;
        *tx = F.ax * 0.5f + r * fl_cos(a);
        *ty = F.ay * 0.3f + r * fl_sin(a) * 0.8f;
        return 1;
    }
    return 0;
}

/* STARLING: the rules of Hildenbrandt, Carere and Hemelrijk's StarDisplay model (docs/SOURCES.md 21), written
 * fresh, flat and much simplified for 24 birds:
 *   - each bird heeds its ST_NC nearest neighbours, however near or far (Ballerini's topological range): its radius
 *     of interaction (off[]) grows when it has fewer, shrinks when more;
 *   - separation from those inside ST_RSEP, full inside a hard core, falling smoothly to nothing at ST_RSEP;
 *   - cohesion and alignment with the neighbours it can see (not those in the 90 degrees behind it); cohesion
 *     scaled by how far out at the flock's edge it is (its centrality: the length of the mean direction to the birds
 *     within twice its radius; ~0 inside), so the edges are dense and the inside loose;
 *   - its speed relaxed to a cruise speed (never below half of it), alignment turning it but never braking it;
 *   - banked turns: the steering's sideways part does not turn it, it rolls it (hgt[], quickly in, slowly back to
 *     level), and the bank's lift turns it, the more the faster it flies. So turns lag and sweep, and a turn passes
 *     through the flock as one bird's bank follows another's;
 *   - a roost: round the wandering attractor, a bird past ST_ROOST and heading out is turned sideways, the harder
 *     the more directly it heads out (a pull would make a ball; a turn makes them wheel).
 * The steering forces are about 1 at most (the paper's ~1 N), scaled by the lift: the accelerations, and so the
 * shapes, are the same at any SWIRL, only faster */
#ifndef ST_RX
#define ST_RX 0.6f                               /* the roost's centre: the attractor, drawn in (it wanders wide) */
#endif
#ifndef ST_RY
#define ST_RY 0.4f
#endif
#ifndef ST_NC
#define ST_NC 6.5f                               /* neighbours heeded (Ballerini: 6 .. 7) */
#endif
#define ST_RMIN 0.06f                            /* (the radius's limits) */
#define ST_RMAX 1.6f
#define ST_RH 0.03f                              /* the hard core (a wingspan) */
#ifndef ST_RSEP
#define ST_RSEP 0.55f                            /* separation's reach (with ST_WS: the birds' spacing) */
#endif
#ifndef ST_ROOST
#define ST_ROOST 0.25f                           /* the roost round the attractor */
#endif
#ifndef ST_TURN_R
#define ST_TURN_R 0.25f                          /* the tightest turn, at cruise speed and full bank */
#endif
#ifndef ST_WS
#define ST_WS 1.2f                               /* the weights: separation, alignment, cohesion, random */
#endif
#ifndef ST_WA
#define ST_WA 5.0f
#endif
#ifndef ST_WC
#define ST_WC 0.5f
#endif
#ifndef ST_WR
#define ST_WR 0.04f
#endif
#ifndef ST_ROLL_IN
#define ST_ROLL_IN 14.0f                         /* banking: rolling in, and out (per second) */
#endif
#ifndef ST_ROLL_OUT
#define ST_ROLL_OUT 4.0f
#endif
#define ST_EVERY 4u                              /* flock steps between a bird's reactions (each step a quarter react) */
static void star_accel(uint32_t i, float vmax, float dt, float *ax, float *ay)
{
    const bird_t *b = &F.b[i];
    float sp = fl_sqrt(b->vx * b->vx + b->vy * b->vy), ex = 1.0f, ey = 0.0f, lx, ly, r = F.off[i], r2, d, t;
    float sx = 0.0f, sy = 0.0f, cx = 0.0f, cy = 0.0f, gx = 0.0f, gy = 0.0f, hx = 0.0f, hy = 0.0f, fx, fy;
    float v0 = 0.55f * vmax, lift = v0 * v0 / ST_TURN_R, cen, al, bank, want, rate, fwd, lat, q;
    uint32_t j, n = 0, nc = 0, ng = 0, na = 0;
    if (sp > 1e-6f)
        ex = b->vx / sp, ey = b->vy / sp;
    lx = -ey;                                    /* (its left) */
    ly = ex;
    r = r < ST_RMIN ? ST_RMIN : r > ST_RMAX ? ST_RMAX : r;
    r2 = r * r;
    for (j = 0; j < FL_N; j++) {
        float qx = F.b[j].x - b->x, qy = F.b[j].y - b->y, d2 = qx * qx + qy * qy, ux, uy;
        if (j == i || d2 > 4.0f * r2 || d2 < 1e-12f)
            continue;
        q = fl_rsqrt(d2);
        d = d2 * q;
        ux = qx * q;
        uy = qy * q;
        gx += ux;                                /* (centrality: all within twice the radius) */
        gy += uy;
        ng++;
        if (d2 > r2)
            continue;
        n++;
        if (d < ST_RSEP) {                       /* separation, all round */
            t = d <= ST_RH ? 0.0f : (d - ST_RH) * (1.0f / (ST_RSEP - ST_RH));
            t = 1.0f - t * t;
            sx -= ux * t * t;
            sy -= uy * t * t;
        }
        if (ux * ex + uy * ey < -0.7071f)        /* behind it: unseen */
            continue;
        hx += F.b[j].vx;                         /* alignment: the headings it sees (their velocities, summed: all
                                                  * fly near the cruise speed, so as good as their headings, without
                                                  * a square root each) */
        hy += F.b[j].vy;
        na++;
        if (d > ST_RH) {                         /* cohesion: toward them (not those it is touching) */
            cx += ux;
            cy += uy;
            nc++;
        }
    }
    /* the radius, toward one holding ST_NC (StarDisplay adapts it each reaction time, ~50 ms) */
    r *= 1.0f + (ST_NC - (float)n) * (1.0f / ST_NC) * dt * 4.0f;
    F.off[i] = r < ST_RMIN ? ST_RMIN : r > ST_RMAX ? ST_RMAX : r;
    fx = fy = 0.0f;
    if (n > 0u) {
        fx += sx / (float)n * ST_WS;
        fy += sy / (float)n * ST_WS;
    }
    if (na > 0u) {                               /* (sideways only: turning to their heading, not braking) */
        sp_unit(&hx, &hy);
        q = (hx * lx + hy * ly) * ST_WA;
        if (hx * ex + hy * ey < 0.0f)            /* (more than a right angle off: the whole turn's worth) */
            q = q < 0.0f ? -ST_WA : ST_WA;
        fx += lx * q;
        fy += ly * q;
    }
    cen = ng > 0u ? fl_sqrt(gx * gx + gy * gy) / (float)ng : 1.0f;   /* (alone: all edge) */
    if (nc > 0u) {
        fx += cx / (float)nc * (0.15f + cen) * ST_WC;
        fy += cy / (float)nc * (0.15f + cen) * ST_WC;
    }
    {                                            /* the roost: out past it and heading out, turned back */
        float px = b->x - F.ax * ST_RX, py = b->y - F.ay * ST_RY, pr = fl_sqrt(px * px + py * py);
        if (pr > ST_ROOST) {
            float out = (px * ex + py * ey) / pr, k = (0.5f + 0.5f * out) * (0.6f + (pr - ST_ROOST) * 5.0f);
            float side = px * lx + py * ly > 0.0f ? -1.0f : 1.0f;
            fx += lx * side * k;
            fy += ly * side * k;
        }
    }
    if (F.contain) {                             /* INSIDE: turned back before the window's edges */
        if (b->x > 0.7f) fx -= (b->x - 0.7f) * 8.0f;
        if (b->x < -0.7f) fx -= (b->x + 0.7f) * 8.0f;
        if (b->y > 0.7f) fy -= (b->y - 0.7f) * 8.0f;
        if (b->y < -0.7f) fy -= (b->y + 0.7f) * 8.0f;
    } else {                                     /* FREE: far out, drawn back */
        if (b->x > 1.2f) fx -= (b->x - 1.2f) * 4.0f;
        if (b->x < -1.2f) fx -= (b->x + 1.2f) * 4.0f;
        if (b->y > 1.2f) fy -= (b->y - 1.2f) * 4.0f;
        if (b->y < -1.2f) fy -= (b->y + 1.2f) * 4.0f;
    }
    fx += fl_rand() * ST_WR;                     /* (StarDisplay: a tenth of the steering, at random) */
    fy += fl_rand() * ST_WR;
    /* the flight: forward, a little of the steering's own part, and back to cruise speed (~0.3 s: StarDisplay's
     * thrust against a drag that grows with speed holds them near it); sideways, the bank */
    fwd = (fx * ex + fy * ey) * lift * 0.3f + (v0 - sp) * 3.0f;
    if (sp < 0.5f * v0 && fwd < 0.0f)
        fwd = 0.0f;                              /* (never slower than half: they never hover) */
    al = fx * lx + fy * ly;                      /* (the turn it wants, as a share of the most the lift gives) */
    q = sp / (v0 > 1e-6f ? v0 : 1e-6f);
    q *= q;                                      /* (lift: as the speed squared) */
    want = al / (q > 0.25f ? q : 0.25f);
    want = want > 0.9f ? 0.9f : want < -0.9f ? -0.9f : want;
    bank = F.hgt[i];
    rate = want * bank >= 0.0f && want * want > bank * bank ? ST_ROLL_IN : ST_ROLL_OUT;   /* (rolling in: fast; out, or
                                                   * over to the other side: slower, StarDisplay's 10 : 1, eased) */
    rate *= v0 * (1.0f / 0.8f);                  /* (faster flight, quicker rolls: the same turns, sooner; 0.8 is
                                                   * the cruise speed at SWIRL 0.5) */
    bank += (want - bank) * (rate * dt < 1.0f ? rate * dt : 1.0f);
    F.hgt[i] = bank;
    lat = lift * q * bank;
    *ax = ex * fwd + lx * lat;
    *ay = ey * fwd + ly * lat;
}

static void flock_step(float swirl)
{
    float cx = 0.0f, cy = 0.0f, mvx = 0.0f, mvy = 0.0f, vmax, k, dt = FL_DT, sm, tg[FL_N][3];
    uint32_t i, j, s0, s1, star;
    if (F.motion != FL_FLOCK) {                   /* a playhead, not the flock (FORM and MORPH wait) */
        F.st_ok = 0;                              /* (st_o / st_y are the stars' now) */
        fl_motion_step(swirl, dt);
        return;
    }
    if (F.morph > 0.001f)
        fl_auto_step(F.morph, dt);
    fl_formation(F.morph, &F.strength, &s0, &s1, &sm);
    if (swirl <= 0.001f) {                        /* frozen in place; a formation still taken, still */
        F.st_ok = 0;                              /* (moving again: the steering afresh) */
        if (F.strength > 0.0f) {
            fl_targets(s0, s1, sm, tg);
            for (i = 0; i < FL_N; i++) {
                float kf = 0.12f * F.strength;
                F.b[i].x += (tg[i][0] - F.b[i].x) * kf;
                F.b[i].y += (tg[i][1] - F.b[i].y) * kf;
                F.b[i].z += (tg[i][2] - F.b[i].z) * kf;
            }
        }
        return;
    }
    if (F.strength > 0.0f) {                      /* the formation turns and flows, at SWIRL's pace */
        static const float RATE[3] = {0.9f, 0.6f, 0.25f};
        for (i = 0; i < 3u; i++) {
            F.rot[i] += dt * swirl * RATE[i];
            if (F.rot[i] > 6.2831853f)
                F.rot[i] -= 6.2831853f;
        }
        F.flow += dt * swirl * 1.2f;
        if (F.flow > 62.831853f)                  /* (a multiple of every curve's period) */
            F.flow -= 62.831853f;
        fl_targets(s0, s1, sm, tg);
    }
    k = swirl * swirl * 4.0f + swirl;             /* the forces' scale */
    k *= 1.0f - 0.85f * F.strength;               /* (held to a formation, the flock's own forces give way) */
    vmax = 0.15f + 2.6f * swirl;                  /* window-widths a second (the window is 2 wide) */
    /* the attractor wanders a slow Lissajous; the turning direction drifts and now and then reverses */
    F.ph1 += dt * (0.21f + 0.9f * swirl);
    F.ph2 += dt * (0.13f + 0.7f * swirl);
    if (F.ph1 > 6.2831853f)
        F.ph1 -= 6.2831853f;
    if (F.ph2 > 6.2831853f)
        F.ph2 -= 6.2831853f;
    F.ax = 0.65f * fl_sin(F.ph1);                  /* (wide: the flock sweeps to the edges, now and then out past them) */
    F.ay = 0.5f * fl_sin(F.ph2);
    F.turn += (fl_sin(F.ph1 * 0.5f + F.ph2) - F.turn) * dt * 0.2f;
    F.vmax = vmax;
    if (F.species != F.sp_was) {                  /* a new species: GOOSE's drifts, or STARLING's radii and banks */
        for (i = 0; i < FL_N; i++) {
            F.off[i] = F.species == SP_STARLING ? 0.4f : 0.0f;
            F.hgt[i] = 0.0f;
        }
        F.sp_was = F.species;
    }
    sp_prep(swirl, dt);
    star = F.species == SP_STARLING && F.strength < 0.01f;
    if (!star)
        F.st_ok = 0;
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
        float fx, fy, dx = b->x - F.ax, dy = b->y - F.ay, sp, nx = 0.0f, ny = 0.0f, nvx = 0.0f, nvy = 0.0f, nn = 0.0f;
        float sx = 0.0f, sy = 0.0f, lo = F.contain ? 0.7f : 0.85f, kw = F.contain ? 14.0f : 18.0f;
        if (F.species == SP_GOOSE && F.strength < 0.5f)
            kw = 0.0f;                            /* (GOOSE flies its passes off the window and back, whatever BIRDS) */
        if (star) {                               /* STARLING, free: StarDisplay's rules (above) */
            float ax, ay, ex = 0.0f, ey = 0.0f;
            if (!F.st_ok || i % ST_EVERY == F.st_ph) {   /* (a quarter of them each step: each reacts every ST_EVERY
                                                          * steps, ~12 ms, StarDisplay's being 50; the render's load
                                                          * spread, not all 24 at once) */
                star_accel(i, vmax, dt * (float)ST_EVERY, &F.st_o[i], &F.st_y[i]);
                F.st_v[i] = 0;                    /* (FWD / REV, later: this star placed afresh) */
            }
            ax = F.st_o[i];
            ay = F.st_y[i];
            sp_force(i, b, &ex, &ey);             /* (its agitation wave) */
            b->vx += (ax + ex * k) * dt;
            b->vy += (ay + ey * k) * dt;
            sp = fl_sqrt(b->vx * b->vx + b->vy * b->vy);
            if (sp > vmax * 1.5f) {               /* (a guard: the cruise speed holds it far below) */
                b->vx *= vmax * 1.5f / sp;
                b->vy *= vmax * 1.5f / sp;
            }
            goto fly;
        }
        for (j = 0; j < FL_N; j++) {              /* its neighbours: separation, and where they are and go */
            float qx, qy, d2;
            if (j == i)
                continue;
            qx = b->x - F.b[j].x;
            qy = b->y - F.b[j].y;
            d2 = qx * qx + qy * qy;
            if (d2 < FL_SEP_R2) {
                float s = FL_SEP / (d2 + 0.01f);
                sx += qx * s;
                sy += qy * s;
            }
            if (d2 < FL_NEAR_R2) {
                nx += F.b[j].x;
                ny += F.b[j].y;
                nvx += F.b[j].vx;
                nvy += F.b[j].vy;
                nn += 1.0f;
            }
        }
        if (nn > 0.0f) {                          /* with its neighbours (and a little the whole flock) */
            float inv = 1.0f / nn;
            fx = (nx * inv - b->x) * FL_COHESION + (nvx * inv - b->vx) * FL_ALIGN;
            fy = (ny * inv - b->y) * FL_COHESION + (nvy * inv - b->vy) * FL_ALIGN;
        } else {                                  /* a stray: back toward the flock */
            fx = (cx - b->x) * FL_COHESION * 2.0f + (mvx - b->vx) * FL_ALIGN * 0.5f;
            fy = (cy - b->y) * FL_COHESION * 2.0f + (mvy - b->vy) * FL_ALIGN * 0.5f;
        }
        fx += sx;
        fy += sy;
        fx += (cx - b->x) * FL_COHESION * 0.3f + (F.ax - b->x) * FL_ATTRACT;
        fy += (cy - b->y) * FL_COHESION * 0.3f + (F.ay - b->y) * FL_ATTRACT;
        fx += -dy * 2.2f * F.turn;                /* wheel around the attractor */
        fy += dx * 2.2f * F.turn;
        /* the edges: FREE, out past one, drawn gently back (they swoop out of sight and return); INSIDE, turned
         * smoothly back from 0.7 on, so they curve away before the edge. Never a wall, never a bounce */
        if (b->x > lo)
            fx -= (b->x - lo) * kw;
        else if (b->x < -lo)
            fx -= (b->x + lo) * kw;
        if (b->y > lo)
            fy -= (b->y - lo) * kw;
        else if (b->y < -lo)
            fy -= (b->y + lo) * kw;
        fx += fl_rand() * 3.0f;
        fy += fl_rand() * 3.0f;
        if (F.strength < 0.999f) {                /* the species (giving way to a formation) */
            float ex = 0.0f, ey = 0.0f;
            sp_force(i, b, &ex, &ey);
            fx += ex * (1.0f - F.strength);
            fy += ey * (1.0f - F.strength);
        }
        b->vx += fx * k * dt;
        b->vy += fy * k * dt;
        sp = fl_sqrt(b->vx * b->vx + b->vy * b->vy);
        if (sp > vmax) {
            b->vx *= vmax / sp;
            b->vy *= vmax / sp;
        } else if (F.strength < 0.5f && sp < 0.45f * vmax && sp > 1e-6f) {   /* free: always flying, never hovering */
            b->vx *= 0.45f * vmax / sp;
            b->vy *= 0.45f * vmax / sp;
        }
        if (F.species == SP_GOOSE && i == F.leader && F.strength < 0.5f)
            goose_lead(b, dt);
    fly:
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        {                                         /* GOOSE, SWALLOW: drawn to its place in the V or the funnel */
            float tx, ty;
            if (F.strength < 0.999f && sp_target(i, &tx, &ty)) {
                float ks = F.species == SP_SWALLOW ? 0.08f : 0.025f / (1.0f + 0.12f * (float)((F.slot[i] + 1u) / 2u));   /* (GOOSE: lazy, the more so down the V:
                                                   * the last birds take a turn ~3x later than the first) */
                ks *= 1.0f - F.strength;
                b->x += (tx - b->x) * ks;
                b->y += (ty - b->y) * ks;
            }
        }
        if (F.strength > 0.0f) {                  /* FORM: each bird drawn to its place in the formation (~25 ms) */
            float kf = 0.12f * F.strength;
            b->x += (tg[i][0] - b->x) * kf;
            b->y += (tg[i][1] - b->y) * kf;
            b->z += (tg[i][2] - b->z) * kf;
            b->vx *= 1.0f - 0.3f * F.strength;
            b->vy *= 1.0f - 0.3f * F.strength;
        } else {
            b->z *= 0.95f;                        /* (free again: back to flat) */
        }
        {                                         /* the limit (FREE: far out, never reached in practice; INSIDE: the
                                                   * window): held there, sliding along it, its outward speed dropped
                                                   * (not turned round: no bounce) */
            float lim = F.species == SP_GOOSE && F.strength < 0.5f ? 2.8f : F.contain ? 1.0f : 1.8f;
            if (b->x > lim) b->x = lim, b->vx = b->vx > 0.0f ? 0.0f : b->vx;
            if (b->x < -lim) b->x = -lim, b->vx = b->vx < 0.0f ? 0.0f : b->vx;
            if (b->y > lim) b->y = lim, b->vy = b->vy > 0.0f ? 0.0f : b->vy;
            if (b->y < -lim) b->y = -lim, b->vy = b->vy < 0.0f ? 0.0f : b->vy;
        }
    }
    if (star) {                                   /* (STARLING: the next quarter next step) */
        F.st_ok = 1;
        F.st_ph = (uint8_t)((F.st_ph + 1u) % ST_EVERY);
    }
}

/* out of the window (FREE: swooped out past an edge): not drawn, no grains */
static int fl_out(const bird_t *b)
{
    return b->x > FL_OUT || b->x < -FL_OUT || b->y > FL_OUT || b->y < -FL_OUT;
}

/* a bird's place in the buffer: 0 = newest .. 1 = oldest */
static float flock_pos(const bird_t *b)
{
    float p = F.center + b->x * F.width * 0.5f;
    return p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
}

/* a bird's level from its depth (FORM): near 1, far 0.6, scaled in by how far the formation holds (free: 1) */
static float flock_gain(const bird_t *b, uint32_t i)   /* (i: the bird's number; b may be a copy) */
{
    float z = b->z < -1.0f ? -1.0f : b->z > 1.0f ? 1.0f : b->z, g = 1.0f - F.strength * 0.2f * (1.0f + z);
    if (F.motion != FL_FLOCK)                     /* FWD / REV: a far star quieter (0.7), a near one full */
        g = 0.85f - 0.15f * z;
    if (F.species == SP_STARLING && F.motion == FL_FLOCK && F.strength < 0.01f) {   /* STARLING: a bird banked
                                                   * into a turn louder (a turn swells through the flock) */
        float bk = F.hgt[i] < 0.0f ? -F.hgt[i] : F.hgt[i];
        g *= 0.8f + 0.4f * (bk > 0.5f ? 0.5f : bk);
    }
    if (F.species == SP_DUNLIN && F.motion == FL_FLOCK) {   /* DUNLIN: dark (0.7) but for the flash of its turn */
        float t = F.sp_t - F.turn_t0 - (float)F.lag[i] * 0.01f, f = t < 0.0f ? 0.0f : 1.0f - t * 2.5f;
        g *= 0.7f + 0.3f * (f > 0.0f ? f : 0.0f) * (1.0f - F.strength) + 0.3f * F.strength;
    }
    return g;
}

/* cloud_dsp.c's CL_FLOCK_NEXT: the next bird in turn gives the new grain in slot `slot` its position, pan and level */
static void flock_next(int32_t *pos, int32_t *pan, int32_t *gain, uint32_t slot)
{
    uint32_t i, k;
    /* (in turn; GOOSE: by place in the V, from its point down the arms: the strum) */
#define FL_TURN() (F.species == SP_GOOSE && F.motion == FL_FLOCK ? F.at[F.next++ % FL_N] : F.next++ % FL_N)
    i = FL_TURN();
    for (k = 1; k < FL_N && fl_out(&F.b[i]); k++) /* (a bird out of the window gives no grain: the next one in does) */
        i = FL_TURN();
#undef FL_TURN
    bird_t g = F.b[i];                            /* (a copy: SCATTER moves the grain, not the bird) */
    const bird_t *b = &g;
    float y, sc = F.scatter;
    /* SCATTER: this grain's start drawn at random along the path, fresh for every grain, so no pattern repeats */
    if (sc > 0.001f) {
        if (F.motion != FL_FLOCK) {               /* FWD / REV: along the travel, up to half the window either side
                                                   * of the bird, and a pan anywhere toward a random one */
            g.x += fl_rand() * 2.0f * sc;
            while (g.x > 1.0f)
                g.x -= 2.0f;
            while (g.x < -1.0f)
                g.x += 2.0f;
            g.y += (fl_rand() * 2.0f - g.y) * sc;
        } else if (F.strength > 0.01f) {          /* a formation: a point along its own path near the bird's, up to
                                                   * half the path away (the coil, the knot, the strand ...) */
            float fi = (float)i + fl_rand() * sc * (float)FL_N, rot[6], t[3];
            while (fi >= (float)FL_N)
                fi -= (float)FL_N;
            while (fi < 0.0f)
                fi += (float)FL_N;
            fl_rot(rot);
            fl_point(F.s0, F.s1, F.sm, fi, rot, t);
            g.x += (t[0] - g.x) * F.strength;
            g.y += (t[1] - g.y) * F.strength;
            g.z += (t[2] - g.z) * F.strength;
        } else {                                  /* the free murmuration: round the bird, up to half the window
                                                   * either side, as FWD / REV */
            g.x += fl_rand() * 2.0f * sc;
            g.y += fl_rand() * sc;
            g.x = g.x < -1.0f ? -1.0f : g.x > 1.0f ? 1.0f : g.x;
        }
    }
    y = b->y < -1.0f ? -1.0f : b->y > 1.0f ? 1.0f : b->y;
    *pos = (int32_t)(flock_pos(b) * 65535.0f);
    *pan = (int32_t)(y * 32767.0f);
    *gain = fl_out(&F.b[i]) ? 0 : (int32_t)(flock_gain(b, i) * 32768.0f);   /* (all of them out: silent) */
    if (slot < FL_N)
        F.of_slot[slot] = (uint8_t)i;
}
