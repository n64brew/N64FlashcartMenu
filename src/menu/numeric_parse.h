/** @brief Checked numeric parsing for text imported from files. */
#ifndef MENU_NUMERIC_PARSE_H__
#define MENU_NUMERIC_PARSE_H__

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

static inline const char *menu_skip_space(const char *text) {
    while (isspace((unsigned char)*text)) text++;
    return text;
}

/** Parse an unsigned token, leaving the caller to check its delimiter. */
static inline bool menu_parse_unsigned(const char **text, int base, uint32_t max, uint32_t *value) {
    const char *start = menu_skip_space(*text);
    if (*start == '+' || *start == '-') return false;
    char *end;
    errno = 0;
    unsigned long number = strtoul(start, &end, base);
    if (end == start || errno == ERANGE || number > max) return false;
    *text = end;
    *value = (uint32_t)number;
    return true;
}

/** Track tags contain a number or a number/total pair; zero means unknown. */
static inline int menu_parse_track_number(const char *text) {
    uint32_t track, total;
    if (!menu_parse_unsigned(&text, 10, INT_MAX, &track)) return 0;
    text = menu_skip_space(text);
    if (*text == '/') {
        text++;
        if (!menu_parse_unsigned(&text, 10, INT_MAX, &total)) return 0;
        text = menu_skip_space(text);
    }
    return *text == '\0' ? (int)track : 0;
}

#endif
