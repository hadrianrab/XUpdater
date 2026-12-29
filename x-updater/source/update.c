#include "update.h"
#include "indicax.h"
#include "miniz.h"
#include "sha256.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define make_dir(path) _mkdir(path)
#define flush_fd(file) _commit(_fileno(file))
#define same_path _stricmp
#else
#include <strings.h>
#include <unistd.h>
#define make_dir(path) mkdir(path, 0777)
#define flush_fd(file) fsync(fileno(file))
#define same_path strcasecmp
#endif
#ifdef __SWITCH__
#include <switch.h>
#endif

#define MAX_FILES 4000
#define MAX_BYTES (1ULL << 30)
#define ENTRY_UNCHANGED (1U << 31)
#define ENTRY_INDEX(entry) ((entry)->index & ~ENTRY_UNCHANGED)
#define VERSION_FILE "indicax.txt"
#define RELEASE_HASH "79e0f8787a224f8c8a6502785f5cb089b62bce9f7cbe72f5f435cb9cd4dbdbbf"
#define PARTIAL_TTL_SECONDS (24 * 60 * 60)

typedef struct {
    char path[256];
    unsigned index;
    unsigned char had_file;
} Entry;

static bool deferred_atmosphere(const char *path)
{
    return !strcmp(path, "atmosphere/package3") ||
           !strcmp(path, "atmosphere/stratosphere.romfs") ||
           !strcmp(path, "atmosphere/fusee-secondary.bin") ||
           !strcmp(path, "sept/payload.bin");
}

static bool fail(Update *u, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(u->error, sizeof(u->error), fmt, args);
    va_end(args);
    return false;
}

static bool join(char out[XU_PATH], const char *base, const char *name)
{
    int n = snprintf(out, XU_PATH, "%s/%s", base, name);
    return n >= 0 && n < XU_PATH;
}

static bool starts(const char *text, const char *prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static bool is_directory(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int file_status(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0)
        return S_ISREG(st.st_mode) ? 1 : -1;
    return errno == ENOENT ? 0 : -1;
}

static bool parents(const char *path)
{
    char part[XU_PATH];
    if (strlen(path) >= sizeof(part))
        return false;
    strcpy(part, path);
    for (char *p = part; (p = strchr(p, '/')); ++p) {
        if (p == part || p[-1] == ':')
            continue;
        *p = 0;
        if (make_dir(part) != 0 && !is_directory(part))
            return false;
        *p = '/';
    }
    return true;
}

static bool clear_tree(const char *path)
{
    if (!is_directory(path))
        return file_status(path) == 0 || remove(path) == 0;
    DIR *dir = opendir(path);
    if (!dir)
        return false;
    bool ok = true;
    for (struct dirent *item; ok && (item = readdir(dir));) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        char child[XU_PATH];
        ok = join(child, path, item->d_name) && clear_tree(child);
    }
    closedir(dir);
    return ok && rmdir(path) == 0;
}

static void commit_sd(void)
{
#ifdef __SWITCH__
    fsdevCommitDevice("sdmc");
#endif
}

static bool close_flushed(FILE *file)
{
    bool ok = fflush(file) == 0 && flush_fd(file) == 0;
    return fclose(file) == 0 && ok;
}

static bool close_written(FILE *file)
{
    bool ok = fflush(file) == 0;
    return fclose(file) == 0 && ok;
}

static bool file_crc32(const char *path, uint64_t expected_size, mz_ulong expected_crc)
{
    struct stat info;
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        (uint64_t)info.st_size != expected_size)
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    unsigned char buffer[128 * 1024];
    mz_ulong crc = MZ_CRC32_INIT;
    bool ok = true;
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), file)) != 0)
        crc = mz_crc32(crc, buffer, count);
    ok = !ferror(file) && crc == expected_crc;
    fclose(file);
    return ok;
}

typedef struct {
    FILE *file;
    OperationProgress progress;
    const char *phase;
    const char *item;
    uint64_t written;
    uint64_t total;
    uint64_t last_report;
} ExtractOutput;

static size_t extract_output(void *context, mz_uint64 file_offset, const void *data, size_t size)
{
    (void)file_offset;
    ExtractOutput *out = context;
    size_t written = fwrite(data, 1, size, out->file);
    out->written += written;
    if (out->progress && (out->written - out->last_report >= 1024U * 1024U ||
                          out->written == out->total)) {
        out->progress(out->phase, out->item, out->written, out->total);
        out->last_report = out->written;
    }
    return written;
}

static bool extract_to_file(mz_zip_archive *zip, unsigned index, FILE *file,
                            uint64_t total, const char *phase, const char *item,
                            OperationProgress progress)
{
    ExtractOutput out = { .file = file, .progress = progress, .phase = phase,
                          .item = item, .total = total };
    if (progress)
        progress(phase, item, 0, total);
    return mz_zip_reader_extract_to_callback(zip, index, extract_output, &out, 0);
}

static bool copy_file(const char *source, const char *destination,
                      OperationProgress progress, const char *item)
{
    FILE *input = fopen(source, "rb");
    FILE *output = input ? fopen(destination, "wb") : NULL;
    if (!input || !output) {
        if (input)
            fclose(input);
        if (output)
            fclose(output);
        remove(destination);
        return false;
    }
    struct stat info = {0};
    uint64_t total = !stat(source, &info) && info.st_size > 0 ? (uint64_t)info.st_size : 0;
    unsigned char *buffer = malloc(256 * 1024);
    if (!buffer) {
        fclose(input);
        fclose(output);
        remove(destination);
        return false;
    }
    uint64_t copied = 0, last_report = 0;
    bool ok = true;
    size_t count;
    if (progress)
        progress("Copiando arquivo", item, 0, total);
    while ((count = fread(buffer, 1, 256 * 1024, input))) {
        if (fwrite(buffer, 1, count, output) != count) {
            ok = false;
            break;
        }
        copied += count;
        if (progress && (copied - last_report >= 1024U * 1024U || copied == total)) {
            progress("Copiando arquivo", item, copied, total);
            last_report = copied;
        }
    }
    ok = ok && !ferror(input) && (!total || copied == total);
    fclose(input);
    ok = close_flushed(output) && ok;
    free(buffer);
    if (!ok)
        remove(destination);
    return ok;
}

bool update_move_file(const char *source, const char *destination,
                      OperationProgress progress, const char *item)
{
    if (rename(source, destination) == 0)
        return true;
    int rename_error = errno;
    if (!copy_file(source, destination, progress, item)) {
        remove(destination);
        errno = rename_error;
        return false;
    }
    if (remove(source) != 0) {
        remove(destination);
        return false;
    }
    return true;
}

