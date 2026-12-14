/*
 * n_lgbot.c - A05 bot behaviour, see n_lgbot.h.
 */
#include "n_lgbot.h"

#include <math.h>
#include <stdlib.h>

static unsigned rnd(lgb_t *b, unsigned lo, unsigned hi)    /* lo..hi */
{
    return lo + (unsigned)rand_r(&b->rng) % (hi - lo + 1);
}

static double gauss(lgb_t *b)                               /* ~N(0,1) */
{
    double u = (rand_r(&b->rng) + 1.0) / (RAND_MAX + 2.0);
    double v = (rand_r(&b->rng) + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

void lgb_init(lgb_t *b, unsigned seed)
{
    *b = (lgb_t){ .rng = seed, .target = -1, .attacker = -1, .strafe_dir = 1 };
    double skill = rnd(b, 0, 100) / 100.0;                  /* 0 weak .. 1 strong */
    b->roamer = rnd(b, 0, 2) == 0;                          /* about one in three */
    b->react_ticks = 14 - (unsigned)(skill * 8);            /* 400 .. 170 ms */
    b->max_turn = 640 + (int)(skill * 640);
    b->aim_tol = (uint32_t)((3.0 - skill * 2.0) / 360.0 * 4294967296.0);
    b->aim_noise = (4.0 - skill * 3.0) / 360.0 * 4294967296.0;
    b->range = b->roamer ? 768 : 1536;
    b->pref_dist = rnd(b, 300, 800);
    b->heading = (uint32_t)rand_r(&b->rng) << 1;
}

void lgb_set_arena(lgb_t *b, double x, double y, double r)
{
    b->has_arena = !b->roamer;
    b->arena_x = x;
    b->arena_y = y;
    b->arena_r = r;
}

void lgb_on_hit(lgb_t *b, uint16_t attacker)
{
    b->attacker = attacker;
}

static const lgp_player_t *find(const lgp_snapshot_t *s, int id)
{
    for (unsigned i = 0; i < s->player_count; i++)
        if (s->players[i].player_id == id)
            return &s->players[i];
    return NULL;
}

static uint32_t bam_to(const lgp_player_t *me, const lgp_player_t *p)
{
    double a = atan2((p->y - (double)me->y) / 65536.0, (p->x - (double)me->x) / 65536.0);
    if (a < 0)
        a += 2 * M_PI;
    return (uint32_t)(a / (2 * M_PI) * 4294967296.0);
}

static double dist(const lgp_player_t *a, const lgp_player_t *p)
{
    return hypot((p->x - (double)a->x) / 65536.0, (p->y - (double)a->y) / 65536.0);
}

static uint32_t uabs(int32_t v) { return v < 0 ? 0u - (uint32_t)v : (uint32_t)v; }

/* Turn toward `want` with a soft gain, limited by max_turn. */
static int16_t steer(const lgb_t *b, uint32_t facing, uint32_t want)
{
    int32_t err = (int32_t)(want - facing);
    int32_t t = err / 65536 / 2;                            /* half the error per tick */
    if (t == 0 && err != 0)
        t = err > 0 ? 1 : -1;
    if (t > b->max_turn) t = b->max_turn;
    if (t < -b->max_turn) t = -b->max_turn;
    return (int16_t)t;
}

static int alive_enemy(const lgp_player_t *me, const lgp_player_t *p)
{
    return p && p->player_id != me->player_id && (p->flags & LGP_ALIVE);
}

static void pick_target(lgb_t *b, const lgp_snapshot_t *s, const lgp_player_t *me)
{
    const lgp_player_t *cur = b->target >= 0 ? find(s, b->target) : NULL;
    if (alive_enemy(me, cur) && dist(me, cur) < b->range * 1.3)
        return;                                             /* keep the current one */

    const lgp_player_t *best = NULL;
    const lgp_player_t *hitter = b->attacker >= 0 ? find(s, b->attacker) : NULL;
    if (alive_enemy(me, hitter))
        best = hitter;                                      /* turn to whoever shot us */
    for (unsigned i = 0; !best && i < s->player_count; i++) {
        const lgp_player_t *p = &s->players[i];
        if (!alive_enemy(me, p) || dist(me, p) > b->range)
            continue;
        if (uabs((int32_t)(bam_to(me, p) - me->angle)) > LGB_FOV_BAM)
            continue;                                       /* outside the view */
        if (best == NULL || dist(me, p) < dist(me, best))
            best = p;
    }
    b->attacker = -1;
    b->target = best ? best->player_id : -1;
    if (best) {
        b->react_left = b->react_ticks;
        b->offset_left = 0;
    }
}

static int outside_arena(const lgb_t *b, const lgp_player_t *me)
{
    return b->has_arena
        && hypot(me->x / 65536.0 - b->arena_x, me->y / 65536.0 - b->arena_y) > b->arena_r;
}

static void wander(lgb_t *b, const lgp_player_t *me, lgp_input_t *out)
{
    int away = outside_arena(b, me);
    if (away && !b->was_outside)
        b->heading_left = 0;                                /* just stepped out: turn back now */
    b->was_outside = away;
    if (b->heading_left == 0 && away) {
        lgp_player_t center = { .x = (int32_t)(b->arena_x * 65536),
                                .y = (int32_t)(b->arena_y * 65536) };
        b->heading = bam_to(me, &center);                   /* walk back in */
        b->heading_left = rnd(b, 35, 70);                   /* 1..2 s, then check again */
    } else if (b->heading_left == 0) {
        int deg = (int)rnd(b, 0, 180) - 90;                 /* turn -90..+90 deg */
        b->heading += (uint32_t)(int64_t)(deg * (4294967296.0 / 360));
        b->heading_left = rnd(b, 70, 175);                  /* 2..5 s */
    }
    b->heading_left--;
    out->turn = steer(b, me->angle, b->heading);
    out->forward = b->roamer ? 40 : 25;
}

void lgb_think(lgb_t *b, const lgp_snapshot_t *s, lgp_input_t *out)
{
    out->forward = out->strafe = out->turn = 0;
    out->buttons = 0;

    if (s->server_tick != b->snap_tick) {                  /* new snapshot: turns are in it */
        b->snap_tick = s->server_tick;
        b->turned = 0;
    }
    const lgp_player_t *me = find(s, s->self_id);
    if (me == NULL || !(me->flags & LGP_ALIVE)) {
        b->target = -1;
        return;                                             /* dead: wait */
    }
    if (me->life_id != b->life_id) {                        /* respawned */
        b->life_id = me->life_id;
        b->target = b->attacker = -1;
        b->spawn_wait = rnd(b, 10, 20);
        b->heading = me->angle;
        b->stuck = 0;
        b->was_outside = 0;             /* respawned outside: turn back after the wait */
    }
    if (b->spawn_wait > 0) {                                /* look around first */
        b->spawn_wait--;
        return;
    }

    /* our facing now: last snapshot plus what we turned since (simple prediction) */
    lgp_player_t self = *me;
    self.angle += (uint32_t)b->turned * 65536u;
    me = &self;

    /* stuck while roaming: tried to walk but did not move for ~0.6 s */
    double x = me->x / 65536.0, y = me->y / 65536.0;
    if (b->moving && b->target < 0 && hypot(x - b->last_x, y - b->last_y) < 1.0) {
        if (++b->stuck > 20) {
            b->heading = me->angle + 0x60000000u + (uint32_t)rand_r(&b->rng) % 0x40000000u;
            b->heading_left = rnd(b, 35, 70);
            b->strafe_dir = -b->strafe_dir;
            b->target = -1;
            b->stuck = 0;
        }
    } else {
        b->stuck = 0;
    }
    b->last_x = x;
    b->last_y = y;

    if (b->strafe_left == 0) {
        b->strafe_dir = rnd(b, 0, 1) ? 1 : -1;
        b->strafe_left = rnd(b, 18, 50);                    /* 0.5..1.4 s */
    }
    b->strafe_left--;

    if (b->stuck == 0)
        pick_target(b, s, me);
    const lgp_player_t *t = b->target >= 0 ? find(s, b->target) : NULL;
    if (t == NULL || b->react_left > 0) {
        if (b->react_left > 0)
            b->react_left--;                                /* still noticing */
        wander(b, me, out);
        b->moving = out->forward != 0;
        b->turned += out->turn;
        return;
    }

    if (b->offset_left == 0) {                              /* new aim error now and then */
        b->aim_offset = (int32_t)(gauss(b) * b->aim_noise);
        b->offset_left = rnd(b, 8, 20);
    }
    b->offset_left--;
    uint32_t want = bam_to(me, t) + (uint32_t)b->aim_offset;
    out->turn = steer(b, me->angle, want);
    b->turned += out->turn;

    double d = dist(me, t);
    out->forward = d > b->pref_dist + 100 ? 25 : d < b->pref_dist - 100 ? -20 : 0;
    out->strafe = (int16_t)(20 * b->strafe_dir);
    b->moving = out->forward != 0 || out->strafe != 0;

    /* trigger: short bursts while roughly on target */
    uint32_t err = uabs((int32_t)(want - me->angle));
    if (b->pause_left > 0) {
        b->pause_left--;
    } else if (err < b->aim_tol && d < b->range) {
        if (b->burst_left == 0)
            b->burst_left = rnd(b, 8, 25);
        out->buttons = LGP_FIRE;
        if (--b->burst_left == 0)
            b->pause_left = rnd(b, 5, 20);
    }
}
