/**
 * @file ed64_v3_clock.h
 * @brief EverDrive-64 V3 clock chip
 * @ingroup flashcart
 */

#ifndef FLASHCART_ED64_V3_CLOCK_H__
#define FLASHCART_ED64_V3_CLOCK_H__

#include <stdbool.h>
#include <time.h>

/**
 * @brief Read the battery-backed clock.
 * @return false if the chip does not answer, or lost power since it was last set.
 */
bool ed64_v3_clock_read (time_t *time);

/** @brief Set the battery-backed clock. Years 2000 to 2099 only. */
bool ed64_v3_clock_write (time_t time);

#endif