bool update_copy_file(const char *source, const char *destination,
                      OperationProgress progress, const char *item)
{
    struct stat source_info, destination_info;
    if (stat(source, &source_info) != 0 || !S_ISREG(source_info.st_mode) ||
        source_info.st_size < 0)
        return false;
    if (remove(destination) != 0 && errno != ENOENT)
        return false;
    if (!copy_file(source, destination, progress, item))
        return false;
    return stat(destination, &destination_info) == 0 && S_ISREG(destination_info.st_mode) &&
           destination_info.st_size == source_info.st_size;
}

bool update_free_space(uint64_t *bytes)
{
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    s64 free_bytes = 0;
    if (!sd || R_FAILED(fsFsGetFreeSpace(sd, "/", &free_bytes)) || free_bytes < 0)
        return false;
    *bytes = (uint64_t)free_bytes;
    return true;
#else
    (void)bytes;
    return false;
#endif
}

static bool safe_path(const char *path)
{
    if (!*path || strlen(path) >= sizeof(((Entry *)0)->path))
        return false;
    size_t segment = 0;
    for (const unsigned char *p = (const unsigned char *)path; ; ++p) {
        if (!*p || *p == '/') {
            if (!segment || p[-1] == '.' || p[-1] == ' ')
                return false;
            if (!*p)
                return true;
            segment = 0;
        } else {
            if (*p < 32 || *p == 127 || strchr("\\:*?\"<>|", *p))
                return false;
            ++segment;
        }
    }
}

static bool below(const char *path, const char *prefix)
{
    while (*prefix) {
        if (tolower((unsigned char)*path++) != tolower((unsigned char)*prefix++))
            return false;
    }
    return true;
}

static bool managed(const char *path)
{
    if (below(path, "switch/x-updater/"))
        return false;
    return starts(path, "atmosphere/") || starts(path, "bootloader/") ||
           starts(path, "config/") || starts(path, "emuiibo/") ||
           starts(path, "switch/") || starts(path, "tegraexplorer/") ||
           starts(path, "themes/") || !strcmp(path, "exosphere.ini") ||
           !strcmp(path, "hbmenu.nro") || !strcmp(path, "payload.bin") ||
           !strcmp(path, VERSION_FILE);
}

#define TF_TITLES "switch/tinfoil/db/titles.US.en.json"
#define TF_TITLES_SIZE 11137088U
#define TF_TITLES_CRC 0x85f0d156U
#define TF_TITLES_SHA "6fbebe44f2b55990aa22bf36389be06480286c3d3dd00822683fd4bfc73efd21"

static bool empty_regular_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0;
}

static bool user_settings(const char *path)
{
    /* Only preserve_tinfoil may accept this exact seed for an empty file. */
    if (!same_path(path, TF_TITLES)) return false;
    /* Managed Sphaira binary. protect_existing checks its whole bundle. */
    if (!same_path(path, "config/sphaira/plugins/video.plugin")) return false;
    const char *extension = strrchr(path, '.');
    return below(path, "config/") || below(path, "atmosphere/config/") ||
           below(path, "atmosphere/hosts/") || below(path, "bootloader/ini/") ||
           below(path, "emuiibo/") || !same_path(path, "exosphere.ini") ||
           !same_path(path, "bootloader/hekate_ipl.ini") || !same_path(path, "bootloader/nyx.ini") ||
           (below(path, "switch/") && extension &&
            (!same_path(extension, ".ini") || !same_path(extension, ".json") ||
             !same_path(extension, ".cfg") || !same_path(extension, ".xml") ||
             !same_path(extension, ".conf") || !same_path(extension, ".bak") ||
             !same_path(extension, ".db") || !same_path(extension, ".toml") ||
             !same_path(extension, ".star") || !same_path(path, "switch/EdiZon/profile.zip")));
}

static bool existing_module(const Update *u, const char *path)
{
    const char *tail = strstr(path, "/flags/boot2.flag");
    if (!starts(path, "atmosphere/contents/") || !tail || strcmp(tail, "/flags/boot2.flag"))
        return false;
    char module[XU_PATH];
    int n = snprintf(module, sizeof(module), "%s/%.*s/exefs.nsp",
                     u->root, (int)(tail - path), path);
    return n > 0 && n < (int)sizeof(module) && file_status(module) == 1;
}

static bool parse_firmware_version(const char *text, unsigned version[3])
{
    for (int i = 0; i < 3; ++i) {
        unsigned value = 0;
        unsigned digits = 0;
        while (*text >= '0' && *text <= '9') {
            if (++digits > 5)
                return false;
            value = value * 10 + (unsigned)(*text++ - '0');
        }
        if (!digits || (i < 2 && *text++ != '.'))
            return false;
        version[i] = value;
    }
    while (*text == '\r' || *text == '\n')
        ++text;
    return !*text;
}

static bool package_hash(Update *u, OperationProgress progress)
{
    char expected[80] = RELEASE_HASH;
    int hash_file = u->expected_hash[0] ? 0 : file_status(u->hash_file);
    if (hash_file < 0)
        return fail(u, "Arquivo de SHA-256 inacessivel.");
    if (u->expected_hash[0]) {
        strcpy(expected, u->expected_hash);
    } else if (hash_file == 1) {
        FILE *file = fopen(u->hash_file, "rb");
        if (!file)
            return fail(u, "Nao foi possivel ler IndicaX.sha256.");
        bool ok = fgets(expected, sizeof(expected), file) != NULL;
        fclose(file);
        if (!ok)
            return fail(u, "IndicaX.sha256 vazio.");
    }
    for (int i = 0; i < 64; ++i) {
        if (!isxdigit((unsigned char)expected[i]))
            return fail(u, "SHA-256 invalido.");
        expected[i] = (char)tolower((unsigned char)expected[i]);
    }
    if (expected[64] && !isspace((unsigned char)expected[64]))
        return fail(u, "SHA-256 invalido.");
    expected[64] = 0;

    if (file_status(u->package) != 1)
        return fail(u, "Coloque o pacote em switch/x-updater/IndicaX.zip.");
    if (progress)
        progress("Verificando SHA-256", "switch/x-updater/IndicaX.zip", 0, 0);
    return update_sha256_matches(u->package, expected, MAX_BYTES, progress) ||
           fail(u, "SHA-256 diferente ou ZIP inacessivel. Confira o arquivo da release.");
}

