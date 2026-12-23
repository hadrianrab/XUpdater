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
    bool ok;
    if (!strcmp(argv[1], "inspect")) {
        ok = update_inspect(&update, NULL);
        if (ok)
            printf("version=%s files=%u preserved=%u bytes=%llu\n", update.version, update.files,
                   update.preserved, (unsigned long long)update.bytes);
        if (ok && update.tinfoil_options)
            puts("tinfoil=backup");
    } else if (!strcmp(argv[1], "recover")) {
        ok = update_recover(&update, NULL);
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
