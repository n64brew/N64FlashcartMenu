#include <assert.h>
#include <stdio.h>

#include "menu/controller_test_state.h"

static void test_ranges_and_reconnect(void) {
    controller_test_state_t s = {0};
    controller_test_update(&s, true, 12, -15, false, false, false, 0);
    assert(s.sampled && s.min_x == 12 && s.max_x == 12);
    assert(s.min_y == -15 && s.max_y == -15);
    controller_test_update(&s, true, -128, 127, false, false, false, 20);
    controller_test_update(&s, true, 127, -128, false, false, false, 40);
    assert(s.min_x == -128 && s.max_x == 127);
    assert(s.min_y == -128 && s.max_y == 127);
    controller_test_update(&s, false, 0, 0, false, false, false, 60);
    assert(!s.sampled && !s.rumble_active);
    controller_test_update(&s, true, -3, 4, false, false, false, 80);
    assert(s.min_x == -3 && s.max_x == -3 && s.min_y == 4 && s.max_y == 4);
}

static void test_exit_hold(void) {
    controller_test_state_t s = {0};
    assert(!controller_test_update(&s, true, 0, 0, true, false, false, 0));
    assert(!controller_test_update(&s, true, 0, 0, true, false, false, 999));
    assert(!controller_test_update(&s, true, 0, 0, false, false, false, 1000));
    assert(!controller_test_update(&s, true, 0, 0, true, false, false, 1100));
    assert(!controller_test_update(&s, true, 0, 0, true, false, false, 2099));
    assert(controller_test_update(&s, true, 0, 0, true, false, false, 2100));
}

static void test_rumble_pulse(void) {
    controller_test_state_t s = {0};
    controller_test_update(&s, true, 0, 0, false, true, true, 0);
    assert(!s.rumble_active); // Chord held on entry does not start rumble.
    controller_test_update(&s, true, 0, 0, false, false, true, 10);
    controller_test_update(&s, true, 0, 0, false, true, true, 20);
    assert(s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, false, true, 100);
    controller_test_update(&s, true, 0, 0, false, true, true, 200);
    assert(s.rumble_active && s.rumble_since == 20); // No extension.
    controller_test_update(&s, true, 0, 0, false, true, true, 519);
    assert(s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, true, true, 520);
    assert(!s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, true, true, 2000);
    assert(!s.rumble_active); // Held chord cannot retrigger.
    controller_test_update(&s, true, 0, 0, false, false, true, 2001);
    controller_test_update(&s, true, 0, 0, false, true, true, 2002);
    assert(s.rumble_active);
}

static void test_rumble_cleanup(void) {
    controller_test_state_t s = {0};
    controller_test_update(&s, true, 0, 0, false, false, false, 0);
    controller_test_update(&s, true, 0, 0, false, true, false, 50);
    assert(!s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, true, true, 100);
    assert(!s.rumble_active); // Accessory insertion while chord held.
    controller_test_update(&s, true, 0, 0, false, false, true, 150);
    controller_test_update(&s, true, 0, 0, false, true, true, 200);
    assert(s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, true, false, 250);
    assert(!s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, false, true, 300);
    controller_test_update(&s, true, 0, 0, false, true, true, 350);
    controller_test_update(&s, true, 0, 0, true, true, true, 400);
    assert(!s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, true, true, 450);
    assert(!s.rumble_active);
    controller_test_update(&s, true, 0, 0, false, false, true, 500);
    controller_test_update(&s, true, 0, 0, false, true, true, 550);
    controller_test_update(&s, false, 0, 0, true, true, true, 600);
    assert(!s.rumble_active && !s.start_held && !s.rumble_armed);
}

static void test_independent_ports(void) {
    controller_test_state_t ports[4] = {0};
    controller_test_update(&ports[0], true, 50, -50, false, false, true, 0);
    controller_test_update(&ports[3], true, -10, 10, true, false, true, 0);
    controller_test_update(&ports[0], true, 70, -80, false, true, true, 1);
    assert(ports[0].rumble_active && !ports[3].rumble_active);
    assert(ports[0].max_x == 70 && ports[3].max_x == -10);
    assert(!ports[1].sampled && !ports[2].sampled);
    assert(controller_test_update(&ports[3], true, 0, 0, true, false, true, 1000));
}

int main(void) {
    test_ranges_and_reconnect();
    test_exit_hold();
    test_rumble_pulse();
    test_rumble_cleanup();
    test_independent_ports();
    puts("Controller test state: 5 cases passed");
    return 0;
}
