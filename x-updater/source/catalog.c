#include "catalog.h"
#include "content_install.h"
#include "cJSON.h"
#include "miniz.h"
#include "version.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#else
#define make_dir(path) mkdir(path, 0777)
#endif
#ifdef __SWITCH__
#include <switch.h>
#endif

#define APP_REPO "hadrianrab/XUpdater"
#define METADATA_LIMIT (512U * 1024U)
#define APP_LIMIT (16U * 1024U * 1024U)
#define FIRMWARE_RELEASES 2U
#define INDICAX_API_PAGE_SIZE 100U
#define APP_STAGE "x-updater-update.nro"
#define APP_STAGE_META "x-updater-update.meta"
#define APP_RESTART_MARKER "x-updater-update.pending"

static const unsigned char built_in_catalog[] = {
#include "catalog_data.inc"
};

static const char *titles[] = {
    "Baixar Atmosphere (IndicaX)", "Baixar firmware",
    "Baixar modificacoes", "Baixar traducoes", "Atualizar X Updater"
};
static const char *config_keys[] = { "indicax=", "firmware=", "modificacoes=", "traducoes=" };
static const char *default_repos[] = {
    "hadrianrab/IndicaX", "THZoria/NX_Firmware", APP_REPO, APP_REPO, APP_REPO
};
static const char *folders[] = { "indicax", "firmware", "modificacoes", "traducoes", "aplicativo" };

const char *catalog_title(Channel channel)
{
    return titles[channel];
}

static bool fail(Update *u, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(u->error, sizeof(u->error), format, args);
    va_end(args);
    return false;
}

static bool has_suffix(const char *text, const char *suffix)
{
    size_t n = strlen(text), k = strlen(suffix);
    return n >= k && !strcmp(text + n - k, suffix);
}

static bool drive_url(const char *url)
{
    static const char prefix[] = "https://drive.usercontent.google.com/download?id=";
    if (!url || strncmp(url, prefix, sizeof(prefix) - 1))
        return false;
    const char *id = url + sizeof(prefix) - 1;
    size_t length = strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
    return length >= 10 && length <= 128 &&
           !strcmp(id + length, "&export=download&confirm=t");
}

static bool safe_name(const char *text, size_t capacity)
{
    size_t length = strlen(text);
    if (!length || length >= capacity || text[0] == '.' ||
        text[length - 1] == '.' || text[length - 1] == ' ' || strstr(text, ".."))
        return false;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p > 127 || (!isalnum(*p) && !strchr(" ._+-", *p)))
            return false;
    }
    return true;
}

static bool semver(const char *tag, unsigned values[3])
{
    if (*tag == 'v')
        ++tag;
    for (unsigned i = 0; i < 3; ++i) {
        unsigned digits = 0, value = 0;
        while (*tag >= '0' && *tag <= '9') {
            if (++digits > 5)
                return false;
            value = value * 10 + (unsigned)(*tag++ - '0');
        }
        if (!digits || (i < 2 && *tag++ != '.'))
            return false;
        values[i] = value;
    }
    return !*tag;
}

static bool version_is_higher(const char *tag, const char *reference)
{
    unsigned incoming[3], installed[3];
    if (!semver(tag, incoming) || !semver(reference, installed))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (incoming[i] != installed[i])
            return incoming[i] > installed[i];
    return false;
}

static bool parse_indicax_version(const char *text, unsigned version[5])
{
    memset(version, 0, 5 * sizeof(*version));
    for (unsigned i = 0; i < 3; ++i) {
        unsigned digits = 0, value = 0;
        while (*text >= '0' && *text <= '9') {
            if (++digits > 5)
                return false;
            value = value * 10 + (unsigned)(*text++ - '0');
        }
        if (!digits || (i < 2 && *text++ != '.'))
            return false;
        version[i] = value;
    }
    if (!*text)
        return true;
    if (*text++ != '.')
        return false;
    unsigned digits = 0;
    while (*text >= '0' && *text <= '9') {
        if (++digits > 5)
            return false;
        version[3] = version[3] * 10 + (unsigned)(*text++ - '0');
    }
    if (!digits)
        return false;
    if (!*text)
        return true;
    if (*text++ != '-')
        return false;
    digits = 0;
    while (*text >= '0' && *text <= '9') {
        if (++digits > 5)
            return false;
        version[4] = version[4] * 10 + (unsigned)(*text++ - '0');
    }
    while (*text == '\r' || *text == '\n')
        ++text;
    return digits && !*text;
}

static bool indicax_version_is_higher(const char *candidate, const char *current)
{
    unsigned left[5], right[5];
    if (!parse_indicax_version(candidate, left) || !parse_indicax_version(current, right))
        return false;
    for (unsigned i = 0; i < 5; ++i)
        if (left[i] != right[i])
            return left[i] > right[i];
    return false;
}

static bool newer(const char *tag)
{
    return version_is_higher(tag, XU_VERSION);
}

static int compare_version(const unsigned left[3], const unsigned right[3])
{
    for (unsigned i = 0; i < 3; ++i) {
        if (left[i] != right[i])
            return left[i] < right[i] ? -1 : 1;
    }
    return 0;
}