static bool file_sha(const char *path, char actual[65], uint64_t limit, OperationProgress progress)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    struct stat info = {0};
    uint64_t expected_size = !stat(path, &info) && info.st_size > 0 ? (uint64_t)info.st_size : 0;
    const char *leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    unsigned char *buffer = malloc(256 * 1024);
    if (!buffer) {
        fclose(file);
        return false;
    }
    SHA256_CTX ctx;
    unsigned char digest[32];
    sha256_init(&ctx);
    size_t n;
    uint64_t total = 0;
    if (progress)
        progress("Verificando SHA-256", leaf, 0, expected_size);
    uint64_t last_report = 0;
    while ((n = fread(buffer, 1, 256 * 1024, file))) {
        total += n;
        if (total > limit)
            break;
        sha256_update(&ctx, buffer, n);
        if (progress && (total - last_report >= 4U * 1024U * 1024U || total == expected_size)) {
            progress("Verificando SHA-256", leaf, total, expected_size);
            last_report = total;
        }
    }
    bool ok = !ferror(file) && total <= limit;
    fclose(file);
    free(buffer);
    if (!ok)
        return false;
    sha256_final(&ctx, digest);
    for (int i = 0; i < 32; ++i)
        snprintf(actual + 2 * i, 3, "%02x", digest[i]);
    return true;
}

bool update_sha256_matches(const char *path, const char *expected, uint64_t limit,
                           OperationProgress progress)
{
    char actual[65];
    return file_sha(path, actual, limit, progress) && !same_path(actual, expected);
}

/* The HOME application has its own version. Only the SD installer is
 * managed here. An existing custom executable must survive any package. */
#define TF_APP "switch/tinfoil/tinfoil.nro"
#define TF_APPLET_SHA "923473fe6bd0716283f14db6695925ec3ad11abc312ba02f2c53b287e5983438"
#define TF_INSTALLER_SHA "7e7d2b2c5fae9ec7e678c37a11819871d3509a3ab31d0b5bf869c0778c950f1a"
#define TF_APPLET_SIZE 22609716U
#define TF_INSTALLER_SIZE 17072928U
#define TF_INSTALLER_CRC 0xd832b8d6U

/* Even an old ZIP cannot import a profile or restore the Applet. */
static bool preserve_tinfoil(Update *u, const char *path, const char *dest, int old,
                            const mz_zip_archive_file_stat *info)
{
    if (below(path, "switch/tinfoil-applet/"))
        return true;
    if (!below(path, "switch/tinfoil/"))
        return false;
    if (!same_path(path, TF_TITLES)) {
        /* This file has a .json extension but contains a binary Tinfoil database. */
        if (info->m_uncomp_size != TF_TITLES_SIZE || info->m_crc32 != TF_TITLES_CRC ||
            (old && !empty_regular_file(dest)))
            return true;
        u->seed_titles = true;
        return false;
    }
    if (same_path(path, TF_APP)) {
        if (!same_path(path, "switch/tinfoil/LEIA-ME.txt"))
            return false;
        if (!same_path(path, "switch/tinfoil/socket.json") ||
            below(path, "switch/tinfoil/licenses/"))
            return old != 0;
        return true;
    }
    if (info->m_uncomp_size != TF_INSTALLER_SIZE || info->m_crc32 != TF_INSTALLER_CRC) {
        u->tinfoil = TF_KEEP;
        return true;
    }
    if (!old) {
        u->tinfoil = TF_ADD;
        return false;
    }
    if (update_sha256_matches(dest, TF_APPLET_SHA, TF_APPLET_SIZE, NULL)) {
        u->tinfoil = TF_REPLACE_APPLET;
        return false;
    }
    u->tinfoil = TF_KEEP;
    return true;
}

#include "cleanup.inc"

static int order(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    if (!strcmp(x->path, VERSION_FILE))
        return strcmp(y->path, VERSION_FILE) ? 1 : 0;
    if (!strcmp(y->path, VERSION_FILE))
        return -1;
    return same_path(x->path, y->path);
}

