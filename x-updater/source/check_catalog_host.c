#include "catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END)) {
        fclose(file);
        return NULL;
    }
    long size = ftell(file);
    if (size <= 0 || size > 1024 * 1024 || fseek(file, 0, SEEK_SET)) {
        fclose(file);
        return NULL;
    }
    char *data = malloc((size_t)size + 1);
    if (data && fread(data, 1, (size_t)size, file) == (size_t)size)
        data[size] = 0;
    else {
        free(data);
        data = NULL;
    }
    fclose(file);
    return data;
}

int main(int argc, char **argv)
{
    if (argc != 4)
        return 2;
    char *json = read_file(argv[2]);
    if (!json)
        return 3;
    static Catalog list;
    unsigned direct = 0, total = 0;
    bool ok;
    if (!strcmp(argv[1], "curated")) {
        Channel channel = (Channel)atoi(argv[3]);
        ok = true;
        for (unsigned page = 1; ok && page <= 100; ++page) {
            ok = catalog_parse_curated(&list, channel, page, json);
            if (!ok)
                break;
            total += list.count;
            for (unsigned i = 0; i < list.count; ++i)
                direct += list.assets[i].size != 0;
            if (!list.next_page)
                break;
        }
    } else {
        Channel channel = (Channel)atoi(argv[1]);
        ok = catalog_parse(&list, channel, argv[3], json);
        total = list.count;
        for (unsigned i = 0; i < list.count; ++i)
            direct += list.assets[i].size != 0;
    }
    printf("ok=%d entries=%u direct=%u first=%s file=%s\n", ok, total, direct,
           list.count ? list.assets[0].release : "", list.count ? list.assets[0].name : "");
    free(json);
    return ok ? 0 : 1;
}
