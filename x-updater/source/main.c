#include "ui.h"
#include "indicax.h"
#include "reboot_payload.h"
#include <stdio.h>
#include <string.h>
#include <switch.h>

static Framebuffer display;
static Update update;
static Catalog catalog;
static UiSystemStatus system_status;
static UiView view = { .update = &update, .catalog = &catalog,
                       .system_status = &system_status };
static UiScreen back_to;
static u64 last_progress_frame;
static u64 last_operation_tick;
static uint64_t last_operation_step;
static uint64_t operation_speed;
static char last_operation_item[320];
static char last_operation_phase[64];
static char firmware_compatibility_detail[160];
static char firmware_ready_detail[768];
static bool exit_after_handoff;
static u64 nav_direction;
static u64 nav_last_tick;
static bool nav_repeating;

static void draw(void)
{
    u32 stride;
    uint32_t *pixels = framebufferBegin(&display, &stride);
    ui_render(pixels, stride / sizeof(*pixels), &view);
    framebufferEnd(&display);
}

static void show(UiScreen screen, const char *title, const char *detail)
{
    view.screen = screen;
    view.title = title;
    view.detail = detail;
    view.phase = NULL;
    view.transfer = false;
    view.byte_progress = false;
    last_operation_phase[0] = 0;
    last_operation_item[0] = 0;
    operation_speed = 0;
    draw();
}

static void operation_progress(const char *phase, const char *item, uint64_t step, uint64_t total)
{
    if (!strcmp(phase, "Conferindo compatibilidade Atmosphère"))
        snprintf(firmware_compatibility_detail, sizeof(firmware_compatibility_detail), "%s", item ? item : "");
    if (total && step > total)
        step = total;
    u64 now = armGetSystemTick();
    bool same_operation = !strcmp(last_operation_phase, phase) &&
                          !strcmp(last_operation_item, item ? item : "");
    if (!same_operation) {
        operation_speed = 0;
        last_operation_step = step;
        last_operation_tick = now;
        snprintf(last_operation_phase, sizeof(last_operation_phase), "%s", phase);
        snprintf(last_operation_item, sizeof(last_operation_item), "%s", item ? item : "");
    } else if (step >= last_operation_step) {
        uint64_t elapsed = armTicksToNs(now - last_operation_tick);
        if (elapsed >= 500000000ULL) {
            uint64_t instant = (step - last_operation_step) * 1000000000ULL / elapsed;
            operation_speed = operation_speed ? (operation_speed * 3 + instant) / 4 : instant;
            last_operation_step = step;
            last_operation_tick = now;
        }
    }
    view.phase = phase;
    view.detail = item;
    view.step = step;
    view.total = total;
    view.transfer = false;
    view.byte_progress = !strcmp(phase, "Verificando SHA-256") ||
                         !strcmp(phase, "Extraindo arquivo") ||
                         !strcmp(phase, "Extraindo firmware") ||
                         !strcmp(phase, "Copiando arquivo");
    view.transfer_speed = operation_speed;
    bool timely = armTicksToNs(now - last_progress_frame) >= 300000000ULL;
    if (!same_operation || !total || step == total || timely) {
        last_progress_frame = now;
        draw();
    }
}

static void download_progress(uint64_t now, uint64_t total, uint64_t speed)
{
    u64 tick = armGetSystemTick();
    if (view.transfer && view.step == now && view.total == total &&
        armTicksToNs(tick - last_progress_frame) < 500000000ULL)
        return;
    view.phase = "Baixando";
    view.step = now;
    view.total = total;
    view.transfer_speed = speed;
    view.transfer = true;
    view.byte_progress = false;
    last_progress_frame = tick;
    draw();
}

static void message(const char *title, const char *detail, UiScreen target)
{
    back_to = target;
    show(UI_MESSAGE, title, detail);
}

