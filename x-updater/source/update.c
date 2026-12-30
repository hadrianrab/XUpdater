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
    strcpy(u->verified_hash, expected);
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
#define TF_OLD_INSTALLER_SHA "720becfe536bac788a72ea3e1538107ff0e94f90a394ee337d48ad937df9bd6c"
#define TF_OLD_INSTALLER_SIZE 17900320U
#define TF_APPLET_SIZE 22609716U
#define TF_INSTALLER_SIZE 17072928U
#define TF_INSTALLER_CRC 0xd832b8d6U

/* The original IndicaX -1 and the CNX installer share an exact binary.
 * The filename, ABI flag and displayed version alone never authorize a swap. */
static TinfoilAction existing_tinfoil(const char *dest)
{
    struct stat st;
    if (stat(dest, &st) != 0 || !S_ISREG(st.st_mode)) return TF_KEEP;
    if (st.st_size == TF_OLD_INSTALLER_SIZE &&
        update_sha256_matches(dest, TF_OLD_INSTALLER_SHA, TF_OLD_INSTALLER_SIZE, NULL))
        return TF_REPLACE_INSTALLER;
    if (st.st_size == TF_APPLET_SIZE &&
        update_sha256_matches(dest, TF_APPLET_SHA, TF_APPLET_SIZE, NULL))
        return TF_REPLACE_APPLET;
    if (st.st_size == TF_INSTALLER_SIZE &&
        update_sha256_matches(dest, TF_INSTALLER_SHA, TF_INSTALLER_SIZE, NULL))
        return TF_CURRENT;
    return TF_KEEP;
}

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
    u->tinfoil = old ? existing_tinfoil(dest) : TF_ADD;
    return u->tinfoil == TF_KEEP || u->tinfoil == TF_CURRENT;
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
        if (!same_path(entry->path, TF_APP) && u->tinfoil != TF_NONE)
            return fail(u, "Tinfoil duplicado no ZIP.");
        if (preserve_tinfoil(u, entry->path, dest, old, &stat) ||
            protect_existing(u, plan, zip, entry->path, old) ||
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

/* A suffix alone is not proof of ownership. Record an interrupted download
 * once, after closing it. An unrelated or modified file must survive startup. */
static bool partial_info(const char *path, char marker[XU_PATH], char record[96], time_t *when)
{
    struct stat info;
    int n = snprintf(marker, XU_PATH, "%s.xu", path);
    if (n < 0 || n >= XU_PATH || stat(path, &info) || !S_ISREG(info.st_mode)) return false;
    *when = info.st_mtime;
    n = snprintf(record, 96, "XUP1 %lld %lld\n", (long long)info.st_size, (long long)*when);
    return n > 0 && n < 96;
}

static bool partial_record_matches(const char *marker, const char *record)
{
    char data[96];
    FILE *file = fopen(marker, "rb");
    if (!file) return false;
    size_t size = fread(data, 1, sizeof data, file);
    bool ok = !ferror(file) && size == strlen(record) && !memcmp(data, record, size);
    fclose(file);
    return ok;
}

void update_note_partial(const char *path, bool interrupted)
{
    char marker[XU_PATH], record[96];
    time_t when;
    if (!partial_info(path, marker, record, &when)) return;
    if (!interrupted) {
        if (partial_record_matches(marker, record)) remove(marker);
        return;
    }
    if (file_status(marker) != 0) return;
    FILE *file = fopen(marker, "wb");
    if (!file) return;
    bool ok = fputs(record, file) >= 0;
    if (!close_written(file) || !ok) remove(marker);
}

static void prune_partials(const char *directory, time_t now, unsigned depth)
{
    if (depth > 3) return; /* downloads/channel/release */
    DIR *dir = opendir(directory);
    if (!dir) return;
    for (struct dirent *item; (item = readdir(dir));) {
        if (item->d_name[0] == '.') continue;
        char path[XU_PATH];
        if (!join(path, directory, item->d_name)) continue;
        if (depth == 0 && !strcmp(item->d_name, "downloads")) {
            prune_partials(path, now, 1);
        } else if (depth && depth < 3) {
            struct stat info;
            if (!stat(path, &info) && S_ISDIR(info.st_mode))
                prune_partials(path, now, depth + 1);
        } else {
            size_t len = strlen(item->d_name);
            if (len <= 5 || strcmp(item->d_name + len - 5, ".part")) continue;
            char marker[XU_PATH], record[96];
            time_t when;
            if (partial_info(path, marker, record, &when) && when >= 1577836800 && when <= now &&
                now - when >= PARTIAL_TTL_SECONDS && partial_record_matches(marker, record) &&
                !remove(path)) remove(marker);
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
    prune_partials(u->data, now, 0);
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

#include "transaction.inc"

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

#ifdef __SWITCH__
static bool install_has_space(Update *u, const Entry *entries)
{
    uint64_t free_bytes = 0, backup_bytes = 0;
    if (!update_free_space(&free_bytes))
        return fail(u, "Nao foi possivel consultar o espaco livre no microSD.");
    for (unsigned i = 0; i < u->files; ++i) {
        if ((entries[i].index & (ENTRY_UNCHANGED | RETIRE)) || !entries[i].had_file)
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
    /* Inventory and version become visible only after checking the active boot files. */
    unsigned changed = u->files - u->unchanged - 2;
    unsigned processed = 0;
    for (unsigned i = 0; i < u->files; ++i) {
        if ((entries[i].index & ENTRY_UNCHANGED) || entries[i].index == RECEIPT ||
            !strcmp(entries[i].path, VERSION_FILE))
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
        const char *expected_app = repair_hash(plan, entries[i].path);
        if (expected_app && !update_sha256_matches(dest, expected_app, MAX_BYTES, NULL))
            return fail(u, "O aplicativo mudou desde a revisao: %.80s", entries[i].path);
        if (entries[i].had_file && !same_path(entries[i].path, TF_TITLES) &&
            !empty_regular_file(dest))
            return fail(u, "A base de titulos do Tinfoil mudou desde a revisao.");
        if (entries[i].had_file && !same_path(entries[i].path, TF_APP) &&
            ((u->tinfoil != TF_REPLACE_APPLET && u->tinfoil != TF_REPLACE_INSTALLER) ||
             existing_tinfoil(dest) != u->tinfoil))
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
    TinfoilAction reviewed_tinfoil = u->tinfoil;
    CleanupGroup reviewed[CLEAN_COUNT];
    memcpy(reviewed, u->cleanup, sizeof(reviewed));
    bool ok = read_archive(u, &zip, &entries, plan, progress);
    if (ok && u->cleanup_reviewed && reviewed_tinfoil != u->tinfoil)
        ok = fail(u, "O Tinfoil mudou. Revise o pacote novamente.");
    if (ok && u->cleanup_reviewed && !same_cleanup(u, reviewed))
        ok = fail(u, "Os arquivos para limpeza mudaram. Revise o pacote novamente.");
#ifdef __SWITCH__
    if (ok)
        ok = install_has_space(u, entries);
#endif
    if (ok)
        ok = stage_files(u, &zip, entries, plan, progress);
    mz_zip_reader_end(&zip);
    if (ok) {
        ok = save_journal(u, entries, journal, progress) && !boot_artifacts(u) &&
             rename(journal, pending) == 0 && tx_sync();
        if (!ok)
            fail(u, "Não foi possível salvar a recuperação antes da troca.");
    }
    if (ok && progress)
        progress("Registrando recuperação", TX_PENDING, 1, 1);
    if (ok)
        ok = apply_files(u, entries, plan, progress);
    if (ok) {
        char ready[XU_PATH];
        if (progress)
            progress("Preparando reinicialização", "Preservando a recuperação no microSD", 0, 0);
        ok = tx_sync() && join(ready, u->data, TX_AWAITING) &&
             rename(pending, ready) == 0 && tx_sync();
        if (!ok)
            fail(u, "Falha ao registrar a confirmação de reinício.");
    }
    free(plan);
    free(entries);
    if (!ok && update_pending(u)) {
        char cause[sizeof(u->error)];
        strcpy(cause, u->error);
        if (!update_recover(u, progress))
            return false;
        return fail(u, "%.118s Alterações revertidas.", cause);
    }
    if (!ok) clear_tree(tree);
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

#include "firmware.inc"

bool update_prepare_firmware(Update *u, const char *archive, const char *version,
                             const char *archive_sha, char result[XU_PATH], OperationProgress progress)
{
    /* The caller has verified the ZIP digest. An occupied or unrecognized folder
     * belongs to the user. Repair in a new folder without renaming the old one. */
    FirmwarePaths p;
    u->error[0] = u->firmware_folder[0] = result[0] = 0;
    unsigned slot;
    for (slot = 0; slot < FW_SLOTS; ++slot) {
        if (!firmware_digest(archive_sha) || !firmware_paths(u, version, slot, &p))
            return fail(u, "Versão ou origem de firmware inválida.");
        if (firmware_available(&p)) break;
    }
    if (slot == FW_SLOTS)
        return fail(u, "Não há uma pasta livre para preparar o firmware. Confira /firmware no cartão.");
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
             join(dest, p.stage, leaf);
        if (ok)
            ++files;
        if (ok && progress && i % 16 == 0)
            progress("Validando firmware", leaf, i + 1, total);
    }
    uint64_t free_bytes = 0;
    if (!ok || !files) {
        mz_zip_reader_end(&zip);
        return fail(u, "O ZIP nao contem arquivos de firmware validos.");
    }
    if (!update_free_space(&free_bytes)) {
        mz_zip_reader_end(&zip);
        return fail(u, "Nao foi possivel consultar o espaco livre para extrair o firmware.");
    }
    uint64_t needed = bytes + 16U * 1024U * 1024U;
    if (free_bytes < needed) {
        mz_zip_reader_end(&zip);
        snprintf(u->error, sizeof(u->error),
                 "Espaco insuficiente para extrair: ~%llu MiB necessarios, %llu MiB livres.",
                 (unsigned long long)((needed + 1048575) / 1048576),
                 (unsigned long long)(free_bytes / 1048576));
        return false;
    }
    FirmwareReceipt *receipt = calloc(1, sizeof(*receipt));
    if (!receipt || !parents(p.stage) || make_dir(p.stage)) {
        mz_zip_reader_end(&zip);
        free(receipt);
        return fail(u, "Falha ao preparar uma pasta temporária para o firmware.");
    }
    strcpy(receipt->folder, p.folder);
    strcpy(receipt->archive_sha, archive_sha);
    for (unsigned i = 0; ok && i < total; ++i) {
        mz_zip_archive_file_stat info;
        ok = mz_zip_reader_file_stat(&zip, i, &info);
        if (!ok || info.m_is_directory)
            continue;
        char name[256], dest[XU_PATH];
        unsigned n = mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
        if (!n || n > sizeof(name)) { ok = false; break; }
        const char *leaf = strrchr(name, '/');
        leaf = leaf ? leaf + 1 : name;
        ok = nca_name(leaf) && join(dest, p.stage, leaf) && file_status(dest) == 0;
        FILE *file = ok ? fopen(dest, "wb") : NULL;
        if (!file) { ok = false; break; }
        FirmwareFile *f = &receipt->file[receipt->count++];
        strcpy(f->name, leaf);
        f->bytes = (uint32_t)info.m_uncomp_size;
        char item[96];
        snprintf(item, sizeof(item), "%s (%u/%u)", f->name, receipt->count, files);
        ok = firmware_extract(&zip, i, file, f, item, progress);
    }
    mz_zip_reader_end(&zip);
    ok = ok && receipt->count == files && firmware_write(&p, receipt);
    free(receipt);
    if (ok) {
        ok = tx_sync() && file_status(p.dir) == 0 && rename(p.stage, p.dir) == 0;
        if (!ok) remove(p.receipt);
        else if (!tx_sync())
            return fail(u, "Erro ao gravar o firmware no microSD. Confira a pasta antes de continuar.");
    }
    if (!ok) {
        /* Only this run's newly-created stage may be discarded. */
        clear_tree(p.stage);
        return fail(u, "Falha ao preparar o firmware. Confira o ZIP e o espaço no SD.");
    }
    strcpy(result, p.dir);
    strcpy(u->firmware_folder, p.folder);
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
    FirmwarePaths p;
    unsigned slot;
    for (slot = 0; slot < FW_SLOTS; ++slot)
        if (firmware_paths(u, target, slot, &p) && !strcmp(p.folder, u->firmware_folder))
            break;
    FirmwareReceipt *r = slot < FW_SLOTS ? firmware_read(&p) : NULL;
    if (!r || !hosversionGet()) {
        free(r);
        return fail(u, "O firmware não tem registro válido. Prepare a versão novamente.");
    }
    uint32_t crc = firmware_crc(r);
    free(r);
    u32 current = hosversionGet();
    char path[XU_PATH];
    if (!join(path, u->data, "firmware-pending"))
        return fail(u, "Caminho do registro de firmware invalido.");
    FILE *file = fopen(path, "wb");
    if (!file)
        return fail(u, "Nao foi possivel registrar o firmware preparado.");
    bool written = fprintf(file, "%u.%u.%u %s %u %08x\n", HOSVER_MAJOR(current),
                           HOSVER_MINOR(current), HOSVER_MICRO(current), target, slot, (unsigned)crc) > 0;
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

void update_cleanup_completed_firmware(Update *u, OperationProgress progress)
{
#ifdef __SWITCH__
    char marker[XU_PATH];
    if (!join(marker, u->data, "firmware-pending")) return;
    FILE *file = fopen(marker, "rb");
    if (!file) return;
    unsigned old[3], target[3], slot, crc;
    char start[18], version[18];
    FirmwarePaths p;
    bool valid = fscanf(file, "%17s %17s %2u %8x", start, version, &slot, &crc) == 4 &&
                 fgetc(file) == '\n' && fgetc(file) == EOF && !ferror(file) &&
                 parse_firmware_version(start, old) && parse_firmware_version(version, target) &&
                 firmware_paths(u, version, slot, &p);
    fclose(file);
    u32 encoded = hosversionGet();
    unsigned current[3] = {HOSVER_MAJOR(encoded), HOSVER_MINOR(encoded), HOSVER_MICRO(encoded)};
    if (!valid || !encoded || compare_firmware_versions(current, old) <= 0 ||
        compare_firmware_versions(current, target) != 0)
        return;

    /* Only the exact folder handed to Daybreak is eligible. Unrecognized files,
     * changed files, stale markers, other versions and downloads stay intact. */
    FirmwareReceipt *r = firmware_read(&p);
    if (!r || firmware_crc(r) != crc) {
        free(r);
        return;
    }
    bool ok = true;
    for (unsigned i = 0; ok && i < r->count; ++i) {
        char path[XU_PATH];
        const FirmwareFile *f = &r->file[i];
        if (!join(path, p.dir, f->name)) { ok = false; break; }
        if (progress && i % 16 == 0)
            progress("Conferindo firmware instalado", f->name, i, r->count);
        if (firmware_matches(path, f, progress)) ok = remove(path) == 0;
    }
    free(r);
    if (ok) {
        rmdir(p.dir); /* Will leave any personal files and directories intact. */
        if (remove(p.receipt) == 0) remove(marker);
        commit_sd();
    }
#else
    (void)u;
    (void)progress;
#endif
}
