#include "update.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void interrupt_when_applying(const char *phase, const char *item,
                                    uint64_t step, uint64_t total)
{
    (void)total;
    const char *target = getenv("XU_TEST_INTERRUPT_AFTER");
    if (!strcmp(phase, "Aplicando arquivos") && (target ? !strcmp(item, target) : step == 18))
        exit(7);
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    Update update;
    if (!update_open(&update, argv[2]))
        return 3;
    if (!strcmp(argv[1], "install") || !strcmp(argv[1], "interrupt")) {
        if (!update_inspect(&update, NULL)) {
            fprintf(stderr, "%s\n", update.error);
            return 1;
        }
        if (getenv("XU_TEST_STALE_REVIEW"))
            update.cleanup[CLEAN_ORPHANS].paths_crc ^= 1;
    }
    const char *options = getenv("XU_TEST_CLEANUP");
    if (options && strlen(options) == CLEAN_COUNT)
        for (unsigned i = 0; i < CLEAN_COUNT; ++i)
            update.cleanup[i].enabled = options[i] == '1';
    bool ok;
    if (!strcmp(argv[1], "inspect")) {
        ok = update_inspect(&update, NULL);
        if (ok)
            printf("version=%s files=%u preserved=%u bytes=%llu\n", update.version, update.files,
                   update.preserved, (unsigned long long)update.bytes);
        if (ok)
            for (unsigned i = 0; i < CLEAN_COUNT; ++i)
                printf("cleanup[%u]=%d files=%u bytes=%llu\n", i, update.cleanup[i].enabled,
                       update.cleanup[i].count, (unsigned long long)update.cleanup[i].bytes);
        if (ok && update.seed_titles)
            puts("tinfoil_titles=seed");
        if (ok && update.tinfoil != TF_NONE)
            printf("tinfoil=%s\n", update.tinfoil == TF_ADD ? "installer" :
                   update.tinfoil == TF_REPLACE_APPLET ? "replace-applet" :
                   update.tinfoil == TF_REPLACE_INSTALLER ? "replace-installer" :
                   update.tinfoil == TF_CURRENT ? "current" : "preserve");
    } else if (!strcmp(argv[1], "partials")) {
        const char *partial = getenv("XU_TEST_PARTIAL");
        if (partial) update_note_partial(partial, true);
        update_cleanup_stale_partials(&update);
        ok = true;
    } else if (!strcmp(argv[1], "recover")) {
        ok = update_recover(&update, NULL);
    } else if (!strcmp(argv[1], "finish")) {
        ok = update_finish_preboot(&update, getenv("XU_TEST_INTERRUPT_AFTER") ? interrupt_when_applying : NULL);
    } else if (!strcmp(argv[1], "cancel")) {
        ok = update_cancel_preboot(&update);
    } else if (!strcmp(argv[1], "install")) {
        ok = update_install(&update, NULL);
    } else if (!strcmp(argv[1], "interrupt")) {
        ok = update_install(&update, interrupt_when_applying);
    } else {
        return 2;
    }
    if (!ok)
        fprintf(stderr, "%s\n", update.error);
    return ok ? 0 : 1;
}
