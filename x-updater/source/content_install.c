#include "content_install.h"
#include "miniz.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#define make_rmdir(path) _rmdir(path)
#else
#include <unistd.h>
#define make_dir(path) mkdir(path, 0777)
#define make_rmdir(path) rmdir(path)
#endif
#ifdef __SWITCH__
#include <switch.h>
#endif

#define INSTALL_MAX_FILES 8192U
#define INSTALL_MAX_BYTES (2ULL * 1024ULL * 1024ULL * 1024ULL)
#define INSTALL_PATH 768

typedef struct { mz_uint index; char relative[256]; } InstallEntry;
typedef struct { FILE *file; } ExtractOutput;

static bool is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool is_regular(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool mkdirs(const char *path)
{
    char copy[INSTALL_PATH];
    if (strlen(path) >= sizeof(copy)) return false;
    strcpy(copy, path);
    for (char *p = copy; *p; ++p) {
        if (*p != '/' && *p != '\\') continue;
        if (p == copy || p[-1] == ':') continue;
        char saved = *p;
        *p = 0;
        if (make_dir(copy) && errno != EEXIST && !is_dir(copy)) { *p = saved; return false; }
        *p = saved;
    }
    if (make_dir(copy) && errno != EEXIST && !is_dir(copy)) return false;
    return is_dir(copy);
}

static bool parents(const char *path)
{
    char copy[INSTALL_PATH];
    if (strlen(path) >= sizeof(copy)) return false;
    strcpy(copy, path);
    char *slash = strrchr(copy, '/');
    if (!slash) return false;
    *slash = 0;
    return mkdirs(copy);
}

static bool cleanup_tree(const char *path)
{
    if (!is_dir(path)) return !is_regular(path) || remove(path) == 0;
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool ok = true;
    for (struct dirent *it; ok && (it = readdir(dir));) {
        if (!strcmp(it->d_name, ".") || !strcmp(it->d_name, "..")) continue;
        char child[INSTALL_PATH];
        int n = snprintf(child, sizeof(child), "%s/%s", path, it->d_name);
        ok = n > 0 && n < (int)sizeof(child) && cleanup_tree(child);
    }
    closedir(dir);
    return ok && make_rmdir(path) == 0;
}

static bool is_tid(const char *s)
{
    if (strlen(s) < 18) return false;
    for (unsigned i = 0; i < 16; ++i)
        if (!isxdigit((unsigned char)s[i])) return false;
    return s[16] == '/' && s[17] != 0;
}

static bool canonical_payload(const char *filename, const char *title_id, char out[256])
{
    char path[512];
    size_t len = strlen(filename);
    if (!len || len >= sizeof(path)) return false;
    for (size_t i = 0; i <= len; ++i) {
        char c = filename[i] == '\\' ? '/' : filename[i];
        if (c == ':' || (c == '/' && i == 0)) return false;
        path[i] = c;
    }
    path[len] = 0;
    for (char *p = path; (p = strstr(p, "../"));) return false;
    if (strstr(path, "..") || strstr(path, "//")) return false;
    if (!strncmp(path, "sdmc:/", 6)) memmove(path, path + 6, strlen(path + 6) + 1);

    const char *marker = NULL;
    const char *contents = strstr(path, "atmosphere/contents/");
    const char *exefs = strstr(path, "atmosphere/exefs_patches/");
    if (contents && (contents == path || contents[-1] == '/')) marker = contents;
    if (exefs && (exefs == path || exefs[-1] == '/') && (!marker || exefs < marker)) marker = exefs;
    if (marker) {
        size_t n = strlen(marker);
        if (n >= 256 || marker[0] != 'a') return false;
        if (contents == marker) {
            const char *tid = marker + strlen("atmosphere/contents/");
            if (!is_tid(tid)) return false;
        }
        for (const char *p = marker; *p; ++p) if ((unsigned char)*p < 32) return false;
        memcpy(out, marker, n + 1);
        return true;
    }

    /* Some mod archives ship only exefs/romfs/cheats, without the game Title ID. */
    if (title_id && strlen(title_id) == 16) {
        bool valid = true;
        for (unsigned i = 0; i < 16; ++i)
            if (!isxdigit((unsigned char)title_id[i])) valid = false;
        if (valid) {
            for (char *p = path; *p;) {
                char *slash = strchr(p, '/');
                if (!slash) break;
                size_t component = (size_t)(slash - p);
                if (((component == 5 && !strncmp(p, "exefs", 5)) ||
                     (component == 5 && !strncmp(p, "romfs", 5)) ||
                     (component == 6 && !strncmp(p, "cheats", 6))) && slash[1]) {
                    int n = snprintf(out, 256, "atmosphere/contents/%.16s/%s", title_id, p);
                    return n > 0 && n < 256;
                }
                p = slash + 1;
            }
        }
    }

    /* Some homebrew packages place <TitleID>/romfs (or cheats) at archive root. */
    for (char *p = path; *p;) {
        char *slash = strchr(p, '/');
        if (!slash) break;
        if (is_tid(p)) {
            if (p > path) {
                char *previous = p - 1;
                while (previous > path && previous[-1] != '/') --previous;
                if ((size_t)((p - 1) - previous) == 6 &&
                    tolower((unsigned char)previous[0]) == 't' &&
                    tolower((unsigned char)previous[1]) == 'i' &&
                    tolower((unsigned char)previous[2]) == 't' &&
                    tolower((unsigned char)previous[3]) == 'l' &&
                    tolower((unsigned char)previous[4]) == 'e' &&
                    tolower((unsigned char)previous[5]) == 's')
                    return false; /* Ignore ReiNX/SXOS backup copies of the same payload. */
            }
            int n = snprintf(out, 256, "atmosphere/contents/%.16s/%s", p, slash + 1);
            return n > 0 && n < 256;
        }
        p = slash + 1;
    }
    return false;
}

static size_t extract_write(void *opaque, mz_uint64 offset, const void *data, size_t size)
{
    ExtractOutput *output = (ExtractOutput *)opaque;
    if (offset > LONG_MAX || fseek(output->file, (long)offset, SEEK_SET) != 0 ||
        fwrite(data, 1, size, output->file) != size) return 0;
    return size;
}

static bool valid_ips(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    unsigned char magic[5];
    bool ok = fread(magic, 1, sizeof(magic), f) == sizeof(magic) &&
              (!memcmp(magic, "PATCH", 5) || !memcmp(magic, "IPS32", 5));
    fclose(f);
    return ok;
}

static bool commit_sd(void)
{
#ifdef __SWITCH__
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    return true;
#endif
}

static bool install_ips(Update *u, const Asset *asset, const char *archive,
                        OperationProgress progress)
{
    char relative[256], destination[INSTALL_PATH], backup[INSTALL_PATH];
    const char *base = strrchr(asset->name, '/');
    base = base ? base + 1 : asset->name;
    size_t n = strlen(base);
    if (n < 5 || n > 80 || strcmp(base + n - 4, ".ips"))
        return false;
    for (const char *p = base; *p; ++p)
        if (!isalnum((unsigned char)*p) && !strchr("._-", *p)) return false;
    int r = snprintf(relative, sizeof(relative), "atmosphere/exefs_patches/xu_%.8s/%s",
                     asset->sha256, base);
    int d = snprintf(destination, sizeof(destination), "%s/%s", u->root, relative);
    int b = snprintf(backup, sizeof(backup), "%s/install-backup/%s", u->data, relative);
    if (r <= 0 || r >= (int)sizeof(relative) || d <= 0 || d >= (int)sizeof(destination) ||
        b <= 0 || b >= (int)sizeof(backup) || !valid_ips(archive) || !parents(destination))
        return false;
    if (progress) progress("Instalando mod IPS", base, 0, 1);
    remove(backup);
    bool had = is_regular(destination);
    if (had && (!parents(backup) || rename(destination, backup))) return false;
    if (rename(archive, destination)) {
        if (had) rename(backup, destination);
        return false;
    }
    if (!commit_sd()) {
        remove(destination);
        if (had) rename(backup, destination);
        commit_sd();
        return false;
    }
    if (had) remove(backup);
    u->files = 1;
    if (progress) progress("Mod IPS instalado", base, 1, 1);
    return true;
}

static bool install_zip(Update *u, Channel channel, const Asset *asset,
                        const char *archive, OperationProgress progress)
{
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    if (!mz_zip_reader_init_file(&zip, archive, 0)) return false;
    mz_uint count = mz_zip_reader_get_num_files(&zip);
    if (!count || count > INSTALL_MAX_FILES) { mz_zip_reader_end(&zip); return false; }
    InstallEntry *entries = calloc(count, sizeof(*entries));
    if (!entries) { mz_zip_reader_end(&zip); return false; }
    unsigned used = 0;
    uint64_t bytes = 0, backups = 0;
    bool ok = true;
    for (mz_uint i = 0; ok && i < count; ++i) {
        mz_zip_archive_file_stat st;
        char relative[256];
        if (!mz_zip_reader_file_stat(&zip, i, &st)) { ok = false; break; }
        if (st.m_is_directory) continue;
        if (!canonical_payload(st.m_filename,
                               channel == CAT_MODS ? asset->title_id : NULL,
                               relative)) continue;
        if (st.m_is_encrypted || !st.m_is_supported || st.m_uncomp_size > INSTALL_MAX_BYTES - bytes) { ok = false; break; }
        /* Reject Unix symlink entries. */
        if (((st.m_external_attr >> 16) & 0170000U) == 0120000U) { ok = false; break; }
        if (used >= INSTALL_MAX_FILES || strlen(relative) >= sizeof(entries[used].relative)) { ok = false; break; }
        for (unsigned j = 0; j < used; ++j)
            if (!strcmp(entries[j].relative, relative)) { ok = false; break; }
        if (!ok) break;
        entries[used].index = i;
        strcpy(entries[used].relative, relative);
        bytes += st.m_uncomp_size;
        ++used;
    }
    if (!ok || !used || bytes > INSTALL_MAX_BYTES) {
        free(entries); mz_zip_reader_end(&zip); return false;
    }
    for (unsigned i = 0; i < used; ++i) {
        char destination[INSTALL_PATH];
        struct stat old;
        int n = snprintf(destination, sizeof(destination), "%s/%s", u->root, entries[i].relative);
        if (n <= 0 || n >= (int)sizeof(destination)) { ok = false; break; }
        if (!stat(destination, &old) && S_ISREG(old.st_mode) && old.st_size > 0)
            backups += (uint64_t)old.st_size;
    }
    uint64_t free_bytes = 0;
    if (!ok || !update_free_space(&free_bytes) || free_bytes < bytes + backups) {
        free(entries); mz_zip_reader_end(&zip);
        snprintf(u->error, sizeof(u->error), "Espaço livre insuficiente para instalar os arquivos (%llu MiB).",
                 (unsigned long long)((bytes + backups + 1048575) / 1048576));
        return false;
    }
    char stage[INSTALL_PATH];
    int sn = snprintf(stage, sizeof(stage), "%s/install-stage/%.12s", u->data, asset->sha256);
    if (sn <= 0 || sn >= (int)sizeof(stage) || !cleanup_tree(stage) || !mkdirs(stage)) {
        free(entries); mz_zip_reader_end(&zip); return false;
    }
    for (unsigned i = 0; ok && i < used; ++i) {
        char path[INSTALL_PATH];
        int pn = snprintf(path, sizeof(path), "%s/%s", stage, entries[i].relative);
        if (pn <= 0 || pn >= (int)sizeof(path) || !parents(path)) { ok = false; break; }
        FILE *f = fopen(path, "wb");
        if (!f) { ok = false; break; }
        ExtractOutput output = { .file = f };
        bool extracted = mz_zip_reader_extract_to_callback(&zip, entries[i].index, extract_write, &output, 0);
        bool written = fflush(f) == 0;
        if (fclose(f) != 0) written = false;
        if (!extracted || !written) { remove(path); ok = false; break; }
        if (progress) progress(channel == CAT_MODS ? "Preparando mod" : "Preparando tradução",
                               entries[i].relative, i + 1, used);
    }
    mz_zip_reader_end(&zip);
    if (!ok) { cleanup_tree(stage); free(entries); return false; }

    /* Keep existing files recoverable until every staged file has been placed. */
    unsigned committed = 0;
    for (; ok && committed < used; ++committed) {
        char staged[INSTALL_PATH], dest[INSTALL_PATH], backup[INSTALL_PATH];
        int a = snprintf(staged, sizeof(staged), "%s/%s", stage, entries[committed].relative);
        int b = snprintf(dest, sizeof(dest), "%s/%s", u->root, entries[committed].relative);
        int c = snprintf(backup, sizeof(backup), "%s/install-backup/%s", u->data, entries[committed].relative);
        if (a <= 0 || a >= (int)sizeof(staged) || b <= 0 || b >= (int)sizeof(dest) ||
            c <= 0 || c >= (int)sizeof(backup) || !parents(dest) || !parents(backup)) { ok = false; break; }
        remove(backup);
        if (is_regular(dest) && rename(dest, backup)) { ok = false; break; }
        if (rename(staged, dest)) {
            if (is_regular(backup)) rename(backup, dest);
            ok = false; break;
        }
    }
    if (!ok) {
        while (committed) {
            --committed;
            char dest[INSTALL_PATH], backup[INSTALL_PATH];
            snprintf(dest, sizeof(dest), "%s/%s", u->root, entries[committed].relative);
            snprintf(backup, sizeof(backup), "%s/install-backup/%s", u->data, entries[committed].relative);
            remove(dest);
            if (is_regular(backup)) rename(backup, dest);
        }
        commit_sd();
        cleanup_tree(stage);
        snprintf(u->error, sizeof(u->error), "Falha ao instalar; os arquivos anteriores foram restaurados.");
        free(entries);
        return false;
    }
    if (!commit_sd()) {
        for (unsigned i = used; i > 0; --i) {
            char dest[INSTALL_PATH], backup[INSTALL_PATH];
            snprintf(dest, sizeof(dest), "%s/%s", u->root, entries[i - 1].relative);
            snprintf(backup, sizeof(backup), "%s/install-backup/%s", u->data, entries[i - 1].relative);
            remove(dest);
            if (is_regular(backup)) rename(backup, dest);
        }
        commit_sd(); cleanup_tree(stage); free(entries); return false;
    }
    cleanup_tree(stage);
    char backup_root[INSTALL_PATH];
    snprintf(backup_root, sizeof(backup_root), "%s/install-backup", u->data);
    cleanup_tree(backup_root);
    u->files = used;
    if (progress) progress(channel == CAT_MODS ? "Mod instalado" : "Tradução instalada", asset->title, used, used);
    free(entries);
    return true;
}

bool content_install(Update *update, Channel channel, const Asset *asset,
                     const char *archive, OperationProgress progress)
{
    if (!update || !asset || !archive || !is_regular(archive) ||
        (channel != CAT_MODS && channel != CAT_TRANSLATIONS)) return false;
    const char *extension = strrchr(asset->name, '.');
    if (!extension) return false;
    if (!strcmp(extension, ".ips")) return install_ips(update, asset, archive, progress);
    if (!strcmp(extension, ".zip")) return install_zip(update, channel, asset, archive, progress);
    snprintf(update->error, sizeof(update->error), "Formato %s ainda não pode ser instalado automaticamente; use ZIP ou IPS.", extension);
    return false;
}
