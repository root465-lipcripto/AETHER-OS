#ifndef AETHER_ARCADE_CORE_H
#define AETHER_ARCADE_CORE_H
#include <stdbool.h>
#include <stdint.h>

#define ARCADE_WIDTH 320
#define ARCADE_HEIGHT 180
#define ARCADE_OBJECTS 12
#define ARCADE_PULSES 8

enum arcade_game { ARCADE_CARS = 1, ARCADE_RUNNER, ARCADE_PULSES_GAME };
struct arcade_object { int x, y, lane; bool active; };
struct arcade_state {
    enum arcade_game game;
    uint32_t random, ticks, score;
    int lane, y, jump, velocity, cooldown, spawn, lives;
    bool over, paused;
    struct arcade_object objects[ARCADE_OBJECTS], pulses[ARCADE_PULSES];
};

void arcade_start(struct arcade_state *state, enum arcade_game game, uint32_t seed);
void arcade_move(struct arcade_state *state, int horizontal, int vertical);
void arcade_action(struct arcade_state *state);
void arcade_aim(struct arcade_state *state, int y);
void arcade_step(struct arcade_state *state);
#endif
