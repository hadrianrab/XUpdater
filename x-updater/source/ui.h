#pragma once

#include "catalog.h"

enum { UI_WIDTH = 1280, UI_HEIGHT = 720 };

typedef enum {
    UI_HOME, UI_FILES, UI_REVIEW, UI_APP_UPDATE, UI_APP_RESTART,
    UI_FIRMWARE_CONFIRM, UI_MESSAGE, UI_BUSY, UI_RECOVERY,
    UI_CATALOG_ENTRY, UI_CATALOG_CONFIRM
} UiScreen;

typedef struct {
    UiScreen screen;
    const Update *update;
    const Catalog *catalog;
    unsigned channel;
    unsigned selected;
    const char *title;
    const char *detail;
    const char *phase;
    uint64_t step;
    uint64_t total;
    uint64_t transfer_speed;
    bool transfer;
    bool byte_progress;
} UiView;

void ui_render(uint32_t *pixels, unsigned stride, const UiView *view);