static void decode_hos_version(uint64_t encoded, unsigned version[3])
{
    version[0] = (unsigned)((encoded >> 24) & 0xFF);
    version[1] = (unsigned)((encoded >> 16) & 0xFF);
    version[2] = (unsigned)((encoded >> 8) & 0xFF);
}

static bool firmware_atmosphere_check(Update *u, const Asset *asset,
                                      char detail[160])
{
    unsigned requested[3];
    if (!semver(asset->release, requested))
        return fail(u, "A tag do firmware não tem uma versão válida para comparar.");
#ifdef __SWITCH__
    Result rc = splInitialize();
    if (R_FAILED(rc))
        return fail(u, "Atmosphère não foi detectado. Inicie o console pelo Atmosphère e tente novamente.");

    uint64_t ams = 0, supported = 0;
    Result ams_rc = splGetConfig((SplConfigItem)65000, &ams);
    Result support_rc = splGetConfig((SplConfigItem)65011, &supported);
    splExit();
    if (R_FAILED(ams_rc))
        return fail(u, "Não foi possível ler a versão do Atmosphère em execução.");
    if (R_FAILED(support_rc) || !supported)
        return fail(u, "O Atmosphère instalado não informa o limite de firmware compatível. Atualize o Atmosphère antes de baixar este firmware.");

    unsigned ams_version[3] = {
        (unsigned)((ams >> 56) & 0xFF),
        (unsigned)((ams >> 48) & 0xFF),
        (unsigned)((ams >> 40) & 0xFF)
    };
    unsigned supported_version[3];
    decode_hos_version(supported, supported_version);
    if (!supported_version[0])
        return fail(u, "O Atmosphère não retornou um limite de firmware válido. Atualize o Atmosphère antes de continuar.");
    if (compare_version(requested, supported_version) > 0) {
        snprintf(u->error, sizeof(u->error),
                 "Atmosphère %u.%u.%u suporta até o firmware %u.%u.%u. Atualize o pacote IndicaX/Atmosphère antes de instalar este firmware.",
                 ams_version[0], ams_version[1], ams_version[2],
                 supported_version[0], supported_version[1], supported_version[2]);
        return false;
    }
    snprintf(detail, 160, "Atmosphère %u.%u.%u — limite declarada: %u.%u.%u; selecionado: %s",
             ams_version[0], ams_version[1], ams_version[2],
             supported_version[0], supported_version[1], supported_version[2], asset->release);
    return true;
#else
    (void)u;
    snprintf(detail, 160, "Verificação no console necessária para o firmware %s.", asset->release);
    return true;
#endif
}

static bool valid_repo(const char *repo)
{
    const char *slash = strchr(repo, '/');
    if (!slash || slash == repo || strchr(slash + 1, '/') || !slash[1] ||
        strlen(repo) >= sizeof(((Catalog *)0)->repo) || strstr(repo, ".."))
        return false;
    for (const unsigned char *p = (const unsigned char *)repo; *p; ++p)
        if (*p > 127 || (!isalnum(*p) && !strchr("/._-", *p)))
            return false;
    return true;
}

static bool configured_repo(Update *u, Channel channel, char out[100], char curated[100])
{
    strcpy(out, default_repos[channel]);
    if (channel == CAT_MODS || channel == CAT_TRANSLATIONS)
        strcpy(curated, APP_REPO);
    if (channel == CAT_APP)
        return true;
    char path[XU_PATH], line[256];
    snprintf(path, sizeof(path), "%s/repos.ini", u->data);
    FILE *file = fopen(path, "rb");
    if (!file)
        return errno == ENOENT || fail(u, "Nao foi possivel abrir repos.ini.");
    bool ok = true;
    const char curated_key[] = "catalogo=";
    size_t key_length = strlen(config_keys[channel]);
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = 0;
        if ((channel == CAT_MODS || channel == CAT_TRANSLATIONS) &&
            !strncmp(line, curated_key, sizeof(curated_key) - 1)) {
            const char *repo = line + sizeof(curated_key) - 1;
            if (!valid_repo(repo)) {
                ok = false;
                break;
            }
            strcpy(curated, repo);
        } else if (!strncmp(line, config_keys[channel], key_length)) {
            const char *repo = line + key_length;
            if (!valid_repo(repo)) {
                ok = false;
                break;
            }
            strcpy(out, repo);
        } else {
            continue;
        }
    }
    fclose(file);
    if (!ok) {
        /* An old or malformed override must not hide working default catalogs. */
        strcpy(out, default_repos[channel]);
        if (channel == CAT_MODS || channel == CAT_TRANSLATIONS)
            strcpy(curated, APP_REPO);
    }
    return true;
}

static bool valid_digest(const char *digest)
{
    if (!digest || strlen(digest) != 64)
        return false;
    for (const unsigned char *p = (const unsigned char *)digest; *p; ++p) {
        if (!isxdigit(*p))
            return false;
    }
    return true;
}

static bool text_field(const char *value, size_t capacity)
{
    if (!value || !*value || strlen(value) >= capacity)
        return false;
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        if (*p < 32 || *p == 127)
            return false;
    }
    return true;
}