static bool read_archive(Update *u, mz_zip_archive *zip, Entry **entries,
                         CleanupPlan *plan, OperationProgress progress)
{
    if (!package_hash(u, progress) || !mz_zip_reader_init_file(zip, u->package, 0))
        return u->error[0] ? false : fail(u, "ZIP invalido.");
    unsigned total = mz_zip_reader_get_num_files(zip);
    if (!total || total > MAX_FILES)
        return fail(u, "Quantidade de entradas no ZIP invalida.");
    if (!plan) return fail(u, "Memoria insuficiente para a limpeza.");
    *entries = calloc(MAX_FILES, sizeof(**entries));
    if (!*entries)
        return fail(u, "Memoria insuficiente.");

    if (progress) progress("Conferindo arquivos do IndicaX", "Inventário anterior", 0, 0);
    check_inventory(u, plan, progress);
    bool version_found = false, firmware_found = false, bootloader_found = false;
    IndicaXStatus status = INDICAX_UNKNOWN;
    u->seed_titles = false;
    u->tinfoil = TF_NONE;
    u->files = u->unchanged = u->preserved = 0;
    u->bytes = 0;
    for (unsigned i = 0; i < total; ++i) {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(zip, i, &stat))
            return fail(u, "Entrada ZIP invalida.");
        if (stat.m_is_directory)
            continue;
        Entry *entry = &(*entries)[u->files];
        unsigned n = mz_zip_reader_get_filename(zip, i, entry->path, sizeof(entry->path));
        if (!n || n > sizeof(entry->path) || !safe_path(entry->path))
            return fail(u, "Caminho invalido no ZIP.");
        if (!managed(entry->path))
            continue;
        if (!stat.m_is_supported || stat.m_is_encrypted || stat.m_uncomp_size > MAX_BYTES)
            return fail(u, "Entrada ZIP sem suporte.");

        char dest[XU_PATH];
        if (!join(dest, u->root, entry->path))
            return fail(u, "Caminho longo demais.");
        int old = file_status(dest);
        if (old < 0)
            return fail(u, "Conflito no cartao SD: %.75s", entry->path);
        if (preserve_tinfoil(u, entry->path, dest, old, &stat) ||
            protect_existing(u, plan, entry->path, old) ||
            (old && user_settings(entry->path)) || existing_module(u, entry->path)) {
            ++u->preserved;
            continue;
        }
        if (!strcmp(entry->path, VERSION_FILE)) {
            if (version_found)
                return fail(u, "Arquivo de versao duplicado.");
            size_t size = (size_t)stat.m_uncomp_size;
            if (!size || size >= sizeof(u->version) ||
                !mz_zip_reader_extract_to_mem(zip, i, u->version, size, 0))
                return fail(u, "Versao IndicaX invalida.");
            u->version[size] = 0;
            unsigned incoming[5];
            if (memchr(u->version, 0, size) || !indicax_parse(u->version, incoming))
                return fail(u, "Versao IndicaX invalida.");
            status = indicax_status(u->installed, u->version);
            if (status == INDICAX_OLDER)
                return fail(u, "O pacote é mais antigo que a versão instalada.");
            u->version[strcspn(u->version, "\r\n")] = 0;
            version_found = true;
        }
        firmware_found |= !strcmp(entry->path, "atmosphere/package3") && stat.m_uncomp_size > 0;
        bootloader_found |= !strcmp(entry->path, "bootloader/update.bin") && stat.m_uncomp_size > 0;
        entry->index = i;
        entry->had_file = old == 1;
        if (old && file_crc32(dest, stat.m_uncomp_size, stat.m_crc32)) {
            entry->index |= ENTRY_UNCHANGED;
            ++u->unchanged;
            ++u->files;
            continue;
        }
        ++u->files;
        u->bytes += stat.m_uncomp_size;
        if (u->bytes > MAX_BYTES)
            return fail(u, "Pacote descompactado maior que 1 GiB.");
    }
    if (!version_found || !firmware_found || !bootloader_found)
        return fail(u, "Selecione um ZIP completo do IndicaX.");
    if (status == INDICAX_CURRENT) {
        /* Reinstalling the same release is an explicit repair operation. */
        for (unsigned i = 0; i < u->files; ++i) {
            if (!((*entries)[i].index & ENTRY_UNCHANGED))
                continue;
            mz_zip_archive_file_stat info;
            if (!mz_zip_reader_file_stat(zip, ENTRY_INDEX(&(*entries)[i]), &info))
                return fail(u, "Nao foi possivel revisar o arquivo para reinstalacao.");
            if (info.m_uncomp_size > MAX_BYTES - u->bytes)
                return fail(u, "Pacote descompactado maior que 1 GiB.");
            (*entries)[i].index &= ~ENTRY_UNCHANGED;
            u->bytes += info.m_uncomp_size;
        }
        u->unchanged = 0;
    }
    if (!plan_cleanup(u, plan, zip, *entries)) return false;
    qsort(*entries, u->files, sizeof(**entries), order);
    for (unsigned i = 1; i < u->files; ++i) {
        if (!same_path((*entries)[i-1].path, (*entries)[i].path))
            return fail(u, "Arquivos repetidos no ZIP.");
    }
    return true;
}

/* Direct installation uses these defaults. Opening the options never resets edits. */
static void cleanup_defaults(Update *u)
{
    for (unsigned i = 0; i < CLEAN_COUNT; ++i)
        u->cleanup[i].enabled = i == CLEAN_ORPHANS || i == CLEAN_MODULES;
}

bool update_open(Update *u, const char *root)
{
    memset(u, 0, sizeof(*u));
    cleanup_defaults(u);
    if (strlen(root) > 160)
        return fail(u, "Caminho do cartao invalido.");
    strcpy(u->root, root);
    if (!join(u->data, root, "switch/x-updater") ||
        !join(u->package, u->data, "IndicaX.zip") ||
        !join(u->hash_file, u->data, "IndicaX.sha256"))
        return fail(u, "Caminho do cartao invalido.");
    char path[XU_PATH];
    if (!join(path, root, VERSION_FILE))
        return false;
    FILE *file = fopen(path, "rb");
    if (file) {
        size_t length = fread(u->installed, 1, sizeof(u->installed), file);
        unsigned parts[5];
        if (ferror(file) || length == sizeof(u->installed) ||
            memchr(u->installed, 0, length) || !indicax_parse(u->installed, parts))
            u->installed[0] = 0;
        else
            u->installed[strcspn(u->installed, "\r\n")] = 0;
        fclose(file);
    }
    return true;
}

static void prune_partial_tree(const char *directory, time_t now)
{
    DIR *dir = opendir(directory);
    if (!dir) return;
    for (struct dirent *item; (item = readdir(dir));) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        char path[XU_PATH];
        if (!join(path, directory, item->d_name))
            continue;
        struct stat info;
        if (stat(path, &info) != 0)
            continue;
        if (S_ISDIR(info.st_mode)) {
            prune_partial_tree(path, now);
        } else if (S_ISREG(info.st_mode)) {
            size_t length = strlen(item->d_name);
            if (length > 5 && !strcmp(item->d_name + length - 5, ".part") &&
                info.st_mtime <= now && now - info.st_mtime >= PARTIAL_TTL_SECONDS)
                remove(path);
        }
    }
    closedir(dir);
}

void update_cleanup_stale_partials(Update *u)
{
    if (!u || !u->data[0]) return;
    time_t now = time(NULL);
    /* A missing/invalid console clock must never make fresh downloads look stale. */
    if (now < 1577836800) return;
    prune_partial_tree(u->data, now);
}

static bool clear_preboot_files(const Update *u)
{
    static const char *paths[] = {
        "atmosphere/package3.aio", "atmosphere/stratosphere.romfs.aio",
        "atmosphere/fusee-secondary.bin.aio", "sept/payload.bin.aio",
        "payload.bin.aio", "payload.bin.xup.tmp"
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        char path[XU_PATH];
        if (!join(path, u->root, paths[i]))
            return false;
        int status = file_status(path);
        if (status < 0 || (status && remove(path) != 0))
            return false;
    }
    commit_sd();
    return true;
}

bool update_cancel_preboot(Update *u)
{
    return clear_preboot_files(u);
}

bool update_pending(const Update *u)
{
    char journal[XU_PATH], path[XU_PATH];
    if (!join(journal, u->data, "transaction/pending") || file_status(journal) != 0)
        return true;
    static const char *paths[] = {
        "atmosphere/package3.aio", "atmosphere/stratosphere.romfs.aio",
        "atmosphere/fusee-secondary.bin.aio", "sept/payload.bin.aio",
        "payload.bin.aio", "payload.bin.xup.tmp"
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        if (!join(path, u->root, paths[i]) || file_status(path) != 0)
            return true;
    }
    return false;
}

