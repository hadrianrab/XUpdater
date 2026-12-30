/* The old journal was a count and an array of Entry. Keep it readable for
 * rollback, but only a complete, checksummed new journal can confirm a boot.
 * Its filename is also a phase marker: pending -> awaiting -> removed.
 * Rolling back first moves awaiting back to pending so a restart can never
 * finish an interrupted restoration as a successful installation. */
#define JOURNAL_MAGIC 0x58554a32U
#define TX_PENDING "transaction/pending"
#define TX_AWAITING "transaction/awaiting"

enum { BOOT_PACKAGE, BOOT_ROMFS, BOOT_FUSEE, BOOT_SEPT, BOOT_HEKATE, BOOT_PAYLOAD,
       BOOT_INVENTORY, BOOT_VERSION, BOOT_COUNT };
static const char *const boot_path[BOOT_COUNT] = {
    "atmosphere/package3", "atmosphere/stratosphere.romfs", "atmosphere/fusee-secondary.bin",
    "sept/payload.bin", "bootloader/update.bin", "payload.bin", INVENTORY, VERSION_FILE
};

typedef struct {
    uint32_t magic, count;
    char expected[BOOT_COUNT][65];
    char previous[BOOT_HEKATE][65];
    char version[32], package[256], digest[65], helper[65];
    uint32_t crc;
} BootJournal;

static bool tx_sync(void)
{
#ifdef __SWITCH__
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    return true;
#endif
}

static bool boot_artifacts(const Update *u)
{
    static const char *const names[] = {
        "atmosphere/package3.aio", "atmosphere/stratosphere.romfs.aio",
        "atmosphere/fusee-secondary.bin.aio", "sept/payload.bin.aio",
        "atmosphere/package3.xup.bak", "atmosphere/stratosphere.romfs.xup.bak",
        "atmosphere/fusee-secondary.bin.xup.bak", "sept/payload.bin.xup.bak",
        "payload.bin.aio", "payload.bin.xup.tmp", "payload.bin.xup.old", "payload.bin.xup.bak"
    };
    for (size_t i = 0; i < COUNT_OF(names); ++i) {
        char path[XU_PATH];
        if (!join(path, u->root, names[i]) || file_status(path) != 0) return true;
    }
    return false;
}

bool update_pending(const Update *u)
{
    char pending[XU_PATH], awaiting[XU_PATH];
    return !join(pending, u->data, TX_PENDING) || file_status(pending) != 0 ||
           !join(awaiting, u->data, TX_AWAITING) || file_status(awaiting) != 0 ||
           boot_artifacts(u);
}

static uint32_t journal_crc(const BootJournal *j, const Entry *entries)
{
    mz_ulong crc = mz_crc32(0, (const unsigned char *)j, offsetof(BootJournal, crc));
    return mz_crc32(crc, (const unsigned char *)entries, j->count * sizeof(*entries));
}

static bool save_journal(Update *u, const Entry *entries, const char *path, OperationProgress progress)
{
    BootJournal j = { .magic = JOURNAL_MAGIC, .count = u->files };
    strcpy(j.version, u->version);
    size_t prefix = strlen(u->data);
    if (starts(u->package, u->data) && u->package[prefix] == '/' &&
        safe_path(u->package + prefix + 1)) {
        strcpy(j.package, u->package + prefix + 1);
        strcpy(j.digest, u->verified_hash);
    }
    for (unsigned i = 0; i < u->files; ++i) {
        const Entry *e = &entries[i];
        for (unsigned k = 0; k < BOOT_COUNT; ++k) {
            if (strcmp(e->path, boot_path[k])) continue;
            char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
            if (!transaction_paths(u, e, dest, stage, backup) ||
                !file_sha(e->index & ENTRY_UNCHANGED ? dest : stage, j.expected[k], MAX_BYTES, NULL))
                return false;
            /* The early boot helper can replace several live files before
             * another one fails. Keep a verified copy until the next launch. */
            if (k < BOOT_HEKATE && e->had_file && !(e->index & ENTRY_UNCHANGED)) {
                if (!parents(backup) || !file_sha(dest, j.previous[k], MAX_BYTES, NULL) ||
                    !copy_file(dest, backup, progress, e->path) ||
                    !update_sha256_matches(backup, j.previous[k], MAX_BYTES, NULL))
                    return false;
            }
        }
    }
    if (!j.expected[BOOT_PAYLOAD][0]) {
        char payload[XU_PATH];
        if (!join(payload, u->root, "payload.bin") ||
            (file_status(payload) && !file_sha(payload, j.expected[BOOT_PAYLOAD], MAX_BYTES, NULL)))
            return false;
    }
    /* On Mariko the root payload temporarily contains the bundled helper. */
    if (file_status("romfs:/app_rcm.bin") == 1 &&
        !file_sha("romfs:/app_rcm.bin", j.helper, MAX_BYTES, NULL))
        return false;
    j.crc = journal_crc(&j, entries);
    FILE *file = fopen(path, "wb");
    if (!file) return false;
    bool ok = fwrite(&j, sizeof j, 1, file) == 1 &&
              fwrite(entries, sizeof(*entries), j.count, file) == j.count;
    return close_flushed(file) && ok && tx_sync();
}

