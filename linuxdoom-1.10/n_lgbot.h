/*
 * n_lgbot.h - A05 bot behaviour. Uses only the public snapshot and
 * combat events, like a human looking at the screen.
 *
 * Human-like limits: reaction delay before turning to a new target,
 * limited turn speed and aim error, a field of view (an enemy behind is
 * only noticed after it hits us), short trigger bursts, a pause after
 * respawn, and a new heading when stuck. Each bot gets a seeded
 * personality: fighter or roamer, and a skill level.
 *
 * Arena (optional): the bot knows no walls, so fighters can be kept in a
 * known open area. A fighter that steps outside the circle turns to its
 * center, and aims there again each time it picks a new heading while
 * still outside. Roamers ignore it.
 */
#ifndef N_LGBOT_H
#define N_LGBOT_H

#include "n_lgproto.h"

#define LGB_FOV_BAM     0x2AAAAAAAu     /* +-60 degrees */

typedef struct {
    unsigned rng;
    /* personality, fixed per bot */
    int roamer;                 /* roams the map, fights only close enemies */
    unsigned react_ticks;       /* delay before reacting to a new target */
    int max_turn;               /* angleturn per tick */
    uint32_t aim_tol;           /* fire when aim error is below this (BAM) */
    double aim_noise;           /* aim error spread (BAM) */
    double range, pref_dist;    /* engage range, preferred distance */
    int has_arena;              /* arena set (fighters only) */
    double arena_x, arena_y, arena_r;   /* center and radius, map units */
    /* state */
    uint32_t life_id;
    int target;                 /* player id, -1 none */
    unsigned react_left;
    int32_t aim_offset;
    unsigned offset_left;
    int strafe_dir;
    unsigned strafe_left;
    unsigned burst_left, pause_left;
    uint32_t heading;
    unsigned heading_left;
    unsigned spawn_wait;
    int attacker;               /* who hit us last, -1 none */
    double last_x, last_y;
    unsigned stuck;
    int moving;
    int was_outside;            /* outside the arena last tick */
    uint32_t snap_tick;         /* snapshot the turns below are counted from */
    int32_t turned;             /* own turn sent since that snapshot */
} lgb_t;

void lgb_init(lgb_t *b, unsigned seed);

/* Keep a fighter near (x, y) within radius r, in map units.
 * Call after lgb_init; does nothing for a roamer. */
void lgb_set_arena(lgb_t *b, double x, double y, double r);

/* We were hit by `attacker` (COMBAT_EVENT with victim == self). */
void lgb_on_hit(lgb_t *b, uint16_t attacker);

/* Fill forward/strafe/turn/buttons of *out from the latest snapshot. */
void lgb_think(lgb_t *b, const lgp_snapshot_t *s, lgp_input_t *out);

#endif
