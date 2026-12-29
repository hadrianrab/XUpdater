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
    view.screen = UI_REVIEW;
    view.title = "Revisar atualização do IndicaX";
    ui_render(frame, UI_WIDTH, &view);
    static uint32_t review[UI_WIDTH * UI_HEIGHT];
    memcpy(review, frame, sizeof(frame));
    for (unsigned i = 0; i < CLEAN_COUNT; ++i)
        update.cleanup[i] = (CleanupGroup){ .enabled = i < 2, .count = i + 1, .bytes = 1000000 };
    ui_render(frame, UI_WIDTH, &view);
    assert(!memcmp(review, frame, sizeof(frame)));
    view.screen = UI_CLEANUP;
    view.title = "Limpeza do IndicaX";
    for (unsigned i = 0; i < CLEAN_COUNT; ++i) {
        view.cleanup_row = i;
        ui_render(frame, UI_WIDTH, &view);
        memcpy(review, frame, sizeof(frame));
        update.cleanup[i].enabled = !update.cleanup[i].enabled;
        ui_render(frame, UI_WIDTH, &view);
        assert(memcmp(review, frame, sizeof(frame)));
    }
    return 0;
}