static bool source_url(const char *value, size_t capacity)
{
    return text_field(value, capacity) && !strncmp(value, "https://", 8) &&
           value[8] && !strpbrk(value, " \\");
}

static bool read_curated_asset(Asset *asset, const cJSON *entry, Channel channel)
{
    const char *title = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "title"));
    const char *author = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "author"));
    const char *source = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "source"));
    const char *version = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "version"));
    const char *note = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "note"));
    const char *game = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "game"));
    const char *title_id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "title_id"));
    const char *requirement = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "game_requirement"));
    const char *evidence = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "evidence"));
    if (!text_field(title, sizeof(asset->title)) || !text_field(author, sizeof(asset->author)) ||
        !source_url(source, sizeof(asset->source)) || !version || !safe_name(version, sizeof(asset->release)) ||
        (note && !text_field(note, sizeof(asset->note))))
        return false;

    memset(asset, 0, sizeof(*asset));
    strcpy(asset->title, title);
    strcpy(asset->author, author);
    strcpy(asset->source, source);
    strcpy(asset->release, version);
    if (note)
        strcpy(asset->note, note);
    if (text_field(game, sizeof(asset->game)))
        strcpy(asset->game, game);
    if (title_id) {
        if (strlen(title_id) != 16)
            return false;
        for (unsigned i = 0; i < 16; ++i)
            if (!isxdigit((unsigned char)title_id[i]))
                return false;
        strcpy(asset->title_id, title_id);
    }
    if (text_field(requirement, sizeof(asset->requirement)) && text_field(evidence, sizeof(asset->evidence))) {
        strcpy(asset->requirement, requirement);
        strcpy(asset->evidence, evidence);
    }

    const cJSON *download = cJSON_GetObjectItemCaseSensitive(entry, "download");
    if (!download)
        return true;
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(download, "file"));
    const char *url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(download, "url"));
    const char *digest = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(download, "sha256"));
    double bytes = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(download, "size"));
    bool drive = drive_url(url);
    if (!name || !safe_name(name, sizeof(asset->name)) ||
        !(has_suffix(name, ".zip") ||
          (channel == CAT_MODS && has_suffix(name, ".ips"))) ||
        !source_url(url, sizeof(asset->url)) ||
        !(drive || (!strncmp(url, "https://github.com/", 19) && strstr(url + 19, "/releases/download/")) ||
          (!strncmp(url, "https://raw.githubusercontent.com/", 34) && has_suffix(url, ".ips"))) ||
        !valid_digest(digest) || !(bytes >= 1 && bytes <= DOWNLOAD_LIMIT) || (unsigned)bytes != bytes)
        return false;

    strcpy(asset->name, name);
    strcpy(asset->url, url);
    strcpy(asset->sha256, digest);
    asset->size = (unsigned)bytes;
    return true;
}

bool catalog_parse_curated(Catalog *list, Channel channel, unsigned page, const char *json)
{
    list->count = 0;
    list->next_page = false;
    list->curated = false;
    if (page != 1 || (channel != CAT_MODS && channel != CAT_TRANSLATIONS))
        return false;
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(root, "schema");
    const cJSON *entries = cJSON_GetObjectItemCaseSensitive(root, folders[channel]);
    bool valid = cJSON_GetNumberValue(schema) == 1 && cJSON_IsArray(entries);
    if (valid) {
        const cJSON *entry;
        cJSON_ArrayForEach(entry, entries) {
            Asset asset;
            if (!read_curated_asset(&asset, entry, channel))
                continue;
            if (list->count == CATALOG_CAPACITY)
                break;
            list->assets[list->count++] = asset;
        }
        list->page = page;
        list->curated = true;
    }
    cJSON_Delete(root);
    return valid;
}

static bool matching_asset(Channel channel, const char *tag, const char *file)
{
    if (channel == CAT_APP)
        return !strcmp(file, "x-updater.nro") && newer(tag);
    if (!has_suffix(file, ".zip"))
        return false;
    switch (channel) {
        case CAT_INDICAX: return !strncmp(file, "IndicaX-", 8);
        case CAT_FIRMWARE: {
            unsigned version[3];
            return semver(tag, version);
        }
        case CAT_MODS: return !strncmp(file, "mod-", 4);
        case CAT_TRANSLATIONS: return !strncmp(file, "traducao-", 9);
        default: return false;
    }
}