/* Read the entire journal before touching the SD. A missing record never
 * establishes ownership of loose .aio files or of another tool's backups. */
static bool load_journal(Update *u, BootJournal *j, Entry **entries, bool *awaiting)
{
    char pending[XU_PATH], ready[XU_PATH];
    u->can_restore = false;
    if (!join(pending, u->data, TX_PENDING) || !join(ready, u->data, TX_AWAITING))
        return fail(u, "Caminho da recuperação inválido.");
    int p = file_status(pending), r = file_status(ready);
    if (p == 0 && r == 0)
        return fail(u, "Arquivos de inicialização pendentes sem registro do X Updater. Preserve o microSD.");
    if (p < 0 || r < 0 || p == r)
        return fail(u, "Registro de recuperação inacessível ou ambíguo. Preserve a pasta transaction.");
    *awaiting = r == 1;
    FILE *file = fopen(*awaiting ? ready : pending, "rb");
    uint32_t first = 0;
    bool ok = file && fread(&first, sizeof(first), 1, file) == 1;
    if (ok && first == JOURNAL_MAGIC)
        ok = fseek(file, 0, SEEK_SET) == 0 && fread(j, sizeof(*j), 1, file) == 1;
    else if (ok && !*awaiting)
        j->count = first; /* Legacy rollback only. */
    else
        ok = false;
    if (ok && j->count && j->count <= MAX_FILES)
        *entries = calloc(j->count, sizeof(**entries));
    ok = ok && *entries && fread(*entries, sizeof(**entries), j->count, file) == j->count &&
         fgetc(file) == EOF && !ferror(file);
    if (file) fclose(file);
    if (ok && j->magic) {
        unsigned parts[5];
        ok = j->magic == JOURNAL_MAGIC && j->crc == journal_crc(j, *entries) &&
             memchr(j->version, 0, sizeof j->version) && indicax_parse(j->version, parts) &&
             memchr(j->package, 0, sizeof j->package) && !j->digest[64] && !j->helper[64];
        for (unsigned i = 0; ok && i < BOOT_COUNT; ++i)
            ok = !j->expected[i][64] && (i >= BOOT_HEKATE || !j->previous[i][64]);
    }
    for (unsigned i = 0; ok && i < j->count; ++i) {
        const Entry *e = &(*entries)[i];
        ok = memchr(e->path, 0, sizeof e->path) && safe_path(e->path) && e->had_file <= 1 &&
             (managed(e->path) || (e->index == RECEIPT && !strcmp(e->path, INVENTORY)));
    }
    if (!ok) {
        free(*entries);
        *entries = NULL;
        return fail(u, "Registro de recuperação incompleto. Preserve a pasta transaction.");
    }
    u->can_restore = true;
    return true;
}

/* Remove a pre-boot artifact only when this transaction identified its bytes. */
static bool remove_owned(const char *path, const char *sha)
{
    int exists = file_status(path);
    return !exists || (exists == 1 && *sha && update_sha256_matches(path, sha, MAX_BYTES, NULL) &&
                       remove(path) == 0);
}

