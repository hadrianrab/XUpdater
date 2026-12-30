/* Ownership is recorded only for package binaries and fixed module files.
 * Unknown or changed files are never adopted from the live filesystem. */
#define INVENTORY "switch/x-updater/indicax.inventory"
#define RETIRE (1u << 30)
#define RECEIPT (1u << 29)
#define MAX_TRACKED 512
#define CONTENTS "atmosphere/contents/"
#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))
#include "legacy_inventory.inc"

typedef struct { char path[256], sha[65]; } Owned;
typedef struct {
    char version[32], package3[65];
    unsigned count;
    Owned item[MAX_TRACKED];
} Inventory;
typedef struct {
    Inventory previous, next;
    bool matched[MAX_TRACKED];
    bool repair[COUNT_OF(legacy_files)];
    char remove_sha[MAX_TRACKED + 12][65];
    unsigned retired;
} CleanupPlan;

static bool module_path(const char *path)
{
    if (!below(path, CONTENTS)) return false;
    const char *id = path + strlen(CONTENTS);
    return strspn(id, "0123456789ABCDEFabcdef") == 16 && id[16] == '/';
}

/* A translation or video plugin can depend on a specific application build.
 * Never mix one half of a custom installation with a package default. */
static const char *const dbi_files[] = {"switch/DBI/DBI.nro", "switch/DBI/translation.bin", NULL};
static const char *const menu_files[] = {"hbmenu.nro", "switch/sphaira/sphaira.nro",
                                         "config/sphaira/plugins/video.plugin", NULL};

static const char *const *bundle(const char *path)
{
    for (unsigned i = 0; dbi_files[i]; ++i)
        if (!same_path(path, dbi_files[i])) return dbi_files;
    for (unsigned i = 0; menu_files[i]; ++i)
        if (!same_path(path, menu_files[i])) return menu_files;
    return NULL;
}

static bool trackable(const char *path)
{
    if (bundle(path)) return true;
    if (module_path(path)) {
        const char *name = path + strlen(CONTENTS) + 17;
        return !same_path(name, "exefs.nsp") || !same_path(name, "toolbox.json") ||
               !same_path(name, "mitm.lst") || !same_path(name, "flags/boot2.flag");
    }
    const char *ext = strrchr(path, '.');
    return starts(path, "switch/") && !below(path, "switch/x-updater/") &&
           !below(path, "switch/tinfoil/") && ext &&
           (!same_path(ext, ".nro") || !same_path(ext, ".ovl"));
}

static int owned_index(const Inventory *inv, const char *path)
{
    for (unsigned i = 0; i < inv->count; ++i)
        if (!same_path(inv->item[i].path, path)) return (int)i;
    return -1;
}

static bool remember(Inventory *inv, const char *name, const char *sha)
{
    size_t len = strlen(name);
    if (inv->count >= MAX_TRACKED || len >= sizeof(inv->item[0].path) ||
        strlen(sha) != 64) return false;
    Owned *item = &inv->item[inv->count++];
    memcpy(item->path, name, len + 1);
    memcpy(item->sha, sha, sizeof(item->sha));
    return true;
}

static size_t inventory_size(const Inventory *inv)
{
    return offsetof(Inventory, item) + inv->count * sizeof(Owned);
}

