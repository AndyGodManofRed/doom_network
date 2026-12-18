/*
 * a05_bot_unit.c - unit test for n_lgbot (A05).
 * A tiny world: only the bot's own angle moves, by its turn output.
 * The arena tests also move the bot (walk() below).
 */
#include "../n_lgbot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;

#define CHECK(cond) do { \
        if (cond) printf("PASS: %s\n", #cond); \
        else { printf("FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } \
    } while (0)

static lgp_snapshot_t snap;

static uint32_t uabs32(int32_t v) { return v < 0 ? 0u - (uint32_t)v : (uint32_t)v; }

static void put(unsigned i, uint16_t id, int alive, double x, double y, uint32_t angle)
{
    lgp_player_t *p = &snap.players[i];
    memset(p, 0, sizeof *p);
    p->player_id = id;
    p->flags = alive ? LGP_ALIVE : 0;
    p->life_id = 1;
    p->x = (int32_t)(x * 65536);
    p->y = (int32_t)(y * 65536);
    p->angle = angle;
    if (i + 1 > snap.player_count)
        snap.player_count = (uint16_t)(i + 1);
}

/* Run ticks; apply turns to our angle if `turn`. Returns fired ticks,
 * *first = first tick that fired (-1 none). */
static int run(lgb_t *b, int ticks, int turn, int *first)
{
    lgp_input_t in;
    int fired = 0;
    *first = -1;
    for (int t = 0; t < ticks; t++) {
        lgb_think(b, &snap, &in);
        if (turn) {                             /* a snapshot every tick */
            snap.players[0].angle += (uint32_t)((int32_t)in.turn * 65536);
            snap.server_tick++;
        }
        if (in.buttons & LGP_FIRE) {
            if (*first < 0)
                *first = t;
            fired++;
        }
    }
    return fired;
}

/* Bot alone at (x, y) facing `angle`; walk for `ticks` with the fake
 * room's movement (0.35 units per forward step). Stats over the last
 * `last` ticks: max and mean distance from (0, 0). */
static void walk(lgb_t *b, double x, double y, uint32_t angle, int ticks, int last,
                 double *max_d, double *mean_d)
{
    lgp_input_t in;
    memset(&snap, 0, sizeof snap);
    put(0, 0, 1, x, y, angle);
    *max_d = *mean_d = 0;
    for (int t = 0; t < ticks; t++) {
        lgb_think(b, &snap, &in);
        lgp_player_t *p = &snap.players[0];
        p->angle += (uint32_t)((int32_t)in.turn * 65536);
        double a = p->angle / 4294967296.0 * 2 * M_PI;
        x += 0.35 * (in.forward * cos(a) + in.strafe * sin(a));
        y += 0.35 * (in.forward * sin(a) - in.strafe * cos(a));
        p->x = (int32_t)(x * 65536);
        p->y = (int32_t)(y * 65536);
        snap.server_tick++;
        if (t >= ticks - last) {
            double d = hypot(x, y);
            if (d > *max_d) *max_d = d;
            *mean_d += d / last;
        }
    }
}

static unsigned seed_for(int roamer)
{
    lgb_t b;
    unsigned seed = 1;
    for (lgb_init(&b, seed); b.roamer != roamer; lgb_init(&b, ++seed))
        ;
    return seed;
}

int main(void)
{
    lgb_t b;
    lgp_input_t in;
    int first, fired;

    printf("== self dead: no input\n");
    memset(&snap, 0, sizeof snap);
    snap.self_id = 0;
    put(0, 0, 0, 0, 0, 0);
    put(1, 1, 1, 500, 0, 0);
    lgb_init(&b, 1);
    lgb_think(&b, &snap, &in);
    CHECK(in.forward == 0 && in.strafe == 0 && in.turn == 0 && in.buttons == 0);

    printf("== enemy ahead: pause after spawn, react, then fire in bursts\n");
    put(0, 0, 1, 0, 0, 0);
    lgb_init(&b, 1);
    fired = run(&b, 200, 1, &first);
    printf("   first shot at tick %d, fired %d of 200 ticks, react %u ticks\n",
           first, fired, b.react_ticks);
    CHECK(first >= (int)(10 + b.react_ticks));
    CHECK(fired > 0);
    CHECK(fired < 200 - first);                 /* bursts, not a held trigger */

    printf("== respawn: stands still for at least 10 ticks\n");
    snap.players[0].life_id = 2;
    int still = 0;
    for (int t = 0; t < 10; t++) {
        lgb_think(&b, &snap, &in);
        still += in.forward == 0 && in.strafe == 0 && in.buttons == 0;
    }
    CHECK(still == 10);

    printf("== enemy behind: not seen, until it hits us\n");
    memset(&snap, 0, sizeof snap);
    put(0, 0, 1, 0, 0, 0);
    put(1, 1, 1, -500, 0, 0);                   /* west, we face east */
    lgb_init(&b, 3);
    fired = run(&b, 100, 0, &first);            /* our angle frozen */
    CHECK(fired == 0 && b.target == -1);
    lgb_on_hit(&b, 1);
    lgb_think(&b, &snap, &in);
    CHECK(b.target == 1);
    fired = run(&b, 200, 1, &first);
    CHECK(fired > 0);

    printf("== snapshots at 10 Hz, bot at 35 Hz: aim settles, no swinging\n");
    memset(&snap, 0, sizeof snap);
    put(0, 0, 1, 0, 0, 0);
    put(1, 1, 1, 300, 300, 0);                  /* 45 deg left, inside the view */
    lgb_init(&b, 6);
    b.aim_noise = 0;                            /* measure the turning only */
    uint32_t real = 0;
    int crossings = 0;
    int32_t prev_err = 0x40000000;
    for (int t = 0; t < 140; t++) {
        if (t % 4 == 0) {                       /* new snapshot */
            snap.players[0].angle = real;
            snap.server_tick++;
        }
        lgb_think(&b, &snap, &in);
        real += (uint32_t)((int32_t)in.turn * 65536);
        int32_t err = (int32_t)(0x20000000u - real);
        int engaged = b.target == 1 && b.react_left == 0;
        crossings += engaged && (err > 0) != (prev_err > 0) && uabs32(err) > 0x00B60000;  /* past 1 deg */
        prev_err = err;
    }
    printf("   final error %.1f deg, big overshoots %d\n", uabs32(prev_err) * 360.0 / 4294967296.0, crossings);
    CHECK(uabs32(prev_err) < 0x00B60000);       /* within 1 deg */
    CHECK(crossings == 0);

    printf("== enemy far away: no shots\n");
    memset(&snap, 0, sizeof snap);
    put(0, 0, 1, 0, 0, 0);
    put(1, 1, 1, 3000, 0, 0);
    lgb_init(&b, 4);
    CHECK(run(&b, 200, 1, &first) == 0);

    printf("== stuck while walking: picks a new heading\n");
    memset(&snap, 0, sizeof snap);
    put(0, 0, 1, 0, 0, 0);                      /* alone, position never changes */
    lgb_init(&b, 5);
    for (int t = 0; t < 25; t++)                /* past the spawn pause */
        lgb_think(&b, &snap, &in);
    uint32_t h0 = b.heading;
    for (int t = 0; t < 25; t++)
        lgb_think(&b, &snap, &in);
    CHECK(b.heading != h0);

    printf("== personalities differ by seed\n");
    int roamers = 0, fast = 0, slow = 0;
    for (unsigned seed = 1; seed <= 60; seed++) {
        lgb_init(&b, seed);
        roamers += b.roamer;
        fast += b.react_ticks <= 8;
        slow += b.react_ticks >= 12;
    }
    printf("   60 bots: %d roamers, %d fast, %d slow\n", roamers, fast, slow);
    CHECK(roamers > 5 && roamers < 40);
    CHECK(fast > 0 && slow > 0);

    printf("== same seed, same inputs\n");
    memset(&snap, 0, sizeof snap);
    put(0, 0, 1, 0, 0, 0);
    put(1, 1, 1, 600, 300, 0);
    lgb_t b1, b2;
    lgp_input_t i1, i2;
    int same = 1;
    lgb_init(&b1, 42);
    lgb_init(&b2, 42);
    for (int t = 0; t < 500; t++) {
        lgb_think(&b1, &snap, &i1);
        lgb_think(&b2, &snap, &i2);
        same &= i1.forward == i2.forward && i1.strafe == i2.strafe
             && i1.turn == i2.turn && i1.buttons == i2.buttons;
    }
    CHECK(same);

    printf("== arena: a fighter walks back in and stays near it\n");
    double max_d, mean_d;
    lgb_init(&b, seed_for(0));
    lgb_set_arena(&b, 0, 0, 500);
    walk(&b, 2000, 0, 0, 35 * 30, 35 * 20, &max_d, &mean_d);   /* starts out, faces away */
    printf("   last 20 s: max %.0f, mean %.0f from the center (radius 500)\n", max_d, mean_d);
    CHECK(mean_d < 500);
    CHECK(max_d < 500 + 400);                   /* overshoot only while turning back */

    printf("== arena: respawned outside, heads back after the spawn wait\n");
    lgb_init(&b, seed_for(0));
    lgb_set_arena(&b, 0, 0, 500);
    walk(&b, 3000, 0, 0, 25, 0, &max_d, &mean_d);   /* past the spawn wait: heading in */
    snap.players[0].life_id = 2;                    /* died, respawned outside */
    snap.players[0].angle = 0;                      /* facing away from the center */
    run(&b, 22, 0, &first);                         /* spawn wait is 10..20 ticks */
    CHECK(uabs32((int32_t)(b.heading - 0x80000000u)) < 0x01000000u);   /* west, to (0,0) */

    printf("== arena: no arena, the same fighter walks off\n");
    lgb_init(&b, seed_for(0));
    walk(&b, 2000, 0, 0, 35 * 30, 35 * 20, &max_d, &mean_d);
    printf("   last 20 s: mean %.0f from the center\n", mean_d);
    CHECK(mean_d > 1000);

    printf("== arena: a roamer ignores it\n");
    lgb_init(&b1, seed_for(1));
    lgb_init(&b2, seed_for(1));
    lgb_set_arena(&b2, 0, 0, 500);
    CHECK(!b2.has_arena);
    double m1, m2;
    walk(&b1, 2000, 0, 0, 35 * 30, 35 * 20, &max_d, &m1);
    walk(&b2, 2000, 0, 0, 35 * 30, 35 * 20, &max_d, &m2);
    CHECK(m1 == m2);                            /* same path with or without */

    printf(fails ? "\nA05 bot unit: %d FAILED\n" : "\nA05 bot unit: ALL PASS\n", fails);
    return fails ? 1 : 0;
}