static void refresh_system_status(void)
{
    memset(&system_status, 0, sizeof(system_status));
    u32 hos = hosversionGet();
    if (hos)
        snprintf(system_status.firmware, sizeof(system_status.firmware), "%u.%u.%u",
                 HOSVER_MAJOR(hos), HOSVER_MINOR(hos), HOSVER_MICRO(hos));
    else
        snprintf(system_status.firmware, sizeof(system_status.firmware), "Não detectado");

    unsigned package[5];
    if (indicax_parse(update.installed, package) && package[0] == 1 && strchr(update.installed, '-'))
        snprintf(system_status.package_firmware, sizeof(system_status.package_firmware),
                 "%u.%u.%u", package[1], package[2], package[3]);
    else
        snprintf(system_status.package_firmware, sizeof(system_status.package_firmware), "Não identificado");

    snprintf(system_status.atmosphere, sizeof(system_status.atmosphere), "Não detectado");
    snprintf(system_status.firmware_limit, sizeof(system_status.firmware_limit), "Não informado");
    if (R_SUCCEEDED(splInitialize())) {
        u64 ams = 0, supported = 0;
        Result ams_rc = splGetConfig((SplConfigItem)65000, &ams);
        Result support_rc = splGetConfig((SplConfigItem)65011, &supported);
        splExit();
        if (R_SUCCEEDED(ams_rc))
            snprintf(system_status.atmosphere, sizeof(system_status.atmosphere), "%u.%u.%u",
                     (unsigned)((ams >> 56) & 0xFF), (unsigned)((ams >> 48) & 0xFF),
                     (unsigned)((ams >> 40) & 0xFF));
        if (R_SUCCEEDED(support_rc) && supported)
            snprintf(system_status.firmware_limit, sizeof(system_status.firmware_limit), "%u.%u.%u",
                     (unsigned)((supported >> 24) & 0xFF), (unsigned)((supported >> 16) & 0xFF),
                     (unsigned)((supported >> 8) & 0xFF));
    }
    snprintf(system_status.mode, sizeof(system_status.mode), "%s",
             hosversionIsAtmosphere() ? "Atmosphère ativo" : "Sistema original");
    uint64_t free_bytes = 0;
    if (update_free_space(&free_bytes))
        snprintf(system_status.free_space, sizeof(system_status.free_space), "%llu MiB",
                 (unsigned long long)(free_bytes / (1024U * 1024U)));
    else
        snprintf(system_status.free_space, sizeof(system_status.free_space), "Não disponível");
}

static void menu(void)
{
    show(UI_HOME, NULL, NULL);
}

static void home(void)
{
    if (!update_open(&update, "sdmc:")) {
        show(UI_RECOVERY, "Não foi possível abrir o microSD", update.error);
        return;
    }
    if (update_pending(&update)) {
        show(UI_BUSY, "Conferindo a atualização do IndicaX", "Verificando os arquivos de inicialização.");
        appletLockExit();
        bool confirmed = update_finish_preboot(&update, operation_progress);
        appletUnlockExit();
        if (!confirmed) {
            show(UI_RECOVERY, "Atualização pendente", update.error);
            return;
        }
    }
    if (!catalog_finish_app_restart(&update)) {
        message("Nova versão ativa pelo arquivo de recuperação", update.error, UI_STATUS);
        return;
    }
    update_cleanup_stale_partials(&update);
    show(UI_BUSY, "Conferindo o firmware", NULL);
    update_cleanup_completed_firmware(&update, operation_progress);
    refresh_system_status();
    show(UI_STATUS, NULL, NULL);
}

static void files(void)
{
    show(UI_FILES, NULL, NULL);
}

static void app_prompt(void)
{
    show(UI_APP_UPDATE, "Nova versão do X Updater",
         "Baixe e instale a atualização; depois pressione A para abrir a versão nova.");
}

