#include "include/window_client.h"
#include "include/input_keys.h"
#include "arcade_core.h"

#define BACK 0xff101923u
#define PANEL 0xff1b2b3au
#define LINE 0xff29475du
#define INK 0xffd8e3efu
#define ICE 0xff80d6f4u
#define GOLD 0xffffc66bu
#define MINT 0xff66d5a5u
#define CORAL 0xffef7983u

static struct aether_window_client client;
static struct aether_window_reply reply;
static struct arcade_state state;
static uint32_t window, width = 400, height = 250;
static unsigned vx, vy, vw, vh;
static bool playing, left_down, focused = true;

static unsigned size_of(const char *s) { unsigned n = 0; while (s[n]) ++n; return n; }
static bool rect(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t color) {
    return !w || !h || aether_window_client_buffer_fill(&client, window, x, y, w, h, color, &reply);
}
static bool text(unsigned x, unsigned y, const char *s, unsigned scale, uint32_t color) {
    unsigned n = size_of(s);
    while (n) {
        unsigned count = n > AETHER_WINDOW_TEXT_CAPACITY ? AETHER_WINDOW_TEXT_CAPACITY : n;
        if (!aether_window_client_text(&client, window, x, y, s, count, scale, color, &reply)) return false;
        x += count * 4u * scale; s += count; n -= count;
    }
    return true;
}
static void viewport(void) {
    vw = width - 16u;
    unsigned max = (height - 42u) * ARCADE_WIDTH / ARCADE_HEIGHT;
    if (vw > max) vw = max;
    vh = vw * ARCADE_HEIGHT / ARCADE_WIDTH;
    vx = (width - vw) / 2u;
    vy = 24u + (height - 40u - vh) / 2u;
}
static bool shape(int x, int y, int w, int h, uint32_t color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > ARCADE_WIDTH) w = ARCADE_WIDTH - x;
    if (y + h > ARCADE_HEIGHT) h = ARCADE_HEIGHT - y;
    if (w <= 0 || h <= 0) return true;
    unsigned left = vx + (unsigned)x * vw / ARCADE_WIDTH;
    unsigned top = vy + (unsigned)y * vh / ARCADE_HEIGHT;
    unsigned right = vx + (unsigned)(x+w) * vw / ARCADE_WIDTH;
    unsigned bottom = vy + (unsigned)(y+h) * vh / ARCADE_HEIGHT;
    return rect(left, top, right-left, bottom-top, color);
}
static bool diamond(int x, int y, uint32_t color) {
    return shape(x-3,y-8,6,3,color) && shape(x-6,y-5,12,3,color) &&
        shape(x-9,y-2,18,4,color) && shape(x-6,y+2,12,3,color) &&
        shape(x-3,y+5,6,3,color);
}
static void decimal(char out[24], uint32_t n) {
    char reversed[12]; unsigned k = 0, i = 0;
    do { reversed[k++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (k) out[i++] = reversed[--k];
    out[i] = 0;
}
static bool menu(void) {
    static const char *const names[] = {"01 VECTOR DRIVE", "02 SKY RUNNER", "03 PULSE GRID"};
    static const char *const details[] = {"LANE ARCADE", "JUMP ARCADE", "TARGET ARCADE"};
    static const uint32_t colors[] = {ICE, GOLD, MINT};
    for (unsigned i = 0; i < 3; ++i) {
        int y = 12 + (int)i * 56;
        if (!shape(12,y,296,44,PANEL) || !shape(12,y,4,44,colors[i]) ||
            !shape(24,y+8,30,28,LINE)) return false;
        if (i == 0) {
            if (!shape(31,y+11,16,19,colors[i]) || !shape(34,y+14,10,5,BACK) ||
                !shape(28,y+15,3,5,INK) || !shape(47,y+15,3,5,INK)) return false;
        } else if (i == 1) {
            if (!shape(30,y+19,17,9,colors[i]) || !shape(39,y+12,9,9,colors[i]) ||
                !shape(33,y+28,4,4,INK)) return false;
        } else if (!diamond(39,y+22,colors[i])) return false;
        unsigned sx = vx + 64u * vw / ARCADE_WIDTH;
        unsigned sy = vy + (unsigned)(y+9) * vh / ARCADE_HEIGHT;
        if (!text(sx, sy, names[i], 2, INK) || !text(sx, sy+13u, details[i], 1, colors[i]))
            return false;
    }
    return true;
}
static bool car(int x, int y, uint32_t color) {
    return shape(x-10,y-12,20,24,color) && shape(x-7,y-15,14,30,color) &&
        shape(x-6,y-8,12,6,BACK) && shape(x-6,y+5,12,4,LINE) &&
        shape(x-12,y-7,3,6,INK) && shape(x+9,y-7,3,6,INK);
}
static bool scene(void) {
    if (state.game == ARCADE_CARS) {
        if (!shape(76,0,168,180,PANEL) || !shape(76,0,2,180,ICE) ||
            !shape(242,0,2,180,ICE)) return false;
        for (int y = -20 + (int)(state.ticks * 3u % 20u); y < 180; y += 20)
            if (!shape(131,y,2,10,LINE) || !shape(187,y,2,10,LINE)) return false;
        for (unsigned i = 0; i < ARCADE_OBJECTS; ++i)
            if (state.objects[i].active && !car(state.objects[i].x,state.objects[i].y,CORAL)) return false;
        return car(104 + state.lane*56,146,ICE);
    }
    if (state.game == ARCADE_RUNNER) {
        for (int x = 0; x < 320; x += 32) {
            int at = x - (int)(state.ticks % 32u);
            if (!shape(at,150,15,2,LINE)) return false;
        }
        if (!shape(0,142,320,3,ICE) || !shape(0,155,320,25,PANEL)) return false;
        for (unsigned i = 0; i < ARCADE_OBJECTS; ++i)
            if (state.objects[i].active) {
                int x = state.objects[i].x;
                if (!shape(x-5,121,10,21,CORAL) || !shape(x-10,128,5,8,CORAL)) return false;
            }
        int y = 130 + state.jump;
        return shape(37,y-5,20,12,GOLD) && shape(48,y-11,12,10,GOLD) &&
            shape(39,y+7,5,7,INK) && shape(49,y+7,5,7,INK) && shape(55,y-8,2,2,BACK);
    }
    for (int y = 24; y < 180; y += 27) if (!shape(0,y,320,1,LINE)) return false;
    if (!diamond(36,state.y,ICE)) return false;
    for (unsigned i = 0; i < ARCADE_OBJECTS; ++i)
        if (state.objects[i].active && !diamond(state.objects[i].x,state.objects[i].y,CORAL)) return false;
    for (unsigned i = 0; i < ARCADE_PULSES; ++i)
        if (state.pulses[i].active && !shape(state.pulses[i].x,state.pulses[i].y-2,10,4,MINT)) return false;
    return true;
}
static bool draw(void) {
    viewport();
    if (!rect(0,0,width,height,BACK) || !rect(0,0,width,23,PANEL) ||
        !rect(0,0,3,23,ICE) || !text(10,6,"AETHER ARCADE",2,INK)) return false;
    if (!playing) {
        if (!menu()) return false;
    } else {
        if (!shape(0,0,320,180,BACK) || !scene()) return false;
        char score[24]; decimal(score,state.score);
        if (!text(vx+5u,vy+4u,"SCORE",1,ICE) || !text(vx+45u,vy+4u,score,1,INK)) return false;
        if (state.game == ARCADE_PULSES_GAME) {
            char lives[24]; decimal(lives,(uint32_t)(state.lives > 0 ? state.lives : 0));
            if (!text(vx+vw-42u,vy+4u,"LIVES",1,ICE) || !text(vx+vw-12u,vy+4u,lives,1,INK)) return false;
        }
        if (state.over || state.paused) {
            if (!shape(82,69,156,40,PANEL) ||
                !text(vx+100u*vw/320u,vy+76u*vh/180u,state.over ? "GAME OVER" : "PAUSED",2,GOLD) ||
                !text(vx+100u*vw/320u,vy+95u*vh/180u,state.over ? "R RESTART" : "P RESUME",1,INK))
                return false;
        }
    }
    const char *footer = !playing ? "1-3 SELECT   CLICK TO PLAY   Q CLOSE" :
        state.game == ARCADE_CARS ? "LEFT/RIGHT MOVE  P PAUSE  R RESTART  ESC MENU" :
        state.game == ARCADE_RUNNER ? "SPACE JUMP  P PAUSE  R RESTART  ESC MENU" :
        "UP/DOWN AIM  SPACE PULSE  P PAUSE  ESC MENU";
    unsigned footer_n = size_of(footer);
    if (footer_n * 4u + 12u <= width && !text(6,height-12u,footer,1,INK)) return false;
    return aether_window_client_present(&client,window,&reply);
}
static void start(unsigned game) {
    arcade_start(&state,(enum arcade_game)game,(uint32_t)aether_call0(AETHER_SYS_CLOCK_TICKS));
    playing = true;
    const char *markers[] = {"", "AETHER ARCADE CARS STARTED\n",
        "AETHER ARCADE RUNNER STARTED\n", "AETHER ARCADE PULSES STARTED\n"};
    aether_write(markers[game],size_of(markers[game]));
}
static void handle_key(uint32_t key) {
    if (!playing) {
        if (key >= '1' && key <= '3') start(key-'0');
        return;
    }
    if (key == 27u) { playing = false; return; }
    if (key == 'r') { start(state.game); return; }
    if (key == 'p') { state.paused = !state.paused; return; }
    if (key == ' ') arcade_action(&state);
    if (key == AETHER_KEY_LEFT || key == 'a') arcade_move(&state,-1,0);
    if (key == AETHER_KEY_RIGHT || key == 'd') arcade_move(&state,1,0);
    if (key == AETHER_KEY_UP || key == 'w') arcade_move(&state,0,-1);
    if (key == AETHER_KEY_DOWN || key == 's') arcade_move(&state,0,1);
}
static void handle_mouse(const struct aether_window_event *event) {
    bool pressed = (event->buttons & 1u) && !left_down;
    left_down = (event->buttons & 1u) != 0;
    int x = (int16_t)(event->code & 0xffffu), y = (int16_t)(event->code >> 16);
    if (!pressed || x < (int)vx || y < (int)vy || x >= (int)(vx+vw) || y >= (int)(vy+vh)) return;
    int gx = (x-(int)vx)*ARCADE_WIDTH/(int)vw, gy = (y-(int)vy)*ARCADE_HEIGHT/(int)vh;
    if (!playing) {
        for (unsigned i = 0; i < 3; ++i)
            if (gx >= 12 && gx < 308 && gy >= 12+(int)i*56 && gy < 56+(int)i*56) {
                start(i+1u); break;
            }
    } else if (state.game == ARCADE_RUNNER) arcade_action(&state);
    else if (state.game == ARCADE_CARS) arcade_move(&state,gx < 160 ? -1 : 1,0);
    else { arcade_aim(&state,gy); arcade_action(&state); }
}
static bool poll_event(struct aether_window_event *event) {
    if (client.event_count) return aether_window_client_event(&client,event);
    union aether_window_client_message message;
    uint64_t sender = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM,(uintptr_t)message.bytes,
                             sizeof(message.bytes),(uintptr_t)&sender);
    if (n != (int64_t)sizeof(message.event) || sender != client.compositor ||
        message.event.version != AETHER_WINDOW_PROTOCOL_VERSION ||
        !aether_window_client_event_type(message.event.type)) return false;
    *event = message.event;
    return aether_window_client_ack_event(&client,event);
}
int64_t aether_main(void) {
    if (!aether_window_client_connect(&client) ||
        !aether_window_client_open(&client,90,48,width,height,&window,&reply)) return 1;
    (void)aether_window_client_title(&client,window,"ARCADE",&reply);
    if (!draw()) return 2;
    aether_write("AETHER ARCADE READY\n",sizeof("AETHER ARCADE READY\n")-1);
    uint64_t last = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    bool clock_running = false;
    for (;;) {
        struct aether_window_event event;
        bool timed = playing && focused && !state.paused && !state.over;
        bool have = timed ? poll_event(&event) : aether_window_client_event(&client,&event);
        bool dirty = false;
        if (have) {
            if (event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST) break;
            if (event.type == AETHER_WINDOW_EVENT_KEY) {
                if (!playing && event.code == 'q') break;
                handle_key(event.code); dirty = true;
            }
            if (event.type == AETHER_WINDOW_EVENT_MOUSE) {
                bool pressed = (event.buttons & 1u) && !left_down;
                handle_mouse(&event); dirty = pressed;
            }
            if (event.type == AETHER_WINDOW_EVENT_FOCUS) {
                focused = event.code == AETHER_WINDOW_FOCUS_GAINED;
                if (!focused && playing) { state.paused = true; dirty = true; }
            }
            if (event.type == AETHER_WINDOW_EVENT_RESIZE) {
                width = event.code & 0xffffu; height = event.code >> 16;
                if (width < 320 || height < 210) {
                    if (!aether_window_client_move(&client,window,0,0,&reply) ||
                        !aether_window_client_resize(&client,window,320,210,&reply) ||
                        !aether_window_client_move(&client,window,90,48,&reply)) return 3;
                    width = 320; height = 210;
                }
                dirty = true;
            }
        }
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (!timed || !clock_running || !playing || state.paused || !focused || state.over) last = now;
        else if (now - last >= 4u) {
            unsigned steps = (unsigned)((now-last)/4u);
            if (steps > 5) steps = 5;
            for (unsigned i = 0; i < steps; ++i) arcade_step(&state);
            last = now; dirty = true;
        }
        clock_running = timed && playing && !state.paused && focused && !state.over;
        if (dirty && !draw()) return 2;
        if (timed && !have) (void)aether_call1(AETHER_SYS_WAIT_EVENT,2);
    }
    if (!aether_window_client_close(&client,window,&reply)) return 4;
    aether_write("AETHER ARCADE CLOSED\n",sizeof("AETHER ARCADE CLOSED\n")-1);
    return 0;
}
