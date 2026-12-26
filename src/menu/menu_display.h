/**
 * @file menu_display.h
 * @brief Menu video output configuration
 * @ingroup menu
 */

#ifndef MENU_DISPLAY_H__
#define MENU_DISPLAY_H__

#include "menu_state.h"

/** @brief Configure or reconfigure the display from current menu settings. */
void menu_display_configure (const settings_t *settings);

/** @brief Reconfigure video output on the next frame (safe between frames). */
void menu_display_schedule_reinit (menu_t *menu);

#endif
