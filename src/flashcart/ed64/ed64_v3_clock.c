/**
 * @file ed64_v3_clock.c
 * @brief EverDrive-64 V3 clock chip
 * @ingroup flashcart
 *
 * The clock is a DS1337 compatible chip on the cart's I2C bus. It is read directly, because
 * the cart's joybus RTC corrupts EEPROM saves while it is enabled. The register sequences
 * are the ones OS 3.06 uses.
 *
 * The bus also holds the cart's identity EEPROM (address 0xA2). Never write to it: every
 * transfer in this file uses CLOCK_ADDRESS.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ed64_v3.h"
#include "ed64_v3_clock.h"

#define REG_I2C_CMD         (0x1F800018)
#define REG_I2C_DAT         (0x1F80001C)

#define I2C_CMD_DATA        (0x10)
#define I2C_CMD_START       (0x20)
#define I2C_CMD_STOP        (0x30)
#define I2C_RELEASE         (0x01)  // Leave the acknowledge bit to the chip, or end a read
#define I2C_NO_ANSWER       (0x01)
#define I2C_BUSY            (0x80)
#define I2C_BUSY_POLLS      (20000) // Far longer than a byte takes, but never endless

#define CLOCK_ADDRESS       (0xD0)
#define CLOCK_REGS          (16)
#define CLOCK_CHUNK         (8)
#define CLOCK_STATUS        (15)
#define CLOCK_STOPPED       (0x80)
#define CLOCK_12_HOUR       (0x40)

static bool i2c_exchange (uint8_t value) {
    ed64_v3_reg_write(REG_I2C_DAT, value);
    for (int i = 0; i < I2C_BUSY_POLLS; i++) {
        if (!(ed64_v3_reg_read(REG_I2C_CMD) & I2C_BUSY)) {
            return true;
        }
    }
    return false;
}

static void i2c_data_mode (uint32_t release) {
    uint32_t status = ed64_v3_reg_read(REG_I2C_CMD) & 0xFF;
    ed64_v3_reg_write(REG_I2C_CMD, status | I2C_CMD_DATA | release);
}

static bool i2c_send (uint8_t value) {
    return i2c_exchange(value) && !(ed64_v3_reg_read(REG_I2C_CMD) & I2C_NO_ANSWER);
}

static bool i2c_start (uint8_t address) {
    uint32_t status = ed64_v3_reg_read(REG_I2C_CMD) & 0xFF;
    ed64_v3_reg_write(REG_I2C_CMD, I2C_CMD_START);
    if (!i2c_exchange(0xFF)) {
        return false;
    }
    ed64_v3_reg_write(REG_I2C_CMD, status | I2C_CMD_DATA | I2C_RELEASE);
    return i2c_send(address);
}

static bool i2c_stop (void) {
    ed64_v3_reg_write(REG_I2C_CMD, I2C_CMD_STOP);
    return i2c_exchange(0xFF);
}

static bool clock_read_regs (uint8_t *regs) {
    bool ok = i2c_start(CLOCK_ADDRESS) && i2c_send(0) && i2c_start(CLOCK_ADDRESS | 1);
    if (ok) {
        i2c_data_mode(0);
        for (int i = 0; ok && (i < CLOCK_REGS); i++) {
            ok = i2c_exchange(0xFF);
            regs[i] = ed64_v3_reg_read(REG_I2C_DAT) & 0xFF;
        }
        // One more byte without acknowledge makes the chip release the bus
        i2c_data_mode(I2C_RELEASE);
        ok = i2c_exchange(0xFF) && ok;
    }
    return i2c_stop() && ok;
}

static bool clock_write_regs (const uint8_t *regs) {
    bool ok = true;
    for (int start = 0; ok && (start < CLOCK_REGS); start += CLOCK_CHUNK) {
        ok = i2c_start(CLOCK_ADDRESS) && i2c_send(start);
        for (int i = 0; ok && (i < CLOCK_CHUNK); i++) {
            ok = i2c_send(regs[start + i]);
        }
        ok = i2c_stop() && ok;
    }
    return ok;
}

static bool from_bcd (uint8_t bcd, int min, int max, int *value) {
    *value = ((bcd >> 4) * 10) + (bcd & 0x0F);
    return ((bcd & 0x0F) <= 9) && (*value >= min) && (*value <= max);
}

static uint8_t to_bcd (int value) {
    return ((value / 10) << 4) | (value % 10);
}

bool ed64_v3_clock_read (time_t *time) {
    uint8_t regs[CLOCK_REGS];
    struct tm tm = {0};

    if (!clock_read_regs(regs) || (regs[CLOCK_STATUS] & CLOCK_STOPPED) || (regs[2] & CLOCK_12_HOUR)) {
        return false;
    }

    int month, year;
    if (!from_bcd(regs[0] & 0x7F, 0, 59, &tm.tm_sec) ||
        !from_bcd(regs[1] & 0x7F, 0, 59, &tm.tm_min) ||
        !from_bcd(regs[2] & 0x3F, 0, 23, &tm.tm_hour) ||
        !from_bcd(regs[4] & 0x3F, 1, 31, &tm.tm_mday) ||
        !from_bcd(regs[5] & 0x1F, 1, 12, &month) ||
        !from_bcd(regs[6], 0, 99, &year)) {
        return false;
    }
    tm.tm_mon = month - 1;
    tm.tm_year = year + 100;

    *time = mktime(&tm);
    return true;
}

bool ed64_v3_clock_write (time_t time) {
    uint8_t regs[CLOCK_REGS] = {0}; // Also turns the alarms off, and clears the stopped flag
    struct tm tm;

    if ((gmtime_r(&time, &tm) == NULL) || (tm.tm_year < 100) || (tm.tm_year > 199)) {
        return false;
    }

    regs[0] = to_bcd(tm.tm_sec);
    regs[1] = to_bcd(tm.tm_min);
    regs[2] = to_bcd(tm.tm_hour);
    regs[3] = (tm.tm_wday == 0) ? 7 : tm.tm_wday;
    regs[4] = to_bcd(tm.tm_mday);
    regs[5] = to_bcd(tm.tm_mon + 1);
    regs[6] = to_bcd(tm.tm_year - 100);

    time_t now;
    return clock_write_regs(regs) && ed64_v3_clock_read(&now) && (now >= time) && (now <= (time + 2));
}
