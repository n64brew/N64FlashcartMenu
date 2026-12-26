/**
 * @file controller_test_state.h
 * @brief Hardware-independent controller diagnostic state.
 */
#ifndef CONTROLLER_TEST_STATE_H__
#define CONTROLLER_TEST_STATE_H__

#include <stdbool.h>
#include <stdint.h>

#define CONTROLLER_TEST_EXIT_MS 1000
#define CONTROLLER_TEST_RUMBLE_MS 500

typedef struct {
    bool sampled;
    int8_t min_x, max_x, min_y, max_y;
    bool start_held;
    uint64_t start_since;
    bool rumble_armed;
    bool rumble_active;
    uint64_t rumble_since;
} controller_test_state_t;

/**
 * Update one controller's observed range and timed controls.
 * A disconnected or replaced controller starts with a fresh state.
 * Return true when Start has been held continuously long enough to exit.
 */
static inline bool controller_test_update(controller_test_state_t *state,
    bool connected, int8_t x, int8_t y, bool start, bool rumble_chord,
    bool rumble_supported, uint64_t now)
{
    if (!connected) {
        *state = (controller_test_state_t){0};
        return false;
    }

    if (!state->sampled) {
        state->min_x = state->max_x = x;
        state->min_y = state->max_y = y;
        state->sampled = true;
    } else {
        if (x < state->min_x) state->min_x = x;
        if (x > state->max_x) state->max_x = x;
        if (y < state->min_y) state->min_y = y;
        if (y > state->max_y) state->max_y = y;
    }

    if (start && !state->start_held) state->start_since = now;
    state->start_held = start;

    // A held chord must not start rumble upon entering or reconnecting.
    // A pulse expires even if the chord remains held.
    if (!rumble_supported || start) {
        state->rumble_active = false;
        state->rumble_armed = false;
    } else {
        if (state->rumble_active &&
            now - state->rumble_since >= CONTROLLER_TEST_RUMBLE_MS) {
            state->rumble_active = false;
        }
        if (!rumble_chord) {
            state->rumble_armed = true;
        } else if (state->rumble_armed) {
            state->rumble_armed = false;
            if (!state->rumble_active) {
                state->rumble_active = true;
                state->rumble_since = now;
            }
        }
    }

    return start && now - state->start_since >= CONTROLLER_TEST_EXIT_MS;
}

#endif
