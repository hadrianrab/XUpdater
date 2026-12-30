/* Only files written during a verified catalog extraction are owned. Keep
 * receipts outside the Daybreak folder and never infer ownership by name. */
#define FW_SLOTS 16U
typedef struct {
    uint32_t bytes;
    char name[42], sha[65];
} FirmwareFile;

typedef struct {
    uint32_t count;
    char folder[80], archive_sha[65];
    FirmwareFile file[MAX_FILES];
} FirmwareReceipt;

typedef struct {
    char folder[80], dir[XU_PATH], stage[XU_PATH], receipt[XU_PATH];
} FirmwarePaths;

static bool firmware_digest(const char *text)
{
    return text && strlen(text) == 64 && strspn(text, "0123456789abcdefABCDEF") == 64;
}

static bool firmware_paths(const Update *u, const char *version, unsigned slot, FirmwarePaths *p)
{
    unsigned values[3];
    if (slot >= FW_SLOTS || !parse_firmware_version(version, values) || strpbrk(version, "\r\n"))
        return false;
    char name[48], relative[96];
    if (slot)
        snprintf(name, sizeof(name), "%s-xu%u", version, slot);
    else
        snprintf(name, sizeof(name), "%s", version);
    snprintf(p->folder, sizeof(p->folder), "/firmware/%s", name);
    snprintf(relative, sizeof(relative), "firmware-cache/%s.idx", name);
    if (!join(p->dir, u->root, p->folder + 1) || !join(p->receipt, u->data, relative))
        return false;
    snprintf(relative, sizeof(relative), "firmware/.%s.xu-stage", name);
    return join(p->stage, u->root, relative);
}

static int firmware_order(const void *a, const void *b)
{
    return same_path(((const FirmwareFile *)a)->name, ((const FirmwareFile *)b)->name);
}

static size_t firmware_size(const FirmwareReceipt *receipt)
{
    return offsetof(FirmwareReceipt, file) + receipt->count * sizeof(FirmwareFile);
}

static uint32_t firmware_crc(const FirmwareReceipt *receipt)
{
    return (uint32_t)mz_crc32(0, (const unsigned char *)receipt, firmware_size(receipt));
}

/* The receipt checksum guards against interrupted writes and card errors.
 * Check every filename before using any of them for cleanup. */
static FirmwareReceipt *firmware_read(const FirmwarePaths *p)
{
    if (file_status(p->receipt) != 1) return NULL;
    FILE *file = fopen(p->receipt, "rb");
    if (!file) return NULL;
    uint32_t crc;
    FirmwareReceipt *r = calloc(1, sizeof(*r));
    bool ok = r && fread(&crc, sizeof(crc), 1, file) == 1 &&
              fread(r, 1, offsetof(FirmwareReceipt, file), file) == offsetof(FirmwareReceipt, file) &&
              r->count && r->count <= MAX_FILES &&
              fread(r->file, sizeof(FirmwareFile), r->count, file) == r->count &&
              fgetc(file) == EOF && !ferror(file) && crc == firmware_crc(r) &&
              !strncmp(r->folder, p->folder, sizeof(r->folder)) &&
              !r->archive_sha[64] && firmware_digest(r->archive_sha);
    fclose(file);
    uint64_t total = 0;
    for (unsigned i = 0; ok && i < r->count; ++i) {
        FirmwareFile *f = &r->file[i];
        total += f->bytes;
        ok = f->bytes > 0 && total <= MAX_BYTES && !f->name[41] && nca_name(f->name) &&
             !f->sha[64] && firmware_digest(f->sha) &&
             (!i || firmware_order(f - 1, f) < 0);
    }
    if (ok) return r;
    free(r);
    return NULL;
}

