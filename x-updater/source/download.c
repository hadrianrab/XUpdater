#include "update.h"
#include "download.h"
#include "version.h"
#include <ctype.h>
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

typedef struct {
    FILE *file;
    size_t bytes;
    size_t offset;
    size_t limit;
    uint64_t last_sample_bytes;
    uint64_t speed;
    u64 last_sample_tick;
    u64 last_report_tick;
    DownloadProgress progress;
} Download;

static size_t write_data(char *data, size_t size, size_t count, void *context)
{
    Download *download = context;
    if (!size || download->bytes > download->limit ||
        count > (download->limit - download->bytes) / size)
        return 0;
    size_t bytes = fwrite(data, 1, size * count, download->file);
    download->bytes += bytes;
    return bytes;
}

static int report_progress(void *context, curl_off_t total, curl_off_t now,
                           curl_off_t upload_total, curl_off_t upload_now)
{
    (void)upload_total;
    (void)upload_now;
    Download *download = context;
    uint64_t remaining_limit = download->limit - download->offset;
    if (total < 0 || now < 0 || (uint64_t)now > remaining_limit ||
        ((uint64_t)total > remaining_limit &&
         (!download->offset || (uint64_t)total > download->limit)))
        return 1;
    uint64_t current = download->offset + (uint64_t)now;
    uint64_t full_total = 0;
    if (total > 0) {
        uint64_t expected = (uint64_t)total;
        /* libcurl may report either this resumed range or the complete entity. */
        full_total = download->offset && expected > download->limit - download->offset ?
                     expected : download->offset + expected;
        if (full_total > download->limit || current > full_total)
            return 1;
    }

    u64 tick = armGetSystemTick();
    uint64_t elapsed_ns = armTicksToNs(tick - download->last_sample_tick);
    if (elapsed_ns >= 500000000ULL) {
        uint64_t delta = current >= download->last_sample_bytes ?
                         current - download->last_sample_bytes : 0;
        uint64_t instant = delta * 1000000000ULL / elapsed_ns;
        download->speed = download->speed ? (download->speed * 3 + instant) / 4 : instant;
        download->last_sample_bytes = current;
        download->last_sample_tick = tick;
    }

    uint64_t report_elapsed = armTicksToNs(tick - download->last_report_tick);
    if (download->progress && (!download->last_report_tick || report_elapsed >= 500000000ULL ||
                                current == full_total)) {
        download->progress(current, full_total, download->speed);
        download->last_report_tick = tick;
    }
    return 0;
}

static bool read_line(FILE *file, char *line, size_t capacity)
{
    if (!fgets(line, (int)capacity, file))
        return false;
    size_t length = strcspn(line, "\r\n");
    if (!line[length] && !feof(file))
        return false;
    line[length] = 0;
    return length > 0;
}

bool https_download(const char *url, const char *path, size_t limit, long *status,
                    char *error, size_t error_size, DownloadProgress progress)
{
    if (status)
        *status = 0;
    if (strncmp(url, "https://", 8) || !limit || limit > DOWNLOAD_LIMIT) {
        snprintf(error, error_size, "Fonte HTTPS ou limite de download invalido.");
        return false;
    }
    if (R_FAILED(socketInitializeDefault())) {
        snprintf(error, error_size, "Nao foi possivel iniciar a rede do Switch.");
        return false;
    }
    CURLcode result = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (result != CURLE_OK) {
        socketExit();
        snprintf(error, error_size, "Nao foi possivel iniciar o cliente HTTPS.");
        return false;
    }
    CURL *curl = curl_easy_init();
    long response_code = 0;
    struct stat existing = {0};
    size_t offset = 0;
    if (progress && !stat(path, &existing) && existing.st_size > 0) {
        if ((uint64_t)existing.st_size == limit) {
            if (curl)
                curl_easy_cleanup(curl);
            curl_global_cleanup();
            socketExit();
            return true; /* The caller still verifies the expected SHA-256. */
        }
        if ((uint64_t)existing.st_size < limit)
            offset = (size_t)existing.st_size;
    }
    FILE *file = curl ? fopen(path, offset ? "ab" : "wb") : NULL;
    if (file) {
        u64 start_tick = armGetSystemTick();
        Download download = { .file = file, .bytes = offset, .offset = offset,
                              .limit = limit, .progress = progress,
                              .last_sample_bytes = offset,
                              .last_sample_tick = start_tick };
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
        curl_easy_setopt(curl, CURLOPT_CAINFO, "romfs:/cacert.pem");
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, limit <= 524288U ? 4L : 20L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, limit <= 524288U ? 8L : 600L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
        curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 131072L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "X-Updater/" XU_VERSION);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_data);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &download);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, report_progress);
        if (offset)
            curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)offset);
        result = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
        if (status)
            *status = response_code;
        if (fclose(file) && result == CURLE_OK)
            result = CURLE_WRITE_ERROR;
    } else {
        result = CURLE_WRITE_ERROR;
    }
    if (curl)
        curl_easy_cleanup(curl);
    curl_global_cleanup();
    socketExit();
    if (offset && (result == CURLE_RANGE_ERROR || response_code == 200 || response_code == 416)) {
        if (remove(path) != 0) {
            snprintf(error, error_size, "Não foi possível reiniciar o download parcial. Verifique o microSD.");
            return false;
        }
        return https_download(url, path, limit, status, error, error_size, progress);
    }
    if (result != CURLE_OK) {
        struct stat partial = {0};
        if (!progress || stat(path, &partial) || partial.st_size <= 0)
            remove(path);
        snprintf(error, error_size, "Falha no download HTTPS: %s.", curl_easy_strerror(result));
        return false;
    }
    return true;
}

bool download_package(Update *update, DownloadProgress progress)
{
    char config[XU_PATH], temporary[XU_PATH], url[1500], hash[80];
    int c = snprintf(config, sizeof(config), "%s/fonte.txt", update->data);
    int t = snprintf(temporary, sizeof(temporary), "%s/remoto.zip", update->data);
    if (c < 0 || c >= (int)sizeof(config) || t < 0 || t >= (int)sizeof(temporary)) {
        snprintf(update->error, sizeof(update->error), "Caminho de download muito longo.");
        return false;
    }
    FILE *file = fopen(config, "rb");
    bool valid = file && read_line(file, url, sizeof(url)) && read_line(file, hash, sizeof(hash));
    if (file)
        fclose(file);
    if (!valid || strncmp(url, "https://", 8) || strlen(hash) != 64) {
        snprintf(update->error, sizeof(update->error), "Use fonte.txt com URL HTTPS e SHA-256, uma linha cada.");
        return false;
    }
    for (int i = 0; i < 64; ++i) {
        if (!isxdigit((unsigned char)hash[i])) {
            snprintf(update->error, sizeof(update->error), "SHA-256 invalido em fonte.txt.");
            return false;
        }
    }
    if (!https_download(url, temporary, DOWNLOAD_LIMIT, NULL, update->error,
                        sizeof(update->error), progress))
        return false;
    strcpy(update->package, temporary);
    strcpy(update->expected_hash, hash);
    return true;
}
