#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DOWNLOAD_LIMIT (1024U * 1024U * 1024U)
typedef void (*DownloadProgress)(uint64_t downloaded, uint64_t total, uint64_t bytes_per_second);

bool https_download(const char *url, const char *path, size_t limit, long *status,
                    char *error, size_t error_size, DownloadProgress progress);
