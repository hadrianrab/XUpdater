#include "update.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    Update u;
    char result[XU_PATH];
    if (argc != 6 || !update_open(&u, argv[1])) return 2;
    const char *mode = argv[2], *version = argv[3], *sha = argv[4];
    if (!strcmp(mode, "clean")) {
        update_cleanup_completed_firmware(&u, NULL);
        return 0;
    }
    if (!strcmp(mode, "cancel")) return !update_cancel_firmware_pending(&u);
    bool ok = update_firmware_cached(&u, version, sha, result, NULL);
    if (!ok && !u.error[0] && !strcmp(mode, "prepare"))
        ok = update_sha256_matches(argv[5], sha, DOWNLOAD_LIMIT, NULL) &&
             update_prepare_firmware(&u, argv[5], version, sha, result, NULL);
    if (ok && !strcmp(mode, "mark"))
        ok = update_mark_firmware_pending(&u, version);
    if (!ok) {
        puts(u.error);
        return 1;
    }
    if (strncmp(result, u.root, strlen(u.root)) ||
        strcmp(result + strlen(u.root), u.firmware_folder)) return 2;
    puts(u.firmware_folder);
    return 0;
}