static void add_release(Catalog *list, Channel channel, const char *prefix, const cJSON *release)
{
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(release, "draft")) ||
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(release, "prerelease")))
        return;
    const char *tag = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(release, "tag_name"));
    if (!tag || !safe_name(tag, sizeof(list->assets[0].release)))
        return;
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(release, "assets"), *item;
    cJSON_ArrayForEach(item, files) {
        if (list->count == CATALOG_CAPACITY)
            return;
        Asset *asset = &list->assets[list->count];
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "name"));
        const char *url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "browser_download_url"));
        const char *digest = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "digest"));
        double bytes = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(item, "size"));
        if (!name || !safe_name(name, sizeof(asset->name)) || !matching_asset(channel, tag, name) ||
            !url || strlen(url) >= sizeof(asset->url) || strncmp(url, prefix, strlen(prefix)) ||
            !digest || strncmp(digest, "sha256:", 7) || strlen(digest + 7) != 64 ||
            !(bytes >= 1 && bytes <= (channel == CAT_APP ? APP_LIMIT : DOWNLOAD_LIMIT)) ||
            (unsigned)bytes != bytes)
            continue;
        if (!valid_digest(digest + 7))
            continue;
        memset(asset, 0, sizeof(*asset));
        strcpy(asset->name, name);
        if (channel == CAT_INDICAX) {
            size_t name_length = strlen(name);
            size_t package_version_length = name_length - strlen("IndicaX-") - strlen(".zip");
            if (package_version_length == 0 || package_version_length >= sizeof(asset->release))
                continue;
            memcpy(asset->release, name + strlen("IndicaX-"), package_version_length);
            asset->release[package_version_length] = 0;
            unsigned version[5];
            if (!parse_indicax_version(asset->release, version))
                continue;
        } else {
            strcpy(asset->release, *tag == 'v' &&
                   (channel == CAT_APP || channel == CAT_FIRMWARE) ? tag + 1 : tag);
        }
        strcpy(asset->sha256, digest + 7);
        strcpy(asset->url, url);
        asset->size = (unsigned)bytes;
        ++list->count;
    }
}

bool catalog_parse(Catalog *list, Channel channel, const char *repo, const char *json)
{
    if (!valid_repo(repo) || (channel == CAT_APP && strcmp(repo, APP_REPO)))
        return false;
    char prefix[180];
    snprintf(prefix, sizeof(prefix), "https://github.com/%s/releases/download/", repo);
    list->count = 0;
    list->next_page = false;
    list->curated = false;
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    if (!root)
        return false;
    bool paged = channel == CAT_INDICAX || channel == CAT_FIRMWARE;
    bool release_list = paged || channel == CAT_APP;
    bool valid = release_list ? cJSON_IsArray(root) : cJSON_IsObject(root);
    if (valid && release_list) {
        const cJSON *release;
        unsigned release_limit = channel == CAT_FIRMWARE ? FIRMWARE_RELEASES : CATALOG_CAPACITY;
        unsigned matched_releases = 0;
        cJSON_ArrayForEach(release, root) {
            unsigned before = list->count;
            add_release(list, channel, prefix, release);
            if (list->count > before && ++matched_releases >= release_limit)
                break;
        }
        /* These channels intentionally show only the newest releases. */
        list->next_page = false;
    } else if (valid) {
        add_release(list, channel, prefix, root);
    }
    if (channel == CAT_APP && list->count > 1) {
        unsigned best = 0;
        for (unsigned i = 1; i < list->count; ++i)
            if (version_is_higher(list->assets[i].release, list->assets[best].release))
                best = i;
        list->assets[0] = list->assets[best];
        list->count = 1;
    }
    if (channel == CAT_INDICAX && list->count > 1) {
        unsigned best = 0;
        for (unsigned i = 1; i < list->count; ++i)
            if (indicax_version_is_higher(list->assets[i].release, list->assets[best].release))
                best = i;
        list->assets[0] = list->assets[best];
        list->count = 1;
    }
    cJSON_Delete(root);
    return valid;
}

static char *read_catalog_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    struct stat info;
    if (fstat(fileno(file), &info) || info.st_size <= 0 || info.st_size > METADATA_LIMIT) {
        fclose(file);
        return NULL;
    }
    size_t expected = (size_t)info.st_size;
    char *json = malloc(expected + 1);
    if (json) {
        size_t length = fread(json, 1, expected, file);
        if (length != expected || fgetc(file) != EOF || ferror(file) || memchr(json, 0, length)) {
            free(json);
            json = NULL;
        } else {
            json[length] = 0;
        }
    }
    fclose(file);
    return json;
}

static char cached_curated_repo[100];

void catalog_refresh_curated(void)
{
    cached_curated_repo[0] = 0;
}