static bool firmware_write(const FirmwarePaths *p, FirmwareReceipt *r)
{
    qsort(r->file, r->count, sizeof(FirmwareFile), firmware_order);
    for (unsigned i = 1; i < r->count; ++i)
        if (!firmware_order(&r->file[i-1], &r->file[i])) return false;
    uint32_t crc = firmware_crc(r);
    if (!parents(p->receipt) || file_status(p->receipt) != 0) return false;
    FILE *file = fopen(p->receipt, "wb");
    if (!file) return false;
    bool ok = fwrite(&crc, sizeof(crc), 1, file) == 1 && fwrite(r, firmware_size(r), 1, file) == 1;
    if (close_flushed(file) && ok) return true;
    remove(p->receipt);
    return false;
}

static bool firmware_matches(const char *path, const FirmwareFile *f, OperationProgress progress)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size == f->bytes &&
           update_sha256_matches(path, f->sha, f->bytes, f->bytes >= 4194304 ? progress : NULL);
}

static bool firmware_complete(const FirmwarePaths *p, const FirmwareReceipt *r,
                              OperationProgress progress)
{
    DIR *dir = opendir(p->dir);
    if (!dir) return false;
    unsigned count = 0;
    struct dirent *item;
    while ((item = readdir(dir))) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
        ++count;
    }
    closedir(dir);
    if (count != r->count) return false;
    for (unsigned i = 0; i < count; ++i) {
        const FirmwareFile *f = &r->file[i];
        if (progress && i % 16 == 0)
            progress("Verificando firmware", f->name, i, count);
        char path[XU_PATH];
        if (!join(path, p->dir, f->name) || !firmware_matches(path, f, progress))
            return false;
    }
    return true;
}

static bool firmware_available(const FirmwarePaths *p)
{
    return !file_status(p->dir) && !file_status(p->stage) && !file_status(p->receipt);
}

bool update_firmware_cached(Update *u, const char *version, const char *archive_sha,
                            char result[XU_PATH], OperationProgress progress)
{
    u->error[0] = u->firmware_folder[0] = result[0] = 0;
    bool available = false;
    /* Inspect alternative locations first, so an obsolete default directory
     * never triggers another download when a repaired copy already exists. */
    for (unsigned n = FW_SLOTS; n; --n) {
        FirmwarePaths p;
        if (!firmware_digest(archive_sha) || !firmware_paths(u, version, n - 1, &p))
            return fail(u, "Versão ou origem de firmware inválida.");
        if (!is_directory(p.dir)) {
            if (!available) available = firmware_available(&p);
            continue;
        }
        FirmwareReceipt *r = firmware_read(&p);
        bool ok = r && !same_path(r->archive_sha, archive_sha) && firmware_complete(&p, r, progress);
        free(r);
        if (ok) {
            strcpy(result, p.dir);
            strcpy(u->firmware_folder, p.folder);
            return true;
        }
    }
    if (!available) return fail(u, "Não há uma pasta livre para preparar o firmware. Confira /firmware no cartão.");
    return false;
}

typedef struct {
    ExtractOutput writer;
    SHA256_CTX hash;
} FirmwareOutput;

static size_t firmware_output(void *context, mz_uint64 offset, const void *data, size_t size)
{
    FirmwareOutput *out = context;
    size_t written = extract_output(&out->writer, offset, data, size);
    sha256_update(&out->hash, data, written);
    return written;
}

/* Hash the decompressed bytes during extraction, without a second SD read. */
static bool firmware_extract(mz_zip_archive *zip, unsigned index, FILE *file, FirmwareFile *f,
                             const char *description, OperationProgress progress)
{
    FirmwareOutput out = { .writer = { .file = file, .progress = progress, .total = f->bytes,
                                       .phase = "Extraindo firmware", .item = description } };
    sha256_init(&out.hash);
    bool ok = mz_zip_reader_extract_to_callback(zip, index, firmware_output, &out, 0);
    if (!close_written(file) || !ok || out.writer.written != f->bytes) return false;
    unsigned char digest[32];
    sha256_final(&out.hash, digest);
    for (unsigned i = 0; i < sizeof(digest); ++i)
        snprintf(f->sha + 2 * i, 3, "%02x", digest[i]);
    return true;
}