static bool load_inventory(Update *u, Inventory *inv)
{
    char path[XU_PATH];
    if (!*u->installed || !join(path, u->root, INVENTORY)) return false;
    if (file_status(path) == 0) {
        /* A marker alone can survive switching to an unrelated distribution. */
        for (unsigned i = 0; i < COUNT_OF(legacy); ++i) {
            if (strcmp(u->installed, legacy[i].version)) continue;
            if (!join(path, u->root, "atmosphere/package3") ||
                !update_sha256_matches(path, legacy[i].package3, MAX_BYTES, NULL)) return false;
            for (unsigned k = 0; k < COUNT_OF(legacy_files); ++k) {
                if ((legacy_files[k].versions & (1u << i)) &&
                    !remember(inv, legacy_files[k].path, legacy_files[k].hash)) return false;
            }
            return true;
        }
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    uint32_t crc;
    bool ok = fread(&crc, sizeof(crc), 1, file) == 1 &&
              fread(inv, 1, offsetof(Inventory, item), file) == offsetof(Inventory, item) &&
              inv->count <= MAX_TRACKED &&
              fread(inv->item, sizeof(Owned), inv->count, file) == inv->count &&
              fgetc(file) == EOF && !ferror(file) &&
              crc == mz_crc32(0, (const unsigned char *)inv, inventory_size(inv)) &&
              !strncmp(inv->version, u->installed, sizeof(inv->version));
    fclose(file);
    ok = ok && !inv->package3[64] && join(path, u->root, "atmosphere/package3") &&
         update_sha256_matches(path, inv->package3, MAX_BYTES, NULL);
    for (unsigned i = 0; ok && i < inv->count; ++i) {
        const Owned *item = &inv->item[i];
        ok = memchr(item->path, 0, sizeof(item->path)) && safe_path(item->path) &&
             trackable(item->path) && !item->sha[64] &&
             strspn(item->sha, "0123456789abcdef") == 64 && owned_index(inv, item->path) == (int)i;
    }
    return ok;
}

static void check_inventory(Update *u, CleanupPlan *plan, OperationProgress progress)
{
    Inventory *old = &plan->previous;
    u->inventory_valid = load_inventory(u, old);
    if (!u->inventory_valid) {
        old->count = 0;
        return;
    }
    char path[XU_PATH];
    for (unsigned i = 0; i < old->count; ++i) {
        const Owned *item = &old->item[i];
        if (progress)
            progress("Conferindo arquivos do IndicaX", item->path, i + 1, old->count);
        plan->matched[i] = join(path, u->root, item->path) &&
            update_sha256_matches(path, item->sha, MAX_BYTES, NULL);
    }
}

/* An existing module belongs to the user unless its executable is ours.
 * A changed companion or an added file also blocks retiring the module. */
static bool owned_module(const Update *u, const CleanupPlan *plan, const char *path, bool retiring)
{
    char prefix[64], full[XU_PATH], rel[256];
    size_t len = strlen(CONTENTS) + 17;
    memcpy(prefix, path, len);
    prefix[len] = 0;
    snprintf(rel, sizeof(rel), "%sexefs.nsp", prefix);
    int index = owned_index(&plan->previous, rel);
    if (index < 0 || !plan->matched[index]) return false;
    if (!retiring) return true;
    for (unsigned d = 0; d < 2; ++d) {
        const char *sub = d ? "flags/" : "";
        snprintf(rel, sizeof(rel), "%s%s", prefix, sub);
        if (!join(full, u->root, rel)) return false;
        DIR *dir = opendir(full);
        if (!dir) return d && errno == ENOENT;
        bool ok = true;
        while (ok) {
            errno = 0;
            struct dirent *file = readdir(dir);
            if (!file) { ok = errno == 0; break; }
            const char *name = file->d_name;
            if (!strcmp(name, ".") || !strcmp(name, "..") || (!d && !same_path(name, "flags"))) continue;
            int n = snprintf(rel, sizeof(rel), "%s%s%s", prefix, sub, name);
            index = n > 0 && n < (int)sizeof(rel) ? owned_index(&plan->previous, rel) : -1;
            ok = index >= 0 && plan->matched[index];
        }
        closedir(dir);
        if (!ok) return false;
    }
    return true;
}

/* A previous run may have skipped an older package app and omitted it
 * from the receipt. Authorize replacement only at its original ZIP path.
 * Keep this separate from inventory ownership, especially for removals. */
static const char *repair_hash(const CleanupPlan *plan, const char *path)
{
    for (unsigned i = 0; i < COUNT_OF(legacy_files); ++i)
        if (plan->repair[i] && !same_path(path, legacy_files[i].path))
            return legacy_files[i].hash;
    return NULL;
}

static bool original_app(const Update *u, CleanupPlan *plan, const char *path)
{
    int index = owned_index(&plan->previous, path);
    if (index >= 0 && plan->matched[index]) return true;
    if (!*u->installed) return false;
    if (repair_hash(plan, path)) return true;

    char full[XU_PATH], actual[65] = {0};
    for (unsigned i = 0; i < COUNT_OF(legacy_files); ++i) {
        if (same_path(path, legacy_files[i].path)) continue;
        if (!*actual && (!join(full, u->root, path) ||
                         !file_sha(full, actual, MAX_BYTES, NULL))) return false;
        if (strcmp(actual, legacy_files[i].hash)) continue;
        for (unsigned j = 0; j < COUNT_OF(legacy); ++j) {
            if (!(legacy_files[i].versions & (1u << j))) continue;
            IndicaXStatus status = indicax_status(u->installed, legacy[j].version);
            if (status == INDICAX_OLDER || status == INDICAX_CURRENT) {
                plan->repair[i] = true;
                return true;
            }
        }
    }
    return false;
}

static bool protect_existing(const Update *u, CleanupPlan *plan, mz_zip_archive *zip,
                             const char *path, int old)
{
    const char *const *group = bundle(path);
    if (group) {
        for (unsigned i = 0; group[i]; ++i) {
            char full[XU_PATH];
            if (!join(full, u->root, group[i]) ||
                mz_zip_reader_locate_file(zip, group[i], NULL, 0) < 0) return true;
            if (file_status(full) == 0) continue;
            if (!original_app(u, plan, group[i])) return true;
        }
        return false;
    }
    if (module_path(path)) {
        char folder[XU_PATH];
        int n = snprintf(folder, sizeof(folder), "%s/%.*s", u->root, (int)strlen(CONTENTS) + 16, path);
        if (n < 0 || n >= (int)sizeof(folder)) return true;
        if (file_status(folder) != 0 && !owned_module(u, plan, path, false)) return true;
        if (old && !trackable(path)) return true;
    }
    if (!old || !trackable(path)) return false;
    const char *ext = strrchr(path, '.');
    if (ext && !same_path(ext, ".nro")) return !original_app(u, plan, path);
    int i = owned_index(&plan->previous, path);
    return i < 0 || !plan->matched[i];
}

static const struct { int group; const char *path; } caches[] = {
    {CLEAN_TINFOIL, "switch/tinfoil/icons.db"},
    {CLEAN_TINFOIL, "switch/tinfoil/db/titles.US.en.json.tmp"},
    {CLEAN_XFOIL, "switch/xfoil/catalog-cache-1.json"},
    {CLEAN_XFOIL, "switch/xfoil/catalog-cache-2.json"},
    {CLEAN_XFOIL, "switch/xfoil/catalog-cache-3.json"},
    {CLEAN_XFOIL, "switch/xfoil/catalog-cache-4.json"}
};

static bool in_package(mz_zip_archive *zip, const char *path, bool module)
{
    if (!module) return mz_zip_reader_locate_file(zip, path, NULL, 0) >= 0;
    char prefix[64];
    size_t len = strlen(CONTENTS) + 17;
    memcpy(prefix, path, len);
    prefix[len] = 0;
    for (unsigned j = 0; j < mz_zip_reader_get_num_files(zip); ++j) {
        char name[256];
        if (mz_zip_reader_get_filename(zip, j, name, sizeof(name)) && below(name, prefix))
            return true;
    }
    return false;
}

static bool candidate(Update *u, CleanupPlan *plan, Entry *entries, int group,
                      const char *path, const char *hash)
{
    char full[XU_PATH];
    struct stat st;
    if (!join(full, u->root, path) || stat(full, &st) || !S_ISREG(st.st_mode) ||
        st.st_size < 0 || (uint64_t)st.st_size > MAX_BYTES) return true;
    CleanupGroup *selection = &u->cleanup[group];
    selection->paths_crc = mz_crc32(selection->paths_crc, (const unsigned char *)path, strlen(path) + 1);
    selection->count++;
    selection->bytes += (uint64_t)st.st_size;
    if (!selection->enabled)
        return !hash || remember(&plan->next, path, hash) || fail(u, "Inventario cheio.");
    if (u->files >= MAX_FILES - 1 || plan->retired >= COUNT_OF(plan->remove_sha))
        return fail(u, "Muitos arquivos para a limpeza segura.");
    Entry *e = &entries[u->files++];
    strcpy(e->path, path);
    e->had_file = 1;
    e->index = RETIRE | plan->retired;
    if (hash) strcpy(plan->remove_sha[plan->retired], hash);
    ++plan->retired;
    return true;
}

static bool plan_cleanup(Update *u, CleanupPlan *plan, mz_zip_archive *zip, Entry *entries)
{
    for (unsigned g = 0; g < CLEAN_COUNT; ++g) {
        u->cleanup[g].paths_crc = 0;
        u->cleanup[g].count = 0;
        u->cleanup[g].bytes = 0;
    }
    const Inventory *old = &plan->previous;
    for (unsigned i = 0; i < old->count; ++i) {
        const Owned *item = &old->item[i];
        bool module = module_path(item->path);
        if (!plan->matched[i]) continue;
        /* Do not retire a menu, plugin or language file independently. */
        if (bundle(item->path)) continue;
        /* Existing boot flags are intentionally skipped during a module upgrade.
         * Retain ownership only if the original flag is still unchanged. */
        if (module && in_package(zip, item->path, true)) {
            if (existing_module(u, item->path) && owned_module(u, plan, item->path, false) &&
                !remember(&plan->next, item->path, item->sha))
                return fail(u, "Inventario de modulos cheio.");
            continue;
        }
        if (!module && in_package(zip, item->path, false)) continue;
        if (module && !owned_module(u, plan, item->path, true)) continue;
        if (!candidate(u, plan, entries, module ? CLEAN_MODULES : CLEAN_ORPHANS,
                       item->path, item->sha)) return false;
    }
    for (unsigned i = 0; i < COUNT_OF(caches); ++i)
        if (!candidate(u, plan, entries, caches[i].group, caches[i].path, NULL)) return false;
    return true;
}


/* Never expand a reviewed selection at installation time. */
static bool same_cleanup(const Update *u, const CleanupGroup before[CLEAN_COUNT])
{
    for (unsigned i = 0; i < CLEAN_COUNT; ++i) {
        const CleanupGroup *now = &u->cleanup[i];
        if (now->enabled && (before[i].count != now->count || before[i].bytes != now->bytes ||
                             before[i].paths_crc != now->paths_crc)) return false;
    }
    return true;
}

/* Only attempt empty directories belonging to a successfully retired module.
 * Otherwise an empty directory can block adding the same module in a later ZIP. */
static void prune_retired_modules(const Update *u, const Entry *entries)
{
    const size_t len = strlen(CONTENTS) + 16;
    for (unsigned i = 0; i < u->files; ++i) {
        const char *name = entries[i].path;
        if (!(entries[i].index & RETIRE) || !module_path(name) ||
            same_path(name + len, "/exefs.nsp")) continue;
        char directory[XU_PATH], flags[XU_PATH];
        int n = snprintf(directory, sizeof(directory), "%s/%.*s", u->root, (int)len, name);
        if (n < 0 || n >= (int)sizeof(directory) || !join(flags, directory, "flags")) continue;
        rmdir(flags);
        rmdir(directory);
    }
}