bool update_inspect(Update *u, OperationProgress progress)
{
    u->error[0] = 0;
    mz_zip_archive zip = {0};
    Entry *entries = NULL;
    cleanup_defaults(u);
    CleanupPlan *plan = calloc(1, sizeof(*plan));
    bool ok = !update_pending(u) ? read_archive(u, &zip, &entries, plan, progress) :
              fail(u, "Restaure a atualizacao interrompida primeiro.");
    u->cleanup_reviewed = ok;
    if (ok) u->files -= plan->retired;
    free(plan);
    free(entries);
    mz_zip_reader_end(&zip);
    return ok;
}

static bool transaction_paths(const Update *u, const Entry *entry, char dest[XU_PATH],
                              char stage[XU_PATH], char backup[XU_PATH])
{
    char prefix[XU_PATH];
    return join(dest, u->root, entry->path) &&
           join(prefix, u->data, "transaction/stage") && join(stage, prefix, entry->path) &&
           join(prefix, u->data, "transaction/backup") && join(backup, prefix, entry->path);
}

static bool recover_entry(Update *u, const Entry *entry, OperationProgress progress)
{
    char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
    if (!transaction_paths(u, entry, dest, stage, backup))
        return false;
    if (deferred_atmosphere(entry->path)) {
        char staged[XU_PATH];
        if (snprintf(staged, sizeof(staged), "%s.aio", dest) >= (int)sizeof(staged))
            return false;
        int status = file_status(staged);
        return status >= 0 && (!status || remove(staged) == 0);
    }
    int saved = file_status(backup), live = file_status(dest), prepared = file_status(stage);
    if (saved < 0 || live < 0 || prepared < 0)
        return false;
    if (saved)
        return (!live || remove(dest) == 0) && update_move_file(backup, dest, progress, entry->path);
    if (!entry->had_file && live)
        return remove(dest) == 0;
    (void)prepared;
    return !entry->had_file || live;
}

bool update_recover(Update *u, OperationProgress progress)
{
    u->error[0] = 0;
    char pending[XU_PATH], tree[XU_PATH];
    if (!join(pending, u->data, "transaction/pending") ||
        !join(tree, u->data, "transaction"))
        return fail(u, "Caminho da recuperacao invalido.");
    int pending_status = file_status(pending);
    if (pending_status == 0)
        return clear_preboot_files(u) || fail(u, "Nao foi possivel limpar os arquivos pre-boot pendentes.");
    if (pending_status < 0)
        return fail(u, "Registro de recuperacao inacessivel.");
    FILE *file = fopen(pending, "rb");
    unsigned count = 0;
    Entry *entries = NULL;
    bool ok = file && fread(&count, sizeof(count), 1, file) == 1 && count && count <= MAX_FILES;
    if (ok) {
        entries = calloc(count, sizeof(*entries));
        ok = entries && fread(entries, sizeof(*entries), count, file) == count && fgetc(file) == EOF;
    }
    if (file)
        fclose(file);
    for (unsigned i = 0; ok && i < count; ++i)
        ok = memchr(entries[i].path, 0, sizeof(entries[i].path)) &&
             safe_path(entries[i].path) && entries[i].had_file <= 1 &&
             (managed(entries[i].path) || (entries[i].index == RECEIPT &&
                                             !strcmp(entries[i].path, INVENTORY)));
    for (unsigned i = count; ok && i > 0; --i) {
        const Entry *entry = &entries[i - 1];
        if (progress)
            progress("Restaurando arquivos", entry->path, count - i + 1, count);
        ok = recover_entry(u, entry, progress);
    }
    free(entries);
    if (!ok)
        return fail(u, "Restauracao incompleta. Preserve a pasta transaction.");
    commit_sd();
    if (remove(pending) != 0)
        return fail(u, "Arquivos restaurados. Tente concluir a recuperacao.");
    commit_sd();
    clear_tree(tree);
    return clear_preboot_files(u) || fail(u, "Arquivos pre-boot pendentes nao foram removidos.");
}

static bool stage_inventory(Update *u, Entry *entries, CleanupPlan *plan)
{
    if (u->files >= MAX_FILES) return fail(u, "Limite de arquivos do inventario.");
    Inventory *inv = &plan->next;
    strcpy(inv->version, u->version);
    char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
    for (unsigned i = 0; i < u->files; ++i) {
        const Entry *e = &entries[i];
        if (!strcmp(e->path, "atmosphere/package3")) {
            if (!transaction_paths(u, e, dest, stage, backup) ||
                !file_sha(e->index & ENTRY_UNCHANGED ? dest : stage, inv->package3, MAX_BYTES, NULL))
                return fail(u, "Falha ao conferir a base do IndicaX.");
            continue;
        }
        if ((e->index & RETIRE) || !trackable(e->path)) continue;
        char hash[65];
        if (!transaction_paths(u, e, dest, stage, backup) ||
            !file_sha(e->index & ENTRY_UNCHANGED ? dest : stage, hash, MAX_BYTES, NULL) ||
            !remember(inv, e->path, hash))
            return fail(u, "Falha ao conferir o inventario do pacote.");
    }
    Entry *entry = &entries[u->files++];
    strcpy(entry->path, INVENTORY);
    entry->index = RECEIPT;
    if (!transaction_paths(u, entry, dest, stage, backup) || !parents(stage) || file_status(dest) < 0)
        return fail(u, "Caminho de inventario indisponivel.");
    entry->had_file = file_status(dest) == 1;
    FILE *file = fopen(stage, "wb");
    if (!file) return fail(u, "Falha ao preparar inventario.");
    size_t size = inventory_size(inv);
    uint32_t crc = mz_crc32(0, (const unsigned char *)inv, size);
    bool ok = fwrite(&crc, sizeof(crc), 1, file) == 1 && fwrite(inv, 1, size, file) == size;
    if (!close_flushed(file) || !ok) return fail(u, "Falha ao gravar inventario.");
    qsort(entries, u->files, sizeof(*entries), order);
    return true;
}

