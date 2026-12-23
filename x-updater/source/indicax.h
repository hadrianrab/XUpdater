#pragma once

#include <stdbool.h>
#include <string.h>

/* Legacy packages have three or four components. Missing components are zero.
 * The revision after '-' is numeric, so 1.23.5.0-10 follows 1.23.5.0-9. */
static inline bool indicax_parse(const char *text, unsigned parts[5])
{
    memset(parts, 0, 5 * sizeof(*parts));
    for (unsigned i = 0; i < 5; ++i) {
        unsigned digits = 0;
        while (*text >= '0' && *text <= '9') {
            if (++digits > 5)
                return false;
            parts[i] = parts[i] * 10 + (unsigned)(*text++ - '0');
        }
        if (!digits)
            return false;
        if (i >= 2 && (!*text || *text == '\r' || *text == '\n')) {
            while (*text == '\r' || *text == '\n')
                ++text;
            return !*text;
        }
        if (i == 4 || *text++ != (i == 3 ? '-' : '.'))
            return false;
    }
    return false;
}

typedef enum {
    INDICAX_UNKNOWN, INDICAX_CURRENT, INDICAX_UPDATE, INDICAX_OLDER
} IndicaXStatus;

/* Compare the package on the card with the offer, never with the running CFW. */
static inline IndicaXStatus indicax_status(const char *installed, const char *available)
{
    unsigned local[5], remote[5];
    if (!indicax_parse(installed, local) || !indicax_parse(available, remote))
        return INDICAX_UNKNOWN;
    for (unsigned i = 0; i < 5; ++i)
        if (remote[i] != local[i])
            return remote[i] > local[i] ? INDICAX_UPDATE : INDICAX_OLDER;
    return INDICAX_CURRENT;
}