static bool recover_handoff(const Update *u, const BootJournal *j)
{
    char path[XU_PATH], live[XU_PATH], old[XU_PATH];
    if (!join(live, u->root, "payload.bin") || !join(old, u->root, "payload.bin.xup.old"))
        return false;
    if (file_status(old) != 0) {
        const char *sha = j->expected[BOOT_PAYLOAD];
        if (!*sha || !update_sha256_matches(old, sha, MAX_BYTES, NULL))
            return false;
        if (update_sha256_matches(live, sha, MAX_BYTES, NULL)) {
            if (remove(old)) return false;
        } else if ((!remove_owned(live, j->helper) && !remove_owned(live, j->expected[BOOT_HEKATE])) ||
                   rename(old, live)) {
            return false;
        }
    }
    if (join(path, u->root, "payload.bin.aio") && file_status(path) == 1 &&
        !j->expected[BOOT_PAYLOAD][0] && file_status(live) == 1 &&
        !remove_owned(live, j->helper)) return false;
    return join(path, u->root, "payload.bin.aio") && remove_owned(path, j->expected[BOOT_HEKATE]) &&
           join(path, u->root, "payload.bin.xup.tmp") && remove_owned(path, j->helper) &&
           join(path, u->root, "payload.bin.xup.bak") && remove_owned(path, j->helper);
}

/* Unlike a normal install, pre-boot changed the live file outside the running
 * updater. Keep the current file in stage until the old copy is back in place. */
static bool recover_boot_file(const Update *u, const BootJournal *j, const Entry *entry,
                              const char *dest, const char *stage, const char *backup)
{
    char aio[XU_PATH], bak[XU_PATH];
    if (snprintf(aio, sizeof aio, "%s.aio", dest) >= (int)sizeof aio ||
        snprintf(bak, sizeof bak, "%s.xup.bak", dest) >= (int)sizeof bak)
        return false;
    if (!j->magic) {
        /* Legacy journals had no copy of the previous Atmosphère. */
        int status = file_status(aio);
        return !status || (status == 1 && !file_status(stage) && !remove(aio));
    }
    unsigned k = 0;
    while (k < BOOT_HEKATE && strcmp(entry->path, boot_path[k])) ++k;
    if (k == BOOT_HEKATE) return false;
    const char *previous = j->previous[k], *expected = j->expected[k];
    int live = file_status(dest);
    if (live < 0 || !remove_owned(aio, expected)) return false;
    if (entry->had_file && live && update_sha256_matches(dest, previous, MAX_BYTES, NULL))
        return remove_owned(bak, previous);
    if (entry->had_file && !update_sha256_matches(backup, previous, MAX_BYTES, NULL))
        return false;
    /* Never discard unexpected data, including a partial copy left by a
     * failed handoff. The rescue directory survives transaction cleanup. */
    char rescue[XU_PATH];
    const char *saved = stage;
    if (live && !update_sha256_matches(dest, expected, MAX_BYTES, NULL)) {
        for (unsigned slot = 0; ; ++slot) {
            if (slot == 100) return false;
            int n = snprintf(rescue, sizeof rescue, "%s/recovery/%u/%s", u->data, slot, entry->path);
            if (n < 0 || n >= (int)sizeof rescue || file_status(rescue) < 0) return false;
            if (!file_status(rescue)) break;
        }
        saved = rescue;
    }
    if (live && (file_status(saved) || !parents(saved) || rename(dest, saved))) return false;
    if (entry->had_file && rename(backup, dest)) {
        if (live) rename(saved, dest);
        return false;
    }
    if (!tx_sync()) return false;
    return remove_owned(bak, previous);
}

static bool recover_entry(Update *u, const BootJournal *j, const Entry *entry, OperationProgress progress)
{
    if (entry->index & ENTRY_UNCHANGED) return true;
    char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
    if (!transaction_paths(u, entry, dest, stage, backup))
        return false;
    if (deferred_atmosphere(entry->path))
        return recover_boot_file(u, j, entry, dest, stage, backup);
    int saved = file_status(backup), live = file_status(dest), prepared = file_status(stage);
    if (saved < 0 || live < 0 || prepared < 0)
        return false;
    if (saved)
        return (!live || remove(dest) == 0) && update_move_file(backup, dest, progress, entry->path);
    if (!entry->had_file && live && !prepared)
        return remove(dest) == 0;
    return !entry->had_file || live;
}