static bool stage_files(Update *u, mz_zip_archive *zip, Entry *entries,
                        CleanupPlan *plan, OperationProgress progress)
{
    unsigned changed = u->files - u->unchanged - plan->retired;
    unsigned processed = 0;
    for (unsigned i = 0; i < u->files; ++i) {
        if (entries[i].index & (ENTRY_UNCHANGED | RETIRE))
            continue;
        char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
        if (!transaction_paths(u, &entries[i], dest, stage, backup) || !parents(stage))
            return fail(u, "Nao foi possivel preparar o cartao SD.");
        FILE *file = fopen(stage, "wb");
        if (!file)
            return fail(u, "Nao foi possivel criar o arquivo temporario.");
        char item[320];
        snprintf(item, sizeof(item), "%s (%u/%u)", entries[i].path, ++processed, changed);
        mz_zip_archive_file_stat info;
        bool has_info = mz_zip_reader_file_stat(zip, ENTRY_INDEX(&entries[i]), &info);
        bool extracted = has_info && extract_to_file(zip, ENTRY_INDEX(&entries[i]), file,
                                                      info.m_uncomp_size, "Extraindo arquivo",
                                                      item, progress);
        bool flushed = close_written(file);
        if (!extracted || !flushed)
            return fail(u, "Falha na leitura ZIP ou escrita no SD: %.70s", entries[i].path);
        if (!same_path(entries[i].path, TF_TITLES) &&
            !update_sha256_matches(stage, TF_TITLES_SHA, TF_TITLES_SIZE, NULL))
            return fail(u, "A base de titulos do Tinfoil nao corresponde a base verificada.");
        if (!same_path(entries[i].path, TF_APP) &&
            !update_sha256_matches(stage, TF_INSTALLER_SHA, TF_INSTALLER_SIZE, NULL))
            return fail(u, "Tinfoil diferente da compilacao verificada.");
    }
    if (progress) progress("Preparando inventário", "Arquivos gerenciados pelo IndicaX", 0, 0);
    if (!stage_inventory(u, entries, plan)) return false;
    commit_sd();
    return true;
}

static bool is_parent_path(const char *directory, const char *file)
{
    size_t length = strlen(directory);
    return !strncmp(directory, file, length) && file[length] == '/';
}

static bool clear_old_package_downloads(Update *u)
{
    char directory[XU_PATH];
    if (!join(directory, u->data, "downloads/indicax"))
        return false;
    struct stat info;
    if (stat(directory, &info) != 0)
        return errno == ENOENT;
    if (!S_ISDIR(info.st_mode))
        return false;
    DIR *dir = opendir(directory);
    if (!dir)
        return false;
    bool ok = true;
    for (struct dirent *item; ok && (item = readdir(dir));) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        char path[XU_PATH];
        if (!join(path, directory, item->d_name)) {
            ok = false;
            break;
        }
        if (strcmp(path, u->package) && !is_parent_path(path, u->package) && !clear_tree(path))
            ok = false;
    }
    closedir(dir);
    commit_sd();
    return ok;
}

