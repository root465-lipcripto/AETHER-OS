#include "arcade_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct arcade_state a, b;
    arcade_start(&a, ARCADE_CARS, 42);
    arcade_start(&b, ARCADE_CARS, 42);
    for (int i = 0; i < 100 && !a.over; ++i) {
        arcade_step(&a); arcade_step(&b);
        assert(memcmp(&a, &b, sizeof(a)) == 0);
    }
    arcade_start(&a, ARCADE_CARS, 1);
    arcade_move(&a, -100, 0); assert(a.lane == 0);
    arcade_move(&a, 100, 0); assert(a.lane == 2);
    a.objects[0] = (struct arcade_object){.lane = 2, .y = 140, .active = true};
    arcade_step(&a); assert(a.over);
    arcade_start(&a, ARCADE_RUNNER, 2);
    arcade_action(&a); assert(a.jump && a.velocity < 0);
    for (int i = 0; i < 30; ++i) arcade_step(&a);
    assert(!a.jump && !a.over);
    a.objects[0] = (struct arcade_object){.x = 52, .active = true};
    arcade_step(&a); assert(a.over);
    arcade_start(&a, ARCADE_PULSES_GAME, 3);
    arcade_aim(&a, 90);
    a.objects[0] = (struct arcade_object){.x = 62, .y = 90, .active = true};
    arcade_action(&a); arcade_step(&a);
    assert(a.score == 25 && !a.objects[0].active && !a.pulses[0].active);
    a.objects[1] = (struct arcade_object){.x = -10, .y = 36, .active = true};
    arcade_step(&a); assert(a.lives == 2);
    a.paused = true;
    uint32_t ticks = a.ticks;
    arcade_step(&a); arcade_move(&a, 0, 1); arcade_action(&a);
    assert(a.ticks == ticks && a.y == 90);
    arcade_start(&a, ARCADE_PULSES_GAME, 4);
    assert(!a.paused && !a.over && !a.score && a.lives == 3);
    puts("arcade core tests passed");
}
