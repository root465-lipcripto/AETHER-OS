#include "arcade_core.h"
#include <stddef.h>

static uint32_t random_next(struct arcade_state *s) {
    s->random = s->random * 1664525u + 1013904223u;
    return s->random;
}
static int distance(int a, int b) { return a > b ? a - b : b - a; }
static int clamp(int n, int lo, int hi) { return n < lo ? lo : n > hi ? hi : n; }
void arcade_start(struct arcade_state *s, enum arcade_game game, uint32_t seed) {
    *s = (struct arcade_state){.game = game, .random = seed, .lane = 1,
        .y = 90, .lives = 3, .spawn = 18};
}
void arcade_move(struct arcade_state *s, int horizontal, int vertical) {
    if (s->over || s->paused) return;
    if (s->game == ARCADE_CARS) s->lane = clamp(s->lane + horizontal, 0, 2);
    if (s->game == ARCADE_PULSES_GAME) s->y = clamp(s->y + vertical * 18, 24, 156);
}
void arcade_aim(struct arcade_state *s, int y) {
    if (!s->over && !s->paused && s->game == ARCADE_PULSES_GAME) s->y = clamp(y, 24, 156);
}
void arcade_action(struct arcade_state *s) {
    if (s->over || s->paused) return;
    if (s->game == ARCADE_RUNNER && !s->jump) {
        s->jump = 1; s->velocity = -10;
    } else if (s->game == ARCADE_PULSES_GAME && !s->cooldown) {
        for (unsigned i = 0; i < ARCADE_PULSES; ++i)
            if (!s->pulses[i].active) {
                s->pulses[i] = (struct arcade_object){.x = 48, .y = s->y, .active = true};
                s->cooldown = 4; break;
            }
    }
}
static void spawn_object(struct arcade_state *s) {
    for (unsigned i = 0; i < ARCADE_OBJECTS; ++i) {
        if (s->objects[i].active) continue;
        int lane = (int)((random_next(s) >> 16) % 3u);
        struct arcade_object o = {.lane = lane, .active = true};
        if (s->game == ARCADE_CARS) { o.x = 104 + lane * 56; o.y = -16; }
        if (s->game == ARCADE_RUNNER) { o.x = 322; o.y = 142; }
        if (s->game == ARCADE_PULSES_GAME) { o.x = 316; o.y = 36 + lane * 54; }
        s->objects[i] = o;
        return;
    }
}
void arcade_step(struct arcade_state *s) {
    if (s->over || s->paused) return;
    ++s->ticks;
    if (s->cooldown) --s->cooldown;
    if (s->game == ARCADE_RUNNER && s->jump) {
        s->jump += s->velocity;
        ++s->velocity;
        if (s->jump >= 0) { s->jump = 0; s->velocity = 0; }
    }
    if (s->spawn > 0) --s->spawn;
    if (!s->spawn) {
        spawn_object(s);
        s->spawn = s->game == ARCADE_CARS ? 38 : s->game == ARCADE_RUNNER ? 42 : 26;
    }
    if (s->game == ARCADE_PULSES_GAME)
        for (unsigned i = 0; i < ARCADE_PULSES; ++i) {
            struct arcade_object *p = &s->pulses[i];
            if (p->active) { p->x += 11; if (p->x > ARCADE_WIDTH) p->active = false; }
        }
    for (unsigned i = 0; i < ARCADE_OBJECTS; ++i) {
        struct arcade_object *o = &s->objects[i];
        if (!o->active) continue;
        if (s->game == ARCADE_CARS) {
            o->y += 3 + (s->ticks / 250u > 3u ? 3 : (int)(s->ticks / 250u));
            if (o->lane == s->lane && distance(o->y, 146) < 15) s->over = true;
            if (o->y > 194) { o->active = false; s->score += 10; }
        } else if (s->game == ARCADE_RUNNER) {
            o->x -= 4;
            if (distance(o->x, 48) < 12 && s->jump > -16) s->over = true;
            if (o->x < -16) { o->active = false; s->score += 10; }
        } else {
            o->x -= 3;
            for (unsigned j = 0; j < ARCADE_PULSES; ++j) {
                struct arcade_object *p = &s->pulses[j];
                if (p->active && distance(p->x, o->x) < 12 && distance(p->y, o->y) < 11) {
                    p->active = false; o->active = false; s->score += 25; break;
                }
            }
            if (o->active && o->x < -12) {
                o->active = false;
                if (--s->lives <= 0) s->over = true;
            }
        }
    }
    if (s->game == ARCADE_RUNNER && s->ticks % 10u == 0) ++s->score;
}
