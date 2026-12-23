#include "indicax.h"
#include "ui.h"
#include <assert.h>
#include <stdio.h>

static Catalog catalog;
static Update update;
static uint32_t frame[UI_WIDTH * UI_HEIGHT];

int main(void)
{
    static const struct {
        const char *installed, *available;
        IndicaXStatus expected;
    } cases[] = {
        {"1.23.6.0-1", "1.23.6.0-1", INDICAX_CURRENT},
        {"1.23.5.0-17", "1.23.6.0-1", INDICAX_UPDATE},
        {"1.23.5.0-9", "1.23.5.0-10", INDICAX_UPDATE},
        {"1.23.5.0-10", "1.23.5.0-9", INDICAX_OLDER},
        {"1.23.6.0-1", "1.23.5.0-17", INDICAX_OLDER},
        {"1.23.6.0", "1.23.6.0-1", INDICAX_UPDATE},
        {"1.0.9", "1.23.6.0-1", INDICAX_UPDATE},
        {"1.23.6.0-1\r\n", "1.23.6.0-1", INDICAX_CURRENT},
        {"", "1.23.6.0-1", INDICAX_UNKNOWN},
        {"1.23.6.0-", "1.23.6.0-1", INDICAX_UNKNOWN},
        {"1.23.6.0-1bad", "1.23.6.0-1", INDICAX_UNKNOWN},
        {"1.23.6.0-123456", "1.23.6.0-1", INDICAX_UNKNOWN},
        {"1.23.6.0-1", "1.23.6.0-2-beta", INDICAX_UNKNOWN}
    };
    UiView view = {.screen = UI_FILES, .update = &update, .catalog = &catalog, .channel = CAT_INDICAX};
    ui_render(frame, UI_WIDTH, &view);
    catalog.count = 1;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        assert(indicax_status(cases[i].installed, cases[i].available) == cases[i].expected);
        strcpy(update.installed, cases[i].installed);
        strcpy(catalog.assets[0].release, cases[i].available);
        ui_render(frame, UI_WIDTH, &view);
    }
    return 0;
}