static void open_channel(unsigned page)
{
    show(UI_BUSY, "Consultando o catálogo", NULL);
    if (!catalog_load(&update, &catalog, (Channel)view.channel, page)) {
        message("Falha ao abrir o catálogo", update.error, UI_HOME);
    } else if (view.channel == CAT_APP) {
        if (catalog.count)
            app_prompt();
        else
            message("Você já tem a versão mais recente", NULL, UI_HOME);
    } else {
        view.selected = 0;
        files();
    }
}

static void review(UiScreen target)
{
    back_to = target;
    IndicaXStatus status = indicax_status(update.installed, update.version);
    show(UI_REVIEW, status == INDICAX_CURRENT ? "Reinstalar o IndicaX" :
                    status == INDICAX_UPDATE ? "Revisar atualização do IndicaX" :
                                               "Revisar instalação do IndicaX", NULL);
}

static void download_selected(Channel type, unsigned index)
{
    if (type == CAT_INDICAX &&
        indicax_status(update.installed, catalog.assets[index].release) == INDICAX_OLDER)
        return;
    char result[XU_PATH] = {0};
    static char title[96];
    const char *action = type == CAT_INDICAX ? "pacote IndicaX" :
                         type == CAT_FIRMWARE ? "e preparando firmware" :
                         type == CAT_MODS ? "modificacao" :
                         type == CAT_TRANSLATIONS ? "traducao" : "atualizacao do X Updater";
    if (type == CAT_FIRMWARE) {
        firmware_compatibility_detail[0] = 0;
        snprintf(title, sizeof(title), "Verificando Atmosphère para %s", catalog.assets[index].release);
    } else
        snprintf(title, sizeof(title), "Baixando %s", action);
    show(UI_BUSY, title, catalog.assets[index].name);
    if (type == CAT_APP)
        appletLockExit();
    bool ok = catalog_download(&update, type, &catalog.assets[index], result,
                               download_progress, operation_progress);
    if (type == CAT_APP)
        appletUnlockExit();
    if (!ok) {
        const char *error_title = type == CAT_FIRMWARE && strstr(update.error, "Atmosphère") ?
                                  "Firmware bloqueado por compatibilidade" :
                                  "Download ou preparação interrompidos";
        message(error_title, update.error, type == CAT_APP ? UI_HOME : UI_FILES);
    }
    else if (type == CAT_INDICAX)
        review(UI_FILES);
    else if (type == CAT_APP)
        show(UI_APP_RESTART, "X Updater atualizado", "Pressione A para abrir a versão recém-instalada.");
    else if (type == CAT_FIRMWARE) {
        snprintf(firmware_ready_detail, sizeof(firmware_ready_detail),
                 "%s\n\nFirmware %s preparado em %s. Confirme para abrir o Daybreak e iniciar a instalação.",
                 firmware_compatibility_detail[0] ? firmware_compatibility_detail : "Atmosphère verificado para o firmware selecionado.",
                 catalog.assets[index].release, result);
        show(UI_FIRMWARE_CONFIRM, "Confirmar instalação do firmware", firmware_ready_detail);
    }
    else if (type == CAT_MODS || type == CAT_TRANSLATIONS) {
        static char installed[160];
        snprintf(installed, sizeof(installed), "%u arquivo(s) instalado(s) no Atmosphère.", update.files);
        message("Instalação concluída", installed, UI_FILES);
    } else
        message("Download concluído", result, UI_FILES);
}

