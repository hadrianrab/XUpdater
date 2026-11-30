#include "ui.h"
#include "reboot_payload.h"
#include <stdio.h>
#include <string.h>
#include <switch.h>

static Framebuffer display;
static Update update;
static Catalog catalog;
static UiView view = { .update = &update, .catalog = &catalog };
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

static void home(void)
{
    if (!update_open(&update, "sdmc:")) {
        message("Não foi possível abrir o microSD", update.error, UI_HOME);
    } else if (update_pending(&update)) {
        show(UI_RECOVERY, "Atualização interrompida",
             "Restaure os arquivos anteriores antes de instalar outro pacote.");
    } else {
        update_cleanup_completed_firmware(&update);
        show(UI_HOME, NULL, NULL);
    }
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
    show(UI_REVIEW, "Revisar atualização do IndicaX", NULL);
}

static void download_selected(Channel type, unsigned index)
{
    char result[XU_PATH] = {0};
    static char title[96];
    const char *action = type == CAT_INDICAX ? "pacote IndicaX" :
                         type == CAT_FIRMWARE ? "e preparando firmware" :
                         type == CAT_MODS ? "modificacao" :
                         type == CAT_TRANSLATIONS ? "traducao" : "atualizacao do X Updater";
    if (type == CAT_FIRMWARE)
        firmware_compatibility_detail[0] = 0;
    if (type == CAT_FIRMWARE)
        snprintf(title, sizeof(title), "Verificando Atmosphère para %s", catalog.assets[index].release);
    else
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
    if (view.screen == UI_CATALOG_CONFIRM) {
        show(UI_CATALOG_ENTRY, NULL, NULL);
    } else if (view.screen == UI_CATALOG_ENTRY ||
        ((view.screen == UI_MESSAGE || view.screen == UI_REVIEW) && back_to == UI_FILES))
        files();
    else if (view.screen != UI_RECOVERY && view.screen != UI_BUSY)
        home();
}

static void handle_input(u64 keys)
{
    if ((keys & HidNpadButton_B) && view.screen != UI_HOME) {
        go_back();
        return;
    }
    const u64 up = HidNpadButton_Up | HidNpadButton_StickLUp;
    const u64 down = HidNpadButton_Down | HidNpadButton_StickLDown;
    switch (view.screen) {
        case UI_HOME:
            if ((keys & up) && view.channel > CAT_INDICAX) {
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
            if ((keys & up) && view.selected) {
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
        case UI_REVIEW:
            if (keys & HidNpadButton_A) {
                show(UI_BUSY, "Instalando o pacote IndicaX", NULL);
                appletLockExit();
                bool ok = update_install(&update, operation_progress);
                if (ok) {
                    show(UI_BUSY, "Preparando reinicialização", "O Atmosphère será aplicado antes do próximo boot.");
                    ok = updater_reboot_with_helper(update.error, sizeof(update.error));
                    if (!ok) {
                        char cause[sizeof(update.error)];
                        snprintf(cause, sizeof(cause), "%s", update.error[0] ? update.error : "O payload auxiliar não iniciou.");
                        if (update_cancel_preboot(&update))
                            snprintf(update.error, sizeof(update.error), "%.80s .aio removidos; reinicie manualmente se necessario.", cause);
                        else
                            snprintf(update.error, sizeof(update.error), "%.80s .aio pendentes; preserve o microSD.", cause);
                    }
                }
                appletUnlockExit();
                message(ok ? "Atualização concluída" : "Atualização interrompida",
                        ok ? "O console está reiniciando pelo atualizador pré-boot." :
                             (update.error[0] ? update.error : "Não foi possível iniciar o payload auxiliar. Os arquivos .aio continuam pendentes."),
                        UI_HOME);
            }
            break;
        case UI_APP_UPDATE:
            if (keys & HidNpadButton_A)
                download_selected(CAT_APP, 0);
            break;
        case UI_APP_RESTART:
            if (keys & HidNpadButton_A) {
                const char *path = "/switch/x-updater/x-updater.nro";
                envSetNextLoad(path, path);
                romfsExit();
                exit_after_handoff = true;
            }
            break;
        case UI_FIRMWARE_CONFIRM:
            if (keys & HidNpadButton_A) {
                const char *path = "/switch/daybreak.nro";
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
                envSetNextLoad(path, "\"/switch/daybreak.nro\" \"/firmware\"");
                romfsExit();
                exit_after_handoff = true;
            }
            break;
        case UI_RECOVERY:
            if (keys & HidNpadButton_A) {
                show(UI_BUSY, "Restaurando os arquivos anteriores", NULL);
                appletLockExit();
                bool ok = update_recover(&update, operation_progress);
                appletUnlockExit();
                message(ok ? "Restauração concluída" : "Falha na restauração",
                        ok ? "Reinicie o console para carregar os arquivos restaurados." : update.error,
                        UI_HOME);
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
    if (view.screen == UI_HOME) {
        show(UI_BUSY, "Buscando atualizações", "Consultando a versão mais recente do X Updater.");
        if (catalog_load(&update, &catalog, CAT_APP, 1) && catalog.count)
            app_prompt();
        else
            show(UI_HOME, NULL, NULL);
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
