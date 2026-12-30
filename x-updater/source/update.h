#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "download.h"

typedef void (*OperationProgress)(const char *phase, const char *item,
                                  uint64_t step, uint64_t total);

#define XU_PATH 512

enum { CLEAN_ORPHANS, CLEAN_MODULES, CLEAN_TINFOIL, CLEAN_XFOIL, CLEAN_COUNT };

typedef struct {
    bool enabled;
    uint32_t paths_crc;
    unsigned count;
    uint64_t bytes;
} CleanupGroup;

typedef enum {
    TF_NONE, TF_KEEP, TF_ADD, TF_REPLACE_APPLET, TF_REPLACE_INSTALLER, TF_CURRENT
} TinfoilAction;

typedef struct {
    CleanupGroup cleanup[CLEAN_COUNT];
    bool cleanup_reviewed, inventory_valid, seed_titles, can_restore;
    char root[XU_PATH];
    char data[XU_PATH];
    char package[XU_PATH];
    char hash_file[XU_PATH];
    char expected_hash[65], verified_hash[65];
    char error[160];
    char firmware_folder[80];
    char installed[32];
    char version[32];
    uint64_t bytes;
    unsigned files;
    unsigned unchanged;
    unsigned preserved;
    TinfoilAction tinfoil;
} Update;

bool update_open(Update *update, const char *root);
void update_note_partial(const char *path, bool interrupted);
void update_cleanup_stale_partials(Update *update);
bool update_pending(const Update *update);
bool update_inspect(Update *update, OperationProgress progress);
bool download_package(Update *update, DownloadProgress progress);
bool update_install(Update *update, OperationProgress progress);
bool update_recover(Update *update, OperationProgress progress);
bool update_finish_preboot(Update *update, OperationProgress progress);
bool update_cancel_preboot(Update *update);
bool update_cancel_firmware_pending(Update *update);
bool update_sha256_matches(const char *path, const char *expected, uint64_t limit,
                           OperationProgress progress);
bool update_free_space(uint64_t *bytes);
bool update_copy_file(const char *source, const char *destination,
                      OperationProgress progress, const char *item);
bool update_move_file(const char *source, const char *destination,
                      OperationProgress progress, const char *item);
bool update_prepare_firmware(Update *update, const char *archive, const char *version,
                             const char *archive_sha, char result[XU_PATH], OperationProgress progress);
bool update_firmware_cached(Update *update, const char *version, const char *archive_sha,
                            char result[XU_PATH], OperationProgress progress);
bool update_mark_firmware_pending(Update *update, const char *target);
void update_cleanup_completed_firmware(Update *update, OperationProgress progress);