#ifdef __SWITCH__
static bool install_has_space(Update *u, const Entry *entries)
{
    uint64_t free_bytes = 0, backup_bytes = 0;
    if (!update_free_space(&free_bytes))
        return fail(u, "Nao foi possivel consultar o espaco livre no microSD.");
    for (unsigned i = 0; i < u->files; ++i) {
        if ((entries[i].index & (ENTRY_UNCHANGED | RETIRE)) || !entries[i].had_file ||
            deferred_atmosphere(entries[i].path))
            continue;
        char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
        struct stat info;
        if (!transaction_paths(u, &entries[i], dest, stage, backup) ||
            stat(dest, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0)
            return fail(u, "Nao foi possivel medir o backup necessario.");
        if ((uint64_t)info.st_size > MAX_BYTES - backup_bytes)
            return fail(u, "O backup dos arquivos excede o limite seguro.");
        backup_bytes += (uint64_t)info.st_size;
    }
    uint64_t required = u->bytes + backup_bytes + 16U * 1024U * 1024U;
    if (required < u->bytes || free_bytes < required) {
        snprintf(u->error, sizeof(u->error),
                 "Espaco insuficiente para instalar e manter a recuperacao: ~%llu MiB necessarios, %llu MiB livres.",
                 (unsigned long long)((required + 1048575) / 1048576),
                 (unsigned long long)(free_bytes / 1048576));
        return false;
    }
    return true;
}
#endif

static bool apply_files(Update *u, const Entry *entries,
                        const CleanupPlan *plan, OperationProgress progress)
{
    unsigned changed = u->files - u->unchanged;
    unsigned processed = 0;
    for (unsigned i = 0; i < u->files; ++i) {
        if (entries[i].index & ENTRY_UNCHANGED)
            continue;
        char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
        if (!transaction_paths(u, &entries[i], dest, stage, backup) || !parents(dest))
            return fail(u, "Falha ao preparar o destino: %.90s", entries[i].path);
        if (file_status(dest) != entries[i].had_file)
            return fail(u, "O arquivo mudou desde a revisao: %.90s", entries[i].path);
        if (deferred_atmosphere(entries[i].path)) {
            char deferred[XU_PATH];
            if (snprintf(deferred, sizeof(deferred), "%s.aio", dest) >= (int)sizeof(deferred) ||
                file_status(deferred) != 0)
                return fail(u, "Ja existe uma atualizacao Atmosphere pendente: %.70s", entries[i].path);
            if (!update_move_file(stage, deferred, progress, entries[i].path))
                return fail(u, "Falha ao preparar troca no proximo boot: %.70s (erro %d)",
                            entries[i].path, errno);
            if (progress)
                progress("Preparando troca no proximo boot", entries[i].path, ++processed, changed);
            continue;
        }
        if (entries[i].index & RETIRE) {
            const char *expected = plan->remove_sha[entries[i].index & ~RETIRE];
            if ((*expected && !update_sha256_matches(dest, expected, MAX_BYTES, NULL)) ||
                !parents(backup) || rename(dest, backup) != 0)
                return fail(u, "Limpeza interrompida. Confira %.80s", entries[i].path);
            if (progress)
                progress("Aplicando arquivos", entries[i].path, ++processed, changed);
            continue;
        }
        if (entries[i].had_file && !same_path(entries[i].path, TF_TITLES) &&
            !empty_regular_file(dest))
            return fail(u, "A base de titulos do Tinfoil mudou desde a revisao.");
        if (entries[i].had_file && !same_path(entries[i].path, TF_APP) &&
            !update_sha256_matches(dest, TF_APPLET_SHA, TF_APPLET_SIZE, NULL))
            return fail(u, "O arquivo do Tinfoil mudou desde a revisao.");
        if (entries[i].had_file &&
            (!parents(backup) || !update_move_file(dest, backup, progress, entries[i].path)))
            return fail(u, "Falha ao guardar o arquivo anterior: %.90s (erro %d)",
                        entries[i].path, errno);
        if (!update_move_file(stage, dest, progress, entries[i].path))
            return fail(u, "Falha ao mover o arquivo novo: %.90s (erro %d)",
                        entries[i].path, errno);
        if (progress)
            progress("Aplicando arquivos", entries[i].path, ++processed, changed);
    }
    return true;
}

bool update_install(Update *u, OperationProgress progress)
{
    u->error[0] = 0;
    if (update_pending(u))
        return fail(u, "Restaure a atualizacao interrompida primeiro.");
    char tree[XU_PATH], pending[XU_PATH], journal[XU_PATH];
    if (progress)
        progress("Limpando arquivos temporarios", "transaction", 0, 0);
    if (!join(tree, u->data, "transaction") || !join(pending, tree, "pending") ||
        !join(journal, tree, "journal.tmp") || !clear_tree(tree) || !parents(journal))
        return fail(u, "Nao foi possivel preparar a transacao no SD.");
    mz_zip_archive zip = {0};
    Entry *entries = NULL;
    CleanupPlan *plan = calloc(1, sizeof(*plan));
    CleanupGroup reviewed[CLEAN_COUNT];
    memcpy(reviewed, u->cleanup, sizeof(reviewed));
    bool ok = read_archive(u, &zip, &entries, plan, progress);
    if (ok && u->cleanup_reviewed && !same_cleanup(u, reviewed))
        ok = fail(u, "Os arquivos para limpeza mudaram. Revise o pacote novamente.");
    if (ok) {
        if (progress)
            progress("Limpando downloads antigos", "pacotes IndicaX", 0, 0);
        ok = clear_old_package_downloads(u);
    }
#ifdef __SWITCH__
    if (ok)
        ok = install_has_space(u, entries);
#endif
    if (ok)
        ok = stage_files(u, &zip, entries, plan, progress);
    mz_zip_reader_end(&zip);
    if (ok) {
        FILE *file = fopen(journal, "wb");
        if (file) {
            ok = fwrite(&u->files, sizeof(u->files), 1, file) == 1 &&
                 fwrite(entries, sizeof(*entries), u->files, file) == u->files;
            ok = close_flushed(file) && ok;
        } else {
            ok = false;
        }
        ok = ok && rename(journal, pending) == 0;
        if (!ok)
            fail(u, "Nao foi possivel gravar o registro de recuperacao.");
    }
    if (ok && progress)
        progress("Registrando recuperacao", "transaction/pending", 1, 1);
    if (ok) {
        commit_sd();
        ok = apply_files(u, entries, plan, progress);
        if (ok) {
            if (progress)
                progress("Finalizando instalacao", "sincronizando microSD", 0, 0);
            commit_sd();
            ok = remove(pending) == 0;
            if (!ok)
                fail(u, "Falha ao concluir a transacao.");
        }
    }
    if (ok && plan->retired)
        prune_retired_modules(u, entries);
    free(plan);
    free(entries);
    if (!ok && update_pending(u)) {
        char cause[sizeof(u->error)];
        strcpy(cause, u->error);
        if (!update_recover(u, progress))
            return false;
        return fail(u, "%.118s Alteracoes revertidas.", cause);
    }
    commit_sd();
    clear_tree(tree);
    if (ok) {
        char package_downloads[XU_PATH];
        if (progress)
            progress("Limpando downloads antigos", "pacotes IndicaX", 0, 0);
        if (join(package_downloads, u->data, "downloads/indicax"))
            clear_tree(package_downloads);
        if (remove(u->package) != 0 && errno != ENOENT)
            snprintf(u->error, sizeof(u->error), "Instalado; o ZIP usado permaneceu em switch/x-updater/IndicaX.zip.");
        if (remove(u->hash_file) != 0 && errno != ENOENT)
            snprintf(u->error, sizeof(u->error), "Instalado; o arquivo IndicaX.sha256 não pôde ser removido.");
        commit_sd();
    }
    return ok;
}

static bool nca_name(const char *name)
{
    size_t length = strlen(name);
    if (length != 36 && length != 41)
        return false;
    for (unsigned i = 0; i < 32; ++i)
        if (!isxdigit((unsigned char)name[i]))
            return false;
    return !same_path(name + 32, ".nca") || !same_path(name + 32, ".cnmt.nca");
}

bool update_firmware_cached(Update *u, const char *version, char result[XU_PATH])
{
    unsigned values[3];
    char base[XU_PATH];
    if (!parse_firmware_version(version, values) || strchr(version, '\r') ||
        strchr(version, '\n') || !join(base, u->root, "firmware") ||
        !join(result, base, version))
        return fail(u, "Versao ou caminho de firmware invalido.");
    if (!is_directory(result))
        return false;
    DIR *dir = opendir(result);
    if (!dir)
        return fail(u, "A pasta desse firmware existe, mas nao pode ser verificada.");
    unsigned count = 0;
    bool valid = true;
    for (struct dirent *item; valid && (item = readdir(dir));) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
            continue;
        char path[XU_PATH];
        struct stat info;
        if (!nca_name(item->d_name) || !join(path, result, item->d_name) ||
            stat(path, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0) {
            valid = false;
            break;
        }
        ++count;
    }
    closedir(dir);
    if (!valid || !count)
        return fail(u, "A pasta de firmware existente parece incompleta; remova-a antes de baixar novamente.");
    return true;
}

bool update_prepare_firmware(Update *u, const char *archive, const char *version,
                             char result[XU_PATH], OperationProgress progress)
{
    unsigned values[3];
    char base[XU_PATH], temp[XU_PATH];
    if (!parse_firmware_version(version, values) || strchr(version, '\r') || strchr(version, '\n') ||
        !join(base, u->root, "firmware") || !join(result, base, version))
        return fail(u, "Versao ou caminho de firmware invalido.");
    char temp_name[64];
    int temp_length = snprintf(temp_name, sizeof(temp_name), ".%s.stage", version);
    if (temp_length < 0 || temp_length >= (int)sizeof(temp_name) || !join(temp, base, temp_name))
        return fail(u, "Caminho temporario do firmware invalido.");
    if (is_directory(result))
        return fail(u, "Ja existe uma pasta para essa versao em /firmware.");
    mz_zip_archive zip = {0};
    bool ok = mz_zip_reader_init_file(&zip, archive, 0);
    unsigned total = ok ? mz_zip_reader_get_num_files(&zip) : 0, files = 0;
    uint64_t bytes = 0;
    ok = total && total <= MAX_FILES;
    /* Validate and size all archive entries before writing any of them. */
    for (unsigned i = 0; ok && i < total; ++i) {
        mz_zip_archive_file_stat info;
        ok = mz_zip_reader_file_stat(&zip, i, &info);
        if (!ok || info.m_is_directory)
            continue;
        char name[256], dest[XU_PATH];
        unsigned n = mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
        if (!n || n > sizeof(name)) {
            ok = false;
            break;
        }
        const char *leaf = strrchr(name, '/');
        leaf = leaf ? leaf + 1 : name;
        if (info.m_uncomp_size > MAX_BYTES - bytes) {
            ok = false;
            break;
        }
        bytes += info.m_uncomp_size;
        ok = safe_path(name) && nca_name(leaf) &&
             info.m_uncomp_size > 0 &&
             info.m_is_supported && !info.m_is_encrypted &&
             join(dest, temp, leaf);
        if (ok)
            ++files;
        if (ok && progress && i % 16 == 0)
            progress("Validando firmware", leaf, i + 1, total);
    }
    uint64_t free_bytes = 0;
    if (ok && !files) {
        mz_zip_reader_end(&zip);
        return fail(u, "O ZIP nao contem arquivos de firmware validos.");
    }
    if (ok && !update_free_space(&free_bytes)) {
        mz_zip_reader_end(&zip);
        return fail(u, "Nao foi possivel consultar o espaco livre para extrair o firmware.");
    }
    uint64_t needed = bytes + 16U * 1024U * 1024U;
    if (ok && free_bytes < needed) {
        mz_zip_reader_end(&zip);
        snprintf(u->error, sizeof(u->error),
                 "Espaco insuficiente para extrair: ~%llu MiB necessarios, %llu MiB livres.",
                 (unsigned long long)((needed + 1048575) / 1048576),
                 (unsigned long long)(free_bytes / 1048576));
        return false;
    }
    if (ok && (!parents(result) || !clear_tree(temp) || make_dir(temp)))
        ok = false;
    unsigned extracted_files = 0;
    for (unsigned i = 0; ok && i < total; ++i) {
        mz_zip_archive_file_stat info;
        if (!mz_zip_reader_file_stat(&zip, i, &info) || info.m_is_directory)
            continue;
        char name[256], dest[XU_PATH];
        unsigned n = mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
        const char *leaf = strrchr(name, '/');
        leaf = leaf ? leaf + 1 : name;
        ok = n && n <= sizeof(name) && join(dest, temp, leaf) && file_status(dest) == 0;
        FILE *file = ok ? fopen(dest, "wb") : NULL;
        ok = file != NULL;
        if (ok) {
            char item[320];
            snprintf(item, sizeof(item), "%s (%u/%u)", leaf, extracted_files + 1, files);
            bool extracted = extract_to_file(&zip, i, file, info.m_uncomp_size,
                                             "Extraindo firmware", item, progress);
            ok = close_written(file) && extracted;
        }
        if (ok)
            ++extracted_files;
    }
    mz_zip_reader_end(&zip);
    if (ok && extracted_files == files) {
        commit_sd();
        ok = rename(temp, result) == 0;
        commit_sd();
    } else {
        ok = false;
    }
    if (!ok) {
        clear_tree(temp);
        return fail(u, "Falha ao preparar o firmware. Confira o ZIP e o espaco no SD.");
    }
    return true;
}

static int compare_firmware_versions(const unsigned a[3], const unsigned b[3])
{
    for (unsigned i = 0; i < 3; ++i)
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
    return 0;
}

bool update_mark_firmware_pending(Update *u, const char *target)
{
#ifdef __SWITCH__
    unsigned wanted[3];
    if (!parse_firmware_version(target, wanted) || !hosversionGet())
        return fail(u, "Nao foi possivel registrar o firmware preparado.");
    u32 current = hosversionGet();
    char path[XU_PATH];
    if (!join(path, u->data, "firmware-pending"))
        return fail(u, "Caminho do registro de firmware invalido.");
    FILE *file = fopen(path, "wb");
    if (!file)
        return fail(u, "Nao foi possivel registrar o firmware preparado.");
    bool written = fprintf(file, "%u.%u.%u %s\n", HOSVER_MAJOR(current),
                           HOSVER_MINOR(current), HOSVER_MICRO(current), target) > 0;
    bool ok = close_flushed(file) && written;
    if (!ok) {
        remove(path);
        return fail(u, "Nao foi possivel salvar o registro do firmware preparado.");
    }
    if (R_FAILED(fsdevCommitDevice("sdmc"))) {
        remove(path);
        fsdevCommitDevice("sdmc");
        return fail(u, "Nao foi possivel sincronizar o registro do firmware no microSD.");
    }
    return true;
#else
    (void)target;
    return fail(u, "O registro de firmware so esta disponivel no console.");
#endif
}

bool update_cancel_firmware_pending(Update *u)
{
    char path[XU_PATH];
    if (!join(path, u->data, "firmware-pending") ||
        (remove(path) != 0 && errno != ENOENT))
        return false;
#ifdef __SWITCH__
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    return true;
#endif
}

void update_cleanup_completed_firmware(Update *u)
{
#ifdef __SWITCH__
    char marker[XU_PATH], base[XU_PATH];
    if (!join(marker, u->data, "firmware-pending") ||
        !join(base, u->root, "firmware"))
        return;
    FILE *file = fopen(marker, "rb");
    if (!file)
        return;
    unsigned old[3], target[3];
    char target_text[48];
    bool valid = fscanf(file, "%u.%u.%u %47s", &old[0], &old[1], &old[2], target_text) == 4 &&
                 fgetc(file) == '\n' && fgetc(file) == EOF &&
                 parse_firmware_version(target_text, target);
    fclose(file);
    u32 encoded = hosversionGet();
    unsigned current[3] = {HOSVER_MAJOR(encoded), HOSVER_MINOR(encoded), HOSVER_MICRO(encoded)};
    if (!valid || !encoded || compare_firmware_versions(current, old) <= 0 ||
        compare_firmware_versions(current, target) < 0)
        return;
    DIR *dir = opendir(base);
    if (!dir)
        return;
    bool ok = true;
    for (struct dirent *item; ok && (item = readdir(dir));) {
        if (item->d_name[0] == '.')
            continue;
        unsigned candidate[3];
        if (!parse_firmware_version(item->d_name, candidate) ||
            compare_firmware_versions(candidate, target) > 0)
            continue;
        char path[XU_PATH];
        if (!join(path, base, item->d_name) || !is_directory(path) || !clear_tree(path))
            ok = false;
    }
    closedir(dir);
    if (ok) {
        char downloads[XU_PATH];
        ok = join(downloads, u->data, "downloads/firmware") && clear_tree(downloads);
    }
    if (ok) {
        ok = remove(marker) == 0;
        commit_sd();
    }
#else
    (void)u;
#endif
}