static void go_back(void)
{
    if (view.screen == UI_CLEANUP) {
        review(back_to);
    } else if (view.screen == UI_CATALOG_CONFIRM) {
        show(UI_CATALOG_ENTRY, NULL, NULL);
    } else if (view.screen == UI_MESSAGE && back_to == UI_FIRMWARE_CONFIRM) {
        show(UI_FIRMWARE_CONFIRM, "Confirmar instalação do firmware", firmware_ready_detail);
    } else if (view.screen == UI_MESSAGE && back_to == UI_RECOVERY) {
        home();
    } else if (view.screen == UI_MESSAGE && back_to == UI_STATUS) {
        refresh_system_status();
        show(UI_STATUS, NULL, NULL);
    } else if (view.screen == UI_CATALOG_ENTRY || view.screen == UI_FIRMWARE_CONFIRM ||
               ((view.screen == UI_MESSAGE || view.screen == UI_REVIEW) && back_to == UI_FILES))
        files();
    else if (view.screen != UI_RECOVERY && view.screen != UI_BUSY)
        menu();
}

static void handle_input(u64 keys)
{
    if ((keys & HidNpadButton_B) && view.screen != UI_HOME && view.screen != UI_STATUS) {
        go_back();
        return;
    }
    const u64 up = HidNpadButton_Up | HidNpadButton_StickLUp;
    const u64 down = HidNpadButton_Down | HidNpadButton_StickLDown;
    switch (view.screen) {
        case UI_STATUS:
            if (keys & HidNpadButton_A)
                menu();
            break;
        case UI_HOME:
            if (keys & HidNpadButton_Y) {
                refresh_system_status();
                show(UI_STATUS, NULL, NULL);
            } else if ((keys & up) && view.channel > CAT_INDICAX) {
                --view.channel;
                draw();
            } else if ((keys & down) && view.channel < CAT_APP) {
                ++view.channel;
                draw();
            } else if (keys & HidNpadButton_A) {
                catalog_refresh_curated();
                open_channel(1);
            }
            break;
        case UI_FILES:
            if ((keys & HidNpadButton_Y) && view.channel == CAT_INDICAX) {
                open_channel(1);
            } else if ((keys & up) && view.selected) {
                --view.selected;
                draw();
            } else if ((keys & down) && view.selected + 1 < catalog.count) {
                ++view.selected;
                draw();
            } else if ((keys & HidNpadButton_L) &&
                       (view.channel == CAT_MODS || view.channel == CAT_TRANSLATIONS) &&
                       catalog.count > 8 && view.selected) {
                view.selected = view.selected > 8 ? view.selected - 8 : 0;
                draw();
            } else if ((keys & HidNpadButton_R) &&
                       (view.channel == CAT_MODS || view.channel == CAT_TRANSLATIONS) &&
                       catalog.count > 8 && view.selected + 1 < catalog.count) {
                view.selected = view.selected + 8 < catalog.count ? view.selected + 8 : catalog.count - 1;
                draw();
            } else if ((keys & HidNpadButton_L) && catalog.page > 1) {
                open_channel(catalog.page - 1);
            } else if ((keys & HidNpadButton_R) && catalog.next_page) {
                open_channel(catalog.page + 1);
            } else if ((keys & HidNpadButton_A) && catalog.count) {
                if (catalog.curated)
                    show(UI_CATALOG_ENTRY, NULL, NULL);
                else
                    download_selected((Channel)view.channel, view.selected);
            }
            break;
        case UI_CATALOG_ENTRY:
            if (keys & HidNpadButton_A)
                show(UI_CATALOG_CONFIRM, NULL, NULL);
            break;
        case UI_CATALOG_CONFIRM:
            if ((keys & HidNpadButton_A) && catalog.assets[view.selected].size)
                download_selected((Channel)view.channel, view.selected);
            break;
        case UI_CLEANUP:
            if (keys & up)
                view.cleanup_row = (view.cleanup_row + CLEAN_COUNT - 1) % CLEAN_COUNT;
            else if (keys & down)
                view.cleanup_row = (view.cleanup_row + 1) % CLEAN_COUNT;
            else if (keys & HidNpadButton_A) {
                CleanupGroup *group = &update.cleanup[view.cleanup_row];
                group->enabled = !group->enabled;
            } else break;
            draw();
            break;
        case UI_REVIEW:
            if (keys & HidNpadButton_X) {
                view.cleanup_row = 0;
                show(UI_CLEANUP, "Limpeza do IndicaX", NULL);
            } else if (keys & HidNpadButton_A) {
                show(UI_BUSY, "Instalando o pacote IndicaX", NULL);
                appletLockExit();
                bool ok = update_install(&update, operation_progress);
                if (ok) {
                    show(UI_BUSY, "Preparando reinicialização", "O Atmosphère será aplicado antes do próximo boot.");
                    ok = updater_reboot_with_helper(update.error, sizeof(update.error));
                    if (!ok) {
                        char cause[sizeof(update.error)];
                        snprintf(cause, sizeof(cause), "%s", update.error[0] ? update.error : "O payload auxiliar não iniciou.");
                        show(UI_BUSY, "Restaurando os arquivos anteriores", NULL);
                        if (update_recover(&update, operation_progress))
                            snprintf(update.error, sizeof(update.error), "%.94s Alterações revertidas. O ZIP foi mantido.", cause);
                    }
                }
                appletUnlockExit();
                if (ok) {
                    show(UI_BUSY, "Reiniciando o console", "Reabra o X Updater após o reinício para confirmar o pacote.");
                } else if (update_pending(&update)) {
                    show(UI_RECOVERY, "Atualização pendente", update.error);
                } else {
                    message("Atualização interrompida", update.error, UI_RECOVERY);
                }
            }
            break;
        case UI_APP_UPDATE:
            if (keys & HidNpadButton_A)
                download_selected(CAT_APP, 0);
            break;
        case UI_APP_RESTART:
            if (keys & HidNpadButton_A) {
                const char *path = "/switch/x-updater/x-updater-update.nro";
                if (!catalog_prepare_app_restart(&update)) {
                    message("Não foi possível preparar a atualização", update.error, UI_HOME);
                    break;
                }
                Result result = envSetNextLoad(path, path);
                if (R_FAILED(result)) {
                    catalog_cancel_app_restart(&update);
                    snprintf(update.error, sizeof update.error,
                             "Não foi possível abrir a nova versão. O X Updater atual foi preservado.");
                    message("Atualização não iniciada", update.error, UI_HOME);
                    break;
                }
                romfsExit();
                exit_after_handoff = true;
            }
            break;
        case UI_FIRMWARE_CONFIRM:
            if (keys & HidNpadButton_A) {
                const char *path = "/switch/daybreak.nro";
                const Asset *firmware = &catalog.assets[view.selected];
                char confirmed[sizeof(update.firmware_folder)], checked[XU_PATH];
                snprintf(confirmed, sizeof(confirmed), "%s", update.firmware_folder);
                show(UI_BUSY, "Conferindo o firmware", "Verificando os arquivos antes de abrir o Daybreak.");
                update.error[0] = 0;
                if (!update_firmware_cached(&update, firmware->release, firmware->sha256,
                                            checked, operation_progress) ||
                    !confirmed[0] || strcmp(confirmed, update.firmware_folder)) {
                    message("Confira o firmware novamente", update.error[0] ? update.error :
                            "A pasta mudou ou está incompleta. Selecione o firmware novamente para preparar uma cópia verificada.",
                            UI_FILES);
                    break;
                }
                char daybreak_args[128];
                int args_length = snprintf(daybreak_args, sizeof(daybreak_args),
                                           "\"/switch/daybreak.nro\" \"%s\"", confirmed);
                if (args_length < 0 || args_length >= (int)sizeof(daybreak_args)) {
                    message("Caminho do firmware inválido", "Não foi possível montar o caminho da pasta para o Daybreak.", UI_FIRMWARE_CONFIRM);
                    break;
                }
                FILE *daybreak = fopen("sdmc:/switch/daybreak.nro", "rb");
                if (!daybreak) {
                    message("Daybreak não encontrado", "Instale switch/daybreak.nro no microSD e tente novamente.", UI_FILES);
                    break;
                }
                fclose(daybreak);
                if (!update_mark_firmware_pending(&update, catalog.assets[view.selected].release)) {
                    message("Não foi possível registrar a instalação", update.error, UI_FIRMWARE_CONFIRM);
                    break;
                }
                Result launch = envSetNextLoad(path, daybreak_args);
                if (R_FAILED(launch)) {
                    if (update_cancel_firmware_pending(&update))
                        snprintf(update.error, sizeof(update.error),
                                 "Não foi possível abrir o Daybreak (erro 0x%08X). Tente novamente.",
                                 (unsigned)launch);
                    else
                        snprintf(update.error, sizeof(update.error),
                                 "O Daybreak não abriu e o marcador de firmware não pôde ser removido. Preserve o microSD.");
                    message("Daybreak não iniciado", update.error, UI_FIRMWARE_CONFIRM);
                    break;
                }
                romfsExit();
                exit_after_handoff = true;
            }
            break;
        case UI_RECOVERY:
            if (update.can_restore && (keys & HidNpadButton_A)) {
                show(UI_BUSY, "Restaurando os arquivos anteriores", NULL);
                appletLockExit();
                bool ok = update_recover(&update, operation_progress);
                appletUnlockExit();
                if (ok)
                    message("Restauração concluída", "Reinicie o console para carregar os arquivos restaurados.", UI_RECOVERY);
                else
                    show(UI_RECOVERY, "Falha na restauração", update.error);
            }
            break;
        case UI_MESSAGE:
        case UI_BUSY:
            break;
    }
}

