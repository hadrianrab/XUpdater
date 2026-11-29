/*
 * The reboot handoff follows the GPL-2.0 implementation used by AIO Switch
 * Updater. See third_party/aiosu-rcm/LICENSE and SOURCE-NOTICE.md.
 */
#include "reboot_payload.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#define HELPER_PATH "romfs:/app_rcm.bin"
#define HELPER_LIMIT 0x24000
#define MARIKO_NEXT_PAYLOAD "/payload.bin.aio"
#define MARIKO_HELPER_PATH "/payload.bin"
#define MARIKO_HELPER_TEMP "/payload.bin.xup.tmp"
#define MARIKO_HELPER_BACKUP "/payload.bin.xup.old"

static bool read_helper(unsigned char *buffer, size_t capacity, size_t *size)
{
    FILE *file = fopen(HELPER_PATH, "rb");
    if (!file)
        return false;
    bool ok = fseek(file, 0, SEEK_END) == 0;
    long length = ok ? ftell(file) : -1;
    ok = ok && length > 0 && (unsigned long)length <= capacity &&
         fseek(file, 0, SEEK_SET) == 0 && fread(buffer, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (ok)
        *size = (size_t)length;
    return ok;
}

static bool copy_payload(const char *source, const char *destination)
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
    unsigned char buffer[64 * 1024];
    bool ok = true;
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), input)) != 0) {
        if (fwrite(buffer, 1, count, output) != count) {
            ok = false;
            break;
        }
    }
    ok = ok && !ferror(input) && fflush(output) == 0;
    fclose(input);
    ok = fclose(output) == 0 && ok;
    if (!ok)
        remove(destination);
    return ok;
}

static bool path_exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

static bool handoff_error(char *error, size_t error_size, const char *stage, Result result)
{
    if (error && error_size)
        snprintf(error, error_size, "%s (erro 0x%08lX).", stage, (unsigned long)result);
    return false;
}

static bool reboot_to_rcm_helper(const void *payload, size_t size, char *error, size_t error_size)
{
    Handle handle = INVALID_HANDLE;
    Service service = {0};
    Result result = spsmInitialize();
    if (R_FAILED(result))
        return handoff_error(error, error_size, "Não foi possível iniciar o serviço de energia", result);
    smExit();
    result = svcConnectToNamedPort(&handle, "bpc:ams");
    if (R_SUCCEEDED(result)) {
        serviceCreate(&service, handle);
        result = serviceDispatch(&service, 65001,
                                 .buffer_attrs = {SfBufferAttr_In | SfBufferAttr_HipcMapAlias},
                                 .buffers = {{payload, size}}, );
        serviceClose(&service);
    }
    if (R_FAILED(result))
        return handoff_error(error, error_size, "Atmosphère não aceitou o payload auxiliar", result);
    result = spsmShutdown(true);
    if (R_FAILED(result))
        return handoff_error(error, error_size, "Não foi possível solicitar o reinício", result);
    splExit();
    return true;
}

static bool fail_handoff(char *error, size_t error_size, const char *message)
{
    if (error && error_size)
        snprintf(error, error_size, "%s", message);
    return false;
}

static bool restore_mariko_payload(bool had_payload)
{
    bool ok = true;
    if (had_payload) {
        if (remove("sdmc:" MARIKO_HELPER_PATH) != 0 && errno != ENOENT)
            ok = false;
        if (rename("sdmc:" MARIKO_HELPER_BACKUP, "sdmc:" MARIKO_HELPER_PATH) != 0)
            ok = false;
    } else {
        if (remove("sdmc:" MARIKO_HELPER_PATH) != 0 && errno != ENOENT)
            ok = false;
    }
    if (remove("sdmc:" MARIKO_NEXT_PAYLOAD) != 0 && errno != ENOENT)
        ok = false;
    if (remove("sdmc:" MARIKO_HELPER_TEMP) != 0 && errno != ENOENT)
        ok = false;
    return R_SUCCEEDED(fsdevCommitDevice("sdmc")) && ok;
}

