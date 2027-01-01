/**
 * @file ed64_v3.h
 * @brief EverDrive-64 V3, started by the official OS 3.06
 * @ingroup flashcart
 */

#ifndef FLASHCART_ED64_V3_H__
#define FLASHCART_ED64_V3_H__

#include <stdbool.h>
#include <stdint.h>

#include "../flashcart.h"

/**
 * @brief Check for a V3 whose OS has already configured the FPGA.
 *
 * Such a cart exposes the X-series register bank, so libcart reports it as CART_EDX.
 * Call only after libcart has unlocked the registers.
 */
bool ed64_v3_detect (void);

flashcart_t *ed64_v3_get_flashcart (void);

/** @brief Write a cart register. */
void ed64_v3_reg_write (uint32_t reg, uint32_t value);

/** @brief Read a cart register. */
uint32_t ed64_v3_reg_read (uint32_t reg);

#endif