bool catalog_load(Update *u, Catalog *list, Channel channel, unsigned page)
{
    list->count = 0;
    list->page = page;
    list->next_page = false;
    list->curated = false;
    char curated[100] = {0};
    if (!configured_repo(u, channel, list->repo, curated))
        return false;
    char url[240], tail[80], path[XU_PATH];
    if ((channel == CAT_MODS || channel == CAT_TRANSLATIONS) && !strcmp(list->repo, APP_REPO)) {
        if (*curated) {
            snprintf(url, sizeof(url), "https://raw.githubusercontent.com/%s/main/catalogo.json", curated);
            snprintf(path, sizeof(path), "%s/catalogo-remoto.tmp", u->data);
            if (!strcmp(cached_curated_repo, curated) ||
                https_download(url, path, METADATA_LIMIT, NULL, u->error, sizeof(u->error), NULL)) {
                char *json = read_catalog_file(path);
                bool ok = json && catalog_parse_curated(list, channel, page, json);
                free(json);
                if (ok) {
                    strcpy(cached_curated_repo, curated);
                    strcpy(list->repo, curated);
                    return true;
                }
                catalog_refresh_curated();
                remove(path);
            }
        }
        snprintf(path, sizeof(path), "%s/catalogo.json", u->data);
        char *json = read_catalog_file(path);
        bool local = json && catalog_parse_curated(list, channel, page, json);
        free(json);
        u->error[0] = 0;
        if (local) {
            strcpy(list->repo, "Catálogo do microSD");
            return true;
        }
        strcpy(list->repo, "Catálogo X Updater");
        json = malloc(BUILT_IN_CATALOG_SIZE + 1);
        if (!json)
            return fail(u, "Memoria insuficiente para abrir o catalogo.");
        mz_ulong length = BUILT_IN_CATALOG_SIZE;
        bool ok = mz_uncompress((unsigned char *)json, &length, built_in_catalog,
                                sizeof(built_in_catalog)) == MZ_OK && length == BUILT_IN_CATALOG_SIZE;
        if (ok) {
            json[length] = 0;
            ok = catalog_parse_curated(list, channel, page, json);
        }
        free(json);
        return ok || fail(u, "Falha ao abrir o catalogo do aplicativo.");
    }
    if (channel == CAT_INDICAX || channel == CAT_FIRMWARE || channel == CAT_APP) {
        unsigned per_page = channel == CAT_INDICAX ? INDICAX_API_PAGE_SIZE :
                            channel == CAT_FIRMWARE ? FIRMWARE_RELEASES : CATALOG_PAGE_SIZE;
        snprintf(tail, sizeof(tail), "?per_page=%u&page=%u", per_page, page);
    } else {
        strcpy(tail, channel == CAT_MODS ? "/tags/modificacoes" : "/tags/traducoes");
    }
    snprintf(path, sizeof(path), "%s/catalogo.tmp", u->data);
    const char *configured = list->repo;
    const char *fallback = default_repos[channel];
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        const char *repo = attempt == 0 ? configured : fallback;
        if (attempt && (page != 1 || !strcmp(configured, fallback)))
            break;
        snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases%s", repo, tail);
        long status = 0;
        u->error[0] = 0;
        if (!https_download(url, path, METADATA_LIMIT, &status, u->error, sizeof(u->error), NULL)) {
            remove(path);
            if (attempt == 0 && page == 1 && strcmp(configured, fallback))
                continue;
            if (status == 404 && channel != CAT_APP)
                return fail(u, "Este canal nao tem uma release publica nas fontes configurada e padrao.");
            return false;
        }
        char *json = read_catalog_file(path);
        bool ok = json && catalog_parse(list, channel, repo, json);
        free(json);
        remove(path);
        if (ok && (list->count || channel == CAT_APP)) {
            strcpy(list->repo, repo);
            return true;
        }
        if (attempt == 0 && page == 1 && strcmp(configured, fallback))
            continue;
        if (!ok)
            return fail(u, "Catalogo do GitHub invalido ou inacessivel.");
        if (channel == CAT_APP)
            return true;
        return fail(u, "Nenhum arquivo compatível foi encontrado na fonte configurada nem na padrao.");
    }
    return fail(u, "Nao foi possivel consultar as fontes padrao do catalogo.");
}

static bool make_directory(const char *path)
{
    if (!make_dir(path))
        return true;
    struct stat info;
    return !stat(path, &info) && S_ISDIR(info.st_mode);
}

static bool regular_file_size(const char *path, unsigned expected)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode) && info.st_size >= 0 &&
           (uint64_t)info.st_size == expected;
}

