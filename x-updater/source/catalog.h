#pragma once

#include "download.h"
#include "update.h"

#define CATALOG_CAPACITY 512
#define CATALOG_PAGE_SIZE 12

typedef enum { CAT_INDICAX, CAT_FIRMWARE, CAT_MODS, CAT_TRANSLATIONS, CAT_APP } Channel;

void catalog_refresh_curated(void);

typedef struct {
    char name[128];
    char release[48];
    char url[512];
    char sha256[65];
    unsigned size;
    char title[128];
    char author[80];
    char source[512];
    char note[256];
    char game[128];
    char title_id[17];
    char requirement[192];
    char evidence[200];
} Asset;

typedef struct {
    Asset assets[CATALOG_CAPACITY];
    unsigned count;
    unsigned page;
    bool next_page;
    bool curated;
    char repo[100];
} Catalog;

const char *catalog_title(Channel channel);
bool catalog_parse(Catalog *list, Channel channel, const char *repo, const char *json);
bool catalog_parse_curated(Catalog *list, Channel channel, unsigned page, const char *json);
bool catalog_load(Update *u, Catalog *list, Channel channel, unsigned page);
bool catalog_download(Update *u, Channel channel, const Asset *asset, char result[XU_PATH],
                      DownloadProgress download_progress,
                      OperationProgress prepare_progress);
bool catalog_prepare_app_restart(Update *u);
void catalog_cancel_app_restart(Update *u);
bool catalog_finish_app_restart(Update *u);