bool update_recover(Update *u, OperationProgress progress)
{
    u->error[0] = 0;
    if (!update_pending(u)) return true;
    BootJournal j = {0};
    Entry *entries = NULL;
    bool awaiting;
    if (!load_journal(u, &j, &entries, &awaiting)) return false;
    char pending[XU_PATH], ready[XU_PATH], tree[XU_PATH];
    bool ok = join(pending, u->data, TX_PENDING) && join(ready, u->data, TX_AWAITING) &&
              join(tree, u->data, "transaction");
    if (ok && awaiting)
        ok = rename(ready, pending) == 0 && tx_sync();
    if (ok && j.magic) ok = recover_handoff(u, &j);
    for (unsigned i = j.count; ok && i > 0; --i) {
        const Entry *entry = &entries[i - 1];
        if (progress)
            progress("Restaurando arquivos", entry->path, j.count - i + 1, j.count);
        ok = recover_entry(u, &j, entry, progress);
    }
    free(entries);
    if (!ok || boot_artifacts(u) || !tx_sync())
        return fail(u, "Restauração incompleta. Preserve o microSD e a pasta transaction.");
    if (remove(pending) || !tx_sync())
        return fail(u, "Arquivos restaurados. Tente concluir a recuperação.");
    clear_tree(tree);
    u->can_restore = false;
    return true;
}

bool update_cancel_preboot(Update *u)
{
    return update_recover(u, NULL);
}

static bool publish_marker(Update *u, const Entry *entry, const char *sha)
{
    char dest[XU_PATH], stage[XU_PATH], backup[XU_PATH];
    if (!transaction_paths(u, entry, dest, stage, backup)) return false;
    int prepared = file_status(stage);
    if (!prepared) return update_sha256_matches(dest, sha, MAX_BYTES, NULL);
    if (prepared < 0 || !update_sha256_matches(stage, sha, MAX_BYTES, NULL)) return false;
    int saved = file_status(backup);
    if (saved < 0 || (!entry->had_file && saved)) return false;
    if (entry->had_file && !saved && (!parents(backup) || rename(dest, backup))) return false;
    return !file_status(dest) && !rename(stage, dest);
}

static void cleanup_zip(Update *u, const BootJournal *j, OperationProgress progress)
{
    char zip[XU_PATH];
    if (!*j->package || !safe_path(j->package) ||
        (strcmp(j->package, "IndicaX.zip") && strcmp(j->package, "remoto.zip") &&
         !starts(j->package, "downloads/indicax/")) ||
        !join(zip, u->data, j->package) ||
        !update_sha256_matches(zip, j->digest, MAX_BYTES, progress) || remove(zip))
        return;
    if (!strcmp(j->package, "IndicaX.zip")) {
        FILE *file = fopen(u->hash_file, "rb");
        char digest[65];
        bool match = file && fgets(digest, sizeof digest, file) && !same_path(digest, j->digest);
        if (file) fclose(file);
        if (match) remove(u->hash_file);
    }
}

bool update_finish_preboot(Update *u, OperationProgress progress)
{
    u->error[0] = 0;
    u->can_restore = false;
    if (!update_pending(u)) return true;
    BootJournal j = {0};
    Entry *entries = NULL;
    bool awaiting;
    if (!load_journal(u, &j, &entries, &awaiting)) return false;
    char tree[XU_PATH], ready[XU_PATH];
    bool ok = awaiting && !boot_artifacts(u) && join(tree, u->data, "transaction") &&
              join(ready, u->data, TX_AWAITING);
    for (unsigned k = 0; ok && k < BOOT_INVENTORY; ++k) {
        if (!j.expected[k][0]) continue;
        char dest[XU_PATH];
        ok = join(dest, u->root, boot_path[k]) &&
             update_sha256_matches(dest, j.expected[k], MAX_BYTES, progress);
    }
    /* Version always goes last. A power loss between the two renames is
     * recoverable: publish_marker recognizes an already published marker. */
    for (unsigned k = BOOT_INVENTORY; ok && k <= BOOT_VERSION; ++k) {
        unsigned i = 0;
        while (i < j.count && strcmp(entries[i].path, boot_path[k])) ++i;
        ok = i < j.count && publish_marker(u, &entries[i], j.expected[k]);
        if (ok && progress)
            progress("Aplicando arquivos", boot_path[k], k - BOOT_INVENTORY + 1, 2);
    }
    if (ok) ok = tx_sync() && remove(ready) == 0 && tx_sync();
    if (ok) {
        strcpy(u->installed, j.version);
        u->can_restore = false;
        u->files = j.count;
        prune_retired_modules(u, entries);
        clear_tree(tree);
        cleanup_zip(u, &j, progress);
        commit_sd();
    }
    free(entries);
    return ok || fail(u, "O pacote não foi confirmado. Restaure os arquivos anteriores antes de atualizar.");
}
