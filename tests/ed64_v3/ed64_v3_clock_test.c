#include <acutest.h>
#include <string.h>
#include <time.h>

#include "../../src/flashcart/ed64/ed64_v3_clock.c"

#define CHIP_STATUS     (15)
#define CHIP_STOPPED    (0x80)
#define BUSY_POLLS      (3)

#define TIME_2000       (946684800LL)
#define TIME_2100       (4102444800LL)
#define TIME_TEST       (1798749296LL)

/** @brief Progress of a transfer on the simulated I2C bus. */
typedef enum {
    BUS_IDLE,
    BUS_STARTED,
    BUS_REGISTER,
    BUS_WRITE,
    BUS_READ,
    BUS_READ_DONE,
} bus_state_t;

static struct {
    uint8_t regs[16];
    unsigned pointer;
    bus_state_t state;
    uint32_t command;
    uint8_t last;
    bool no_answer;
    int busy;
    bool absent;    // The chip does not answer
    bool stuck;     // The bus never becomes ready
} chip;

static void reset (void) {
    // Like a chip that has just lost power
    memset(&chip, 0, sizeof(chip));
    chip.regs[CHIP_STATUS] = CHIP_STOPPED;
}

void ed64_v3_reg_write (uint32_t reg, uint32_t value) {
    if (reg == REG_I2C_CMD) {
        chip.command = value;
        return;
    }
    TEST_ASSERT(reg == REG_I2C_DAT);

    value &= 0xFF;
    chip.busy = BUSY_POLLS;
    chip.no_answer = false;

    bool release = chip.command & I2C_RELEASE;
    switch (chip.command & 0x30) {
        case I2C_CMD_START:
            chip.state = BUS_STARTED;
            break;

        case I2C_CMD_STOP:
            chip.state = BUS_IDLE;
            break;

        case I2C_CMD_DATA:
            switch (chip.state) {
                case BUS_STARTED:
                    // The cart's identity EEPROM is on the same bus. Nothing else may be addressed.
                    TEST_ASSERT((value & ~1) == CLOCK_ADDRESS);
                    TEST_CHECK(release);
                    chip.no_answer = chip.absent;
                    chip.state = chip.absent ? BUS_IDLE : (value & 1) ? BUS_READ : BUS_REGISTER;
                    break;
                case BUS_REGISTER:
                    TEST_ASSERT(value < sizeof(chip.regs));
                    TEST_CHECK(release);
                    chip.pointer = value;
                    chip.state = BUS_WRITE;
                    break;
                case BUS_WRITE:
                    TEST_ASSERT(chip.pointer < sizeof(chip.regs));
                    TEST_CHECK(release);
                    chip.regs[chip.pointer++] = value;
                    break;
                case BUS_READ:
                    TEST_CHECK(value == 0xFF);
                    chip.last = chip.regs[chip.pointer++ % sizeof(chip.regs)];
                    chip.no_answer = release;
                    chip.state = release ? BUS_READ_DONE : BUS_READ;
                    break;
                default:
                    TEST_CHECK_(false, "byte sent at the wrong moment");
            }
            break;

        default:
            TEST_CHECK_(false, "unknown bus command");
    }
}

uint32_t ed64_v3_reg_read (uint32_t reg) {
    if (reg == REG_I2C_DAT) {
        return chip.last;
    }
    TEST_ASSERT(reg == REG_I2C_CMD);
    if (chip.stuck) {
        return I2C_BUSY;
    }
    if (chip.busy > 0) {
        chip.busy--;
        return I2C_BUSY;
    }
    return chip.no_answer ? I2C_NO_ANSWER : 0;
}

static void test_lost_power (void) {
    time_t time;
    reset();
    TEST_CHECK(!ed64_v3_clock_read(&time));
    TEST_CHECK(chip.state == BUS_IDLE);
    // Setting the clock starts it again
    TEST_CHECK(ed64_v3_clock_write(TIME_TEST));
    TEST_CHECK(!(chip.regs[CHIP_STATUS] & CHIP_STOPPED));
    TEST_CHECK(ed64_v3_clock_read(&time) && (time == TIME_TEST));
}

static void test_dates (void) {
    reset();
    // Steps through the whole range, and through all times of the day
    for (time_t expected = TIME_2000; expected < TIME_2100; expected += (13 * 86400) + 3607) {
        time_t time = 0;
        TEST_ASSERT(ed64_v3_clock_write(expected));
        TEST_ASSERT(ed64_v3_clock_read(&time));
        TEST_CHECK(time == expected);
        TEST_MSG("expected %lld, got %lld", (long long) (expected), (long long) (time));
    }
    TEST_CHECK(chip.state == BUS_IDLE);
}

static void test_out_of_range (void) {
    reset();
    TEST_CHECK(ed64_v3_clock_write(TIME_TEST));
    TEST_CHECK(!ed64_v3_clock_write(TIME_2000 - 1));
    TEST_CHECK(!ed64_v3_clock_write(TIME_2100));
    time_t time;
    TEST_CHECK(ed64_v3_clock_read(&time) && (time == TIME_TEST));
}

static void test_invalid_registers (void) {
    static const struct { int reg; uint8_t value; } invalid[] = {
        { 0, 0x5A }, { 0, 0x60 }, { 1, 0x60 }, { 2, 0x24 }, { 2, 0x52 },
        { 4, 0x00 }, { 4, 0x32 }, { 5, 0x00 }, { 5, 0x13 }, { 6, 0xA0 },
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        time_t time;
        reset();
        TEST_CHECK(ed64_v3_clock_write(TIME_TEST));
        chip.regs[invalid[i].reg] = invalid[i].value;
        TEST_CHECK(!ed64_v3_clock_read(&time));
        TEST_MSG("register %d = %02X", invalid[i].reg, invalid[i].value);
    }
}

static void test_no_chip (void) {
    time_t time;
    reset();
    chip.absent = true;
    TEST_CHECK(!ed64_v3_clock_read(&time));
    TEST_CHECK(!ed64_v3_clock_write(TIME_TEST));
    TEST_CHECK(chip.state == BUS_IDLE);
}

static void test_stuck_bus (void) {
    time_t time;
    reset();
    chip.stuck = true;
    // Must give up instead of waiting forever
    TEST_CHECK(!ed64_v3_clock_read(&time));
    TEST_CHECK(!ed64_v3_clock_write(TIME_TEST));
}

TEST_LIST = {
    { "clock that lost power", test_lost_power },
    { "dates from 2000 to 2099", test_dates },
    { "dates out of range", test_out_of_range },
    { "invalid clock registers", test_invalid_registers },
    { "no clock chip", test_no_chip },
    { "stuck bus", test_stuck_bus },
    { NULL, NULL }
};