bool updater_reboot_with_helper(char *error, size_t error_size)
{
#ifdef __SWITCH__
    if (error && error_size)
        error[0] = 0;
    unsigned char helper[HELPER_LIMIT] = {0};
    size_t helper_size = 0;
    if (!read_helper(helper, sizeof(helper), &helper_size))
        return fail_handoff(error, error_size, "O helper de atualização está ausente ou inválido no aplicativo.");

    SetSysProductModel model;
    Result model_result = setsysInitialize();
    if (R_FAILED(model_result))
        return handoff_error(error, error_size, "Não foi possível identificar o modelo do console", model_result);
    model_result = setsysGetProductModel(&model);
    setsysExit();
    if (R_FAILED(model_result))
        return handoff_error(error, error_size, "Não foi possível identificar o modelo do console", model_result);

    if (model == SetSysProductModel_Nx || model == SetSysProductModel_Copper)
        return reboot_to_rcm_helper(helper, sizeof(helper), error, error_size);

    const char *next_payload = NULL;
    if (path_exists("sdmc:/bootloader/update.bin"))
        next_payload = "sdmc:/bootloader/update.bin";
    else if (path_exists("sdmc:/atmosphere/reboot_payload.bin"))
        next_payload = "sdmc:/atmosphere/reboot_payload.bin";
    if (!next_payload)
        return fail_handoff(error, error_size,
                            "Não achei bootloader/update.bin nem atmosphere/reboot_payload.bin no SD.");
    if (!copy_payload(next_payload, "sdmc:" MARIKO_NEXT_PAYLOAD) ||
        !copy_payload(HELPER_PATH, "sdmc:" MARIKO_HELPER_TEMP)) {
        remove("sdmc:" MARIKO_NEXT_PAYLOAD);
        remove("sdmc:" MARIKO_HELPER_TEMP);
        return fail_handoff(error, error_size, "Não foi possível preparar o payload auxiliar no SD.");
    }
    if (path_exists("sdmc:" MARIKO_HELPER_BACKUP)) {
        remove("sdmc:" MARIKO_NEXT_PAYLOAD);
        remove("sdmc:" MARIKO_HELPER_TEMP);
        return fail_handoff(error, error_size,
                            "Há um backup anterior payload.bin.xup.old; preserve-o e resolva a recuperação antes de tentar novamente.");
    }
    bool had_payload = path_exists("sdmc:" MARIKO_HELPER_PATH);
    if ((had_payload && rename("sdmc:" MARIKO_HELPER_PATH, "sdmc:" MARIKO_HELPER_BACKUP) != 0) ||
        rename("sdmc:" MARIKO_HELPER_TEMP, "sdmc:" MARIKO_HELPER_PATH) != 0) {
        bool restored = !had_payload || rename("sdmc:" MARIKO_HELPER_BACKUP, "sdmc:" MARIKO_HELPER_PATH) == 0;
        remove("sdmc:" MARIKO_NEXT_PAYLOAD);
        remove("sdmc:" MARIKO_HELPER_TEMP);
        Result committed = fsdevCommitDevice("sdmc");
        if (!restored || R_FAILED(committed))
            return fail_handoff(error, error_size, "Falha ao instalar ou restaurar payload.bin. Preserve o microSD.");
        return fail_handoff(error, error_size, "Não foi possível instalar o helper como payload.bin.");
    }
    Result committed = fsdevCommitDevice("sdmc");
    if (R_FAILED(committed)) {
        if (!restore_mariko_payload(had_payload))
            return fail_handoff(error, error_size, "Falha ao sincronizar e restaurar payload.bin. Preserve o microSD.");
        return handoff_error(error, error_size, "Falha ao sincronizar os arquivos do payload auxiliar", committed);
    }
    Result power_result = spsmInitialize();
    if (R_FAILED(power_result)) {
        if (!restore_mariko_payload(had_payload))
            return fail_handoff(error, error_size, "Falha ao restaurar payload.bin depois de erro no serviço de energia. Preserve o microSD.");
        return handoff_error(error, error_size, "Não foi possível iniciar o serviço de energia", power_result);
    }
    power_result = spsmShutdown(true);
    if (R_FAILED(power_result)) {
        if (!restore_mariko_payload(had_payload))
            return fail_handoff(error, error_size, "Falha ao restaurar payload.bin depois do erro de reinício. Preserve o microSD.");
        return handoff_error(error, error_size, "Não foi possível solicitar o reinício", power_result);
    }
    return true;
#else
    (void)error;
    (void)error_size;
    return false;
#endif
}