static unsigned read32(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

static bool valid_app(const char *path, const Asset *asset)
{
    if (asset->size < 0x4000)
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    unsigned char header[28], assets[64], name[512], version[16];
    bool ok = fread(header, 1, sizeof(header), file) == sizeof(header) &&
              !memcmp(header + 16, "NRO0", 4);
    unsigned body = ok ? read32(header + 24) : 0;
    ok = ok && body >= 0x80 && body <= asset->size - sizeof(assets) &&
         !fseek(file, (long)body, SEEK_SET) &&
         fread(assets, 1, sizeof(assets), file) == sizeof(assets) &&
         !memcmp(assets, "ASET", 4);
    unsigned nacp = ok ? read32(assets + 24) : 0;
    ok = ok && read32(assets + 28) == 0 && read32(assets + 32) >= 0x4000 &&
         read32(assets + 36) == 0 && nacp >= sizeof(assets) && nacp <= asset->size - body &&
         asset->size - body - nacp >= 0x4000 &&
         !fseek(file, (long)(body + nacp), SEEK_SET) &&
         fread(name, 1, sizeof(name), file) == sizeof(name) &&
         !memcmp(name, "X Updater", sizeof("X Updater")) &&
         !fseek(file, (long)(body + nacp + 0x3060), SEEK_SET) &&
         fread(version, 1, sizeof(version), file) == sizeof(version) &&
         memchr(version, 0, sizeof(version)) && !strcmp((const char *)version, asset->release);
    fclose(file);
    return ok;
}

static bool app_path(char out[XU_PATH], const Update *u, const char *name)
{
    size_t base = strlen(u->data), leaf = strlen(name);
    if (base + 1 + leaf >= XU_PATH) return false;
    memcpy(out, u->data, base);
    out[base] = '/';
    memcpy(out + base + 1, name, leaf + 1);
    return true;
}

static bool install_app(Update *u, const char *temporary, const Asset *asset)
{
    if (!newer(asset->release) || !valid_app(temporary, asset))
        return fail(u, "O NRO da release nao corresponde ao X Updater e a versao anunciada.");
    char staged[XU_PATH], metadata[XU_PATH], pending[XU_PATH];
    if (!app_path(staged, u, APP_STAGE) || !app_path(metadata, u, APP_STAGE_META) ||
        !app_path(pending, u, APP_RESTART_MARKER))
        return fail(u, "Caminho da atualizacao do X Updater muito longo.");
    if ((remove(staged) && errno != ENOENT) ||
        (remove(metadata) && errno != ENOENT) ||
        (remove(pending) && errno != ENOENT))
        return fail(u, "Nao foi possivel limpar uma atualizacao temporaria antiga.");
    if (!update_move_file(temporary, staged, NULL, APP_STAGE))
        return fail(u, "Nao foi possivel preparar o novo NRO sem tocar na versao em uso (erro %d).", errno);
    if (!update_sha256_matches(staged, asset->sha256, asset->size, NULL)) {
        remove(staged);
        return fail(u, "A copia temporaria do novo NRO nao passou na verificacao SHA-256.");
    }
    FILE *meta = fopen(metadata, "wb");
    bool saved = meta && fprintf(meta, "%s\n%s\n", asset->release, asset->sha256) > 0;
    if (meta && fclose(meta)) saved = false;
    if (!saved) {
        remove(staged);
        remove(metadata);
        return fail(u, "Nao foi possivel guardar a versao validada do novo NRO.");
    }
#ifdef __SWITCH__
    fsdevCommitDevice("sdmc");
#endif
    return true;
}

static bool staged_app_asset(Update *u, Asset *asset, char staged[XU_PATH], bool current_build)
{
    char metadata[XU_PATH];
    if (!app_path(staged, u, APP_STAGE) || !app_path(metadata, u, APP_STAGE_META))
        return fail(u, "Caminho da atualizacao temporaria muito longo.");
    FILE *meta = fopen(metadata, "rb");
    if (!meta)
        return fail(u, "A nova versao temporaria do X Updater nao foi encontrada.");
    char release[sizeof asset->release], digest[sizeof asset->sha256];
    bool read = fgets(release, sizeof release, meta) && fgets(digest, sizeof digest, meta);
    fclose(meta);
    if (!read)
        return fail(u, "O registro da atualizacao temporaria esta incompleto.");
    release[strcspn(release, "\r\n")] = 0;
    digest[strcspn(digest, "\r\n")] = 0;
    if ((current_build ? strcmp(release, XU_VERSION) != 0 : !newer(release)) ||
        !valid_digest(digest))
        return fail(u, "A versao temporaria nao corresponde a uma release valida.");
    struct stat info;
    if (stat(staged, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        (uint64_t)info.st_size > APP_LIMIT)
        return fail(u, "O NRO temporario esta ausente ou tem tamanho invalido.");
    memset(asset, 0, sizeof *asset);
    strcpy(asset->release, release);
    strcpy(asset->sha256, digest);
    asset->size = (unsigned)info.st_size;
    if (!valid_app(staged, asset) || !update_sha256_matches(staged, digest, asset->size, NULL))
        return fail(u, "A nova versao temporaria falhou na verificacao do NRO ou SHA-256.");
    return true;
}

bool catalog_prepare_app_restart(Update *u)
{
    u->error[0] = 0;
    Asset asset;
    char staged[XU_PATH], pending[XU_PATH];
    if (!staged_app_asset(u, &asset, staged, false) ||
        !app_path(pending, u, APP_RESTART_MARKER))
        return false;
    FILE *marker = fopen(pending, "wb");
    bool ok = marker && fprintf(marker, "%s\n", asset.release) > 0;
    if (marker && fclose(marker)) ok = false;
    if (!ok) {
        remove(pending);
        return fail(u, "Nao foi possivel registrar a troca segura do X Updater.");
    }
#ifdef __SWITCH__
    fsdevCommitDevice("sdmc");
#endif
    return true;
}

void catalog_cancel_app_restart(Update *u)
{
    char pending[XU_PATH];
    if (app_path(pending, u, APP_RESTART_MARKER))
        remove(pending);
}

bool catalog_finish_app_restart(Update *u)
{
    char pending[XU_PATH], staged[XU_PATH], backup[XU_PATH], live[XU_PATH];
    char backup_tmp[XU_PATH], install_tmp[XU_PATH];
    if (!app_path(pending, u, APP_RESTART_MARKER) || !app_path(staged, u, APP_STAGE) ||
        !app_path(backup, u, "x-updater.nro.bak") || !app_path(live, u, "x-updater.nro") ||
        !app_path(backup_tmp, u, "x-updater.nro.bak.part") ||
        !app_path(install_tmp, u, "x-updater.nro.install.part"))
        return fail(u, "Caminho da instalacao do X Updater muito longo.");
    FILE *marker = fopen(pending, "rb");
    if (!marker) {
        remove(staged);
        char metadata[XU_PATH];
        if (app_path(metadata, u, APP_STAGE_META)) remove(metadata);
        return true;
    }
    char target[sizeof(((Asset *)0)->release)];
    bool read = fgets(target, sizeof target, marker) != NULL;
    fclose(marker);
    if (!read) {
        remove(pending);
        return fail(u, "O registro da troca do X Updater esta incompleto.");
    }
    target[strcspn(target, "\r\n")] = 0;
    if (strcmp(target, XU_VERSION)) {
        remove(pending);
        return true;
    }
    u->error[0] = 0;
    Asset asset;
    char checked_stage[XU_PATH];
    if (!staged_app_asset(u, &asset, checked_stage, true)) return false;
    struct stat old;
    int old_status = stat(live, &old);
    bool had_old = old_status == 0;
    if (!had_old && errno != ENOENT)
        return fail(u, "Nao foi possivel verificar o NRO anterior (erro %d).", errno);
    if (had_old) {
        if (!S_ISREG(old.st_mode) ||
            !update_copy_file(live, backup_tmp, NULL, "x-updater.nro") ||
            (remove(backup) != 0 && errno != ENOENT) ||
            !update_move_file(backup_tmp, backup, NULL, "x-updater.nro")) {
            remove(backup_tmp);
            return fail(u, "O X Updater novo esta ativo, mas nao foi possivel validar a copia de seguranca do anterior (erro %d).", errno);
        }
    }
    if (!update_copy_file(staged, install_tmp, NULL, "x-updater.nro-update") ||
        !update_sha256_matches(install_tmp, asset.sha256, asset.size, NULL)) {
        remove(install_tmp);
        return fail(u, "A copia temporaria da nova versao falhou na verificacao; o NRO anterior foi preservado.");
    }
    if ((remove(live) != 0 && errno != ENOENT) ||
        !update_move_file(install_tmp, live, NULL, "x-updater.nro-update")) {
        int install_error = errno;
        remove(install_tmp);
        if (had_old && !update_copy_file(backup, live, NULL, "x-updater.nro.bak"))
            return fail(u, "A copia da nova versao falhou (erro %d) e a restauracao tambem falhou (erro %d); o backup foi preservado.", install_error, errno);
        return fail(u, "A versao nova continua ativa pelo arquivo temporario; o NRO principal anterior foi preservado (erro %d).", install_error);
    }
    if (!update_sha256_matches(live, asset.sha256, asset.size, NULL)) {
        if (had_old && !update_copy_file(backup, live, NULL, "x-updater.nro.bak"))
            return fail(u, "O NRO copiado nao passou no SHA-256 e a restauracao falhou (erro %d); o backup foi preservado.", errno);
        if (!had_old) remove(live);
        return fail(u, "O NRO copiado nao passou no SHA-256; a versao anterior foi restaurada.");
    }
    remove(backup_tmp);
    remove(pending);
    char metadata[XU_PATH];
    if (app_path(metadata, u, APP_STAGE_META))
        remove(metadata);
    remove(staged);
#ifdef __SWITCH__
    fsdevCommitDevice("sdmc");
#endif
    return true;
}

bool catalog_download(Update *u, Channel channel, const Asset *asset, char result[XU_PATH],
                      DownloadProgress download_progress,
                      OperationProgress prepare_progress)
{
    u->error[0] = 0;
    if (!asset->size || !valid_digest(asset->sha256))
        return fail(u, "O item nao tem download verificado.");
    if (channel == CAT_FIRMWARE) {
        char compatibility[160];
        if (!firmware_atmosphere_check(u, asset, compatibility))
            return false;
        if (prepare_progress)
            prepare_progress("Conferindo compatibilidade Atmosphère", compatibility, 1, 1);
        if (update_firmware_cached(u, asset->release, result)) {
            if (prepare_progress)
                prepare_progress("Firmware já preparado", result, 1, 1);
            return true;
        }
        if (u->error[0])
            return false;
    }
    char directory[XU_PATH], temporary[XU_PATH];
    if (channel == CAT_APP) {
        snprintf(temporary, sizeof(temporary), "%s/x-updater.nro.part", u->data);
    } else {
        snprintf(directory, sizeof(directory), "%s/downloads", u->data);
        if (!make_directory(directory))
            return fail(u, "Nao foi possivel criar a pasta de downloads.");
        snprintf(directory, sizeof(directory), "%s/downloads/%s", u->data, folders[channel]);
        if (!make_directory(directory))
            return fail(u, "Nao foi possivel criar a pasta do canal.");
        snprintf(directory, sizeof(directory), "%s/downloads/%s/%s", u->data, folders[channel], asset->release);
        if (!make_directory(directory))
            return fail(u, "Nao foi possivel criar a pasta da release.");
        snprintf(result, XU_PATH, "%s/%s", directory, asset->name);
        int n = snprintf(temporary, sizeof(temporary), "%s/%s.part", directory, asset->name);
        if (n < 0 || n >= (int)sizeof(temporary))
            return fail(u, "Caminho temporario muito longo.");
        if (channel != CAT_FIRMWARE && regular_file_size(result, asset->size) &&
            update_sha256_matches(result, asset->sha256, asset->size, prepare_progress)) {
            if (channel == CAT_INDICAX) {
                strcpy(u->package, result);
                strcpy(u->expected_hash, asset->sha256);
                if (!update_inspect(u, prepare_progress))
                    return false;
                if (strcmp(u->version, asset->release)) {
                    snprintf(u->error, sizeof(u->error),
                             "Versao interna do ZIP (%s) difere da versao do arquivo (%s).",
                             u->version, asset->release);
                    return false;
                }
            }
            if (prepare_progress)
                prepare_progress("Download verificado no microSD", asset->name, asset->size, asset->size);
            if (channel == CAT_MODS || channel == CAT_TRANSLATIONS) {
                if (prepare_progress)
                    prepare_progress("Instalando no Atmosphère", asset->title, 0, 1);
                if (!content_install(u, channel, asset, result, prepare_progress)) {
                    if (!u->error[0])
                        snprintf(u->error, sizeof(u->error), "O arquivo foi validado, mas não pôde ser instalado com segurança.");
                    return false;
                }
            }
            return true;
        }
        if (channel == CAT_INDICAX && regular_file_size(u->package, asset->size) &&
            update_sha256_matches(u->package, asset->sha256, asset->size, prepare_progress)) {
            strcpy(u->expected_hash, asset->sha256);
            if (!update_inspect(u, prepare_progress))
                return false;
            if (strcmp(u->version, asset->release)) {
                snprintf(u->error, sizeof(u->error),
                         "Versao interna do ZIP (%s) difere da versao do arquivo (%s).",
                         u->version, asset->release);
                return false;
            }
            if (prepare_progress)
                prepare_progress("Pacote verificado no microSD", asset->name, asset->size, asset->size);
            return true;
        }
        if (channel != CAT_FIRMWARE)
            remove(result);
    }
    if (channel == CAT_FIRMWARE) {
        struct stat partial = {0};
        uint64_t downloaded = !stat(temporary, &partial) && partial.st_size > 0 ?
                              (uint64_t)partial.st_size : 0;
        if (downloaded > asset->size)
            downloaded = 0;
        uint64_t free_bytes = 0;
        if (!update_free_space(&free_bytes))
            return fail(u, "Nao foi possivel consultar o espaco livre no microSD.");
        uint64_t required = (uint64_t)asset->size * 2 + 16U * 1024U * 1024U - downloaded;
        if (free_bytes < required) {
            snprintf(u->error, sizeof(u->error),
                     "Espaco insuficiente: precisa de ~%llu MiB; livres: %llu MiB.",
                     (unsigned long long)((required + 1048575) / 1048576),
                     (unsigned long long)(free_bytes / 1048576));
            return false;
        }
    }
    if (!https_download(asset->url, temporary, asset->size, NULL, u->error,
                        sizeof(u->error), download_progress))
        return false;
    if (channel == CAT_INDICAX) {
        strcpy(u->package, temporary);
        strcpy(u->expected_hash, asset->sha256);
        if (!update_inspect(u, prepare_progress)) {
            remove(temporary);
            return false;
        }
        if (strcmp(u->version, asset->release)) {
            remove(temporary);
            snprintf(u->error, sizeof(u->error),
                     "Versao interna do ZIP (%s) difere da versao do arquivo (%s).",
                     u->version, asset->release);
            return false;
        }
        if ((remove(result) && errno != ENOENT) || rename(temporary, result)) {
            remove(temporary);
            return fail(u, "Nao foi possivel salvar o pacote IndicaX.");
        }
        strcpy(u->package, result);
        return true;
    }
    if (prepare_progress)
        prepare_progress("Verificando SHA-256", asset->name, 0, asset->size);
    if (!update_sha256_matches(temporary, asset->sha256, asset->size, prepare_progress)) {
        remove(temporary);
        return fail(u, "SHA-256 diferente do informado no catalogo.");
    }
    if (channel == CAT_APP) {
        if (prepare_progress)
            prepare_progress("Validando atualizacao", asset->name, 1, 1);
        bool ok = install_app(u, temporary, asset);
        if (!ok)
            remove(temporary);
        return ok;
    }
    if (channel == CAT_FIRMWARE) {
        bool ok = update_prepare_firmware(u, temporary, asset->release, result, prepare_progress);
        remove(temporary);
        return ok;
    }
    if (prepare_progress)
        prepare_progress("Salvando arquivo", asset->name, 1, 1);
    if ((remove(result) && errno != ENOENT) || rename(temporary, result)) {
        remove(temporary);
        return fail(u, "Nao foi possivel salvar o arquivo baixado.");
    }
    if (channel == CAT_MODS || channel == CAT_TRANSLATIONS) {
        if (prepare_progress)
            prepare_progress("Instalando no Atmosphère", asset->title, 0, 1);
        if (!content_install(u, channel, asset, result, prepare_progress)) {
            if (!u->error[0])
                snprintf(u->error, sizeof(u->error), "O arquivo foi validado, mas não pôde ser instalado com segurança.");
            return false;
        }
    }
    return true;
}
