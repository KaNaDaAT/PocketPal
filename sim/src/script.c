#include "script.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hal_sim.h"

#define STEPS_MAX 256
#define CENTER 233
#define CLICK_MS 80
#define LONG_MS 900
#define STROKE_MOVES 8
#define STROKE_PX 50
#define MOVE_MS 40
/* LVGL drops a gesture when one input read sees no movement, so a swipe has to be quick. */
#define SWIPE_MOVES 6
#define SWIPE_PX 30
#define SWIPE_MS 8
#define SCRIPT_MOUSE 77 /* marks scripted mouse events */

typedef enum { STEP_DOWN, STEP_MOVE, STEP_UP, STEP_KEY, STEP_TILT } step_kind_t;

typedef struct {
    uint32_t at;
    step_kind_t kind;
    int x;
    int y;
    SDL_Keycode key;
    float tilt;
    bool board;
} step_t;

static step_t steps[STEPS_MAX];
static int step_count;
static int next_step;
static bool adding_to_board;
static bool filter_set;

/** Drops mouse events the script did not send, so a real cursor over the window cannot interfere. */
static int mouse_filter(void *user, SDL_Event *e)
{
    (void)user;
    switch (e->type) {
    case SDL_MOUSEMOTION: return e->motion.which == SCRIPT_MOUSE;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: return e->button.which == SCRIPT_MOUSE;
    case SDL_MOUSEWHEEL: return 0;
    default: return 1;
    }
}

/** Inserts a step and keeps the list sorted by time. */
static bool push(uint32_t at, step_kind_t kind, int x, int y, SDL_Keycode key)
{
    if (step_count == STEPS_MAX) {
        return false;
    }
    int i = step_count++;
    while (i > 0 && steps[i - 1].at > at) {
        steps[i] = steps[i - 1];
        i--;
    }
    steps[i] = (step_t){at, kind, x, y, key, 0.0f, adding_to_board};
    return true;
}

static bool swipe(uint32_t at, const char *dir)
{
    int dx = 0, dy = 0;
    if (!strcmp(dir, "up")) {
        dy = -1;
    } else if (!strcmp(dir, "down")) {
        dy = 1;
    } else if (!strcmp(dir, "left")) {
        dx = -1;
    } else if (!strcmp(dir, "right")) {
        dx = 1;
    } else {
        return false;
    }
    bool ok = push(at, STEP_DOWN, CENTER, CENTER, 0);
    for (int i = 1; i <= SWIPE_MOVES && ok; i++) {
        ok = push(at + i * SWIPE_MS, STEP_MOVE, CENTER + dx * SWIPE_PX * i, CENTER + dy * SWIPE_PX * i, 0);
    }
    const int end = SWIPE_PX * SWIPE_MOVES;
    return ok && push(at + (SWIPE_MOVES + 1) * SWIPE_MS, STEP_UP, CENTER + dx * end, CENTER + dy * end, 0);
}

bool script_add(const char *spec)
{
    unsigned at;
    char action[16];
    char args[32] = "";
    char line[64];
    if (snprintf(line, sizeof line, "%s", spec) >= (int)sizeof line) {
        return false;
    }
    char *target = strstr(line, "@board");
    adding_to_board = target != NULL;
    if (target) {
        *target = 0;
    }
    if (sscanf(line, "%u:%15[a-z]:%31s", &at, action, args) < 2) {
        return false;
    }
    int x = CENTER, y = CENTER;
    sscanf(args, "%d,%d", &x, &y);

    if (!strcmp(action, "tap")) {
        return push(at, STEP_DOWN, x, y, 0) && push(at + CLICK_MS, STEP_UP, x, y, 0);
    }
    if (!strcmp(action, "double")) {
        return push(at, STEP_DOWN, x, y, 0) && push(at + CLICK_MS, STEP_UP, x, y, 0) &&
               push(at + 2 * CLICK_MS, STEP_DOWN, x, y, 0) && push(at + 3 * CLICK_MS, STEP_UP, x, y, 0);
    }
    if (!strcmp(action, "long")) {
        return push(at, STEP_DOWN, x, y, 0) && push(at + LONG_MS, STEP_UP, x, y, 0);
    }
    if (!strcmp(action, "stroke")) {
        bool ok = push(at, STEP_DOWN, x, y, 0);
        for (int i = 1; i <= STROKE_MOVES && ok; i++) {
            ok = push(at + i * MOVE_MS, STEP_MOVE, x + (i % 2 ? STROKE_PX : -STROKE_PX), y, 0);
        }
        return ok && push(at + (STROKE_MOVES + 1) * MOVE_MS, STEP_UP, x, y, 0);
    }
    if (!strcmp(action, "swipe")) {
        return swipe(at, args);
    }
    if (!strcmp(action, "tilt")) {
        if (!push(at, STEP_TILT, 0, 0, 0)) {
            return false;
        }
        for (int i = step_count - 1; i >= 0; i--) {
            if (steps[i].kind == STEP_TILT && steps[i].at == at) {
                steps[i].tilt = strtof(args, NULL);
                break;
            }
        }
        return true;
    }
    if (!strcmp(action, "key")) {
        static const struct {
            const char *name;
            SDL_Keycode key;
        } NAMED[] = {{"left", SDLK_LEFT}, {"right", SDLK_RIGHT}, {"up", SDLK_UP}, {"down", SDLK_DOWN}};
        for (size_t i = 0; i < sizeof NAMED / sizeof NAMED[0]; i++) {
            if (!strcmp(args, NAMED[i].name)) {
                return push(at, STEP_KEY, 0, 0, NAMED[i].key);
            }
        }
        return args[0] && !args[1] && push(at, STEP_KEY, 0, 0, (SDL_Keycode)args[0]);
    }
    return false;
}

void script_run(uint32_t elapsed_ms, uint32_t panel_window, uint32_t board_window)
{
    if (step_count && !filter_set) {
        filter_set = true;
        SDL_SetEventFilter(mouse_filter, NULL);
    }
    /* One step per call, so a press and its release never reach LVGL in the same frame after a stall. */
    if (next_step < step_count && steps[next_step].at <= elapsed_ms) {
        const step_t *s = &steps[next_step++];
        const uint32_t window_id = s->board ? board_window : panel_window;
        SDL_Event e;
        memset(&e, 0, sizeof e);
        switch (s->kind) {
        case STEP_DOWN:
        case STEP_UP:
            e.type = s->kind == STEP_DOWN ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            e.button.windowID = window_id;
            e.button.which = SCRIPT_MOUSE;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.state = s->kind == STEP_DOWN ? SDL_PRESSED : SDL_RELEASED;
            e.button.clicks = 1;
            e.button.x = s->x;
            e.button.y = s->y;
            break;
        case STEP_MOVE:
            e.type = SDL_MOUSEMOTION;
            e.motion.windowID = window_id;
            e.motion.which = SCRIPT_MOUSE;
            e.motion.state = SDL_BUTTON_LMASK;
            e.motion.x = s->x;
            e.motion.y = s->y;
            break;
        case STEP_KEY:
            e.type = SDL_KEYDOWN;
            e.key.windowID = window_id;
            e.key.state = SDL_PRESSED;
            e.key.keysym.sym = s->key;
            break;
        case STEP_TILT:
            hal_sim_set_tilt(s->tilt);
            return;
        }
        SDL_PushEvent(&e);
    }
}