int main(void)
{
    Result romfs_result = romfsInit();
    if (R_FAILED(romfs_result))
        return 1;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    Result rc = framebufferCreate(&display, nwindowGetDefault(), UI_WIDTH, UI_HEIGHT, PIXEL_FORMAT_RGBA_8888, 2);
    if (R_SUCCEEDED(rc)) {
        rc = framebufferMakeLinear(&display);
        if (R_FAILED(rc))
            framebufferClose(&display);
    }
    if (R_FAILED(rc)) {
        PrintConsole *console = consoleInit(NULL);
        printf("X Updater\nFalha ao iniciar a interface (%08X). Pressione + para sair.\n", (unsigned)rc);
        while (appletMainLoop()) {
            padUpdate(&pad);
            if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
                break;
            consoleUpdate(console);
        }
        consoleExit(console);
        romfsExit();
        return 1;
    }

    home();
    if (view.screen == UI_STATUS) {
        if (catalog_load(&update, &catalog, CAT_APP, 1) && catalog.count)
            app_prompt();
    }
    while (!exit_after_handoff && appletMainLoop()) {
        padUpdate(&pad);
        u64 keys = padGetButtonsDown(&pad);
        const u64 up = HidNpadButton_Up | HidNpadButton_StickLUp;
        const u64 down = HidNpadButton_Down | HidNpadButton_StickLDown;
        const u64 nav_mask = up | down;
        const u64 held_direction = padGetButtons(&pad) & nav_mask;
        const u64 now = armGetSystemTick();
        if (!held_direction) {
            nav_direction = 0;
            nav_repeating = false;
        } else if ((keys & nav_mask) || held_direction != nav_direction) {
            nav_direction = held_direction;
            nav_last_tick = now;
            nav_repeating = false;
        } else {
            uint64_t elapsed = armTicksToNs(now - nav_last_tick);
            uint64_t delay = nav_repeating ? 90000000ULL : 360000000ULL;
            if (elapsed >= delay) {
                keys |= held_direction;
                nav_last_tick = now;
                nav_repeating = true;
            }
        }
        if (keys & HidNpadButton_Plus)
            break;
        handle_input(keys);
        svcSleepThread(16000000);
    }
    framebufferClose(&display);
    if (!exit_after_handoff)
        romfsExit();
    return 0;
}
