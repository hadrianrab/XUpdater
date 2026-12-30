#include "ui.h"
#include "indicax.h"
#include "version.h"
#include <stdio.h>
#include <string.h>

typedef uint32_t Color;
typedef struct { uint32_t *pixels; unsigned stride; } Surface;
typedef struct { uint32_t offset; int8_t left, top; uint8_t width, height, advance; } Glyph;

#include "ui_assets.inc"

enum { SMALL, BODY, LABEL, SUBTITLE, TITLE };
static const Glyph *const glyphs[] = { glyphs_0, glyphs_1, glyphs_2, glyphs_3, glyphs_4 };
static const uint8_t *const masks[] = { pixels_0, pixels_1, pixels_2, pixels_3, pixels_4 };
static const int line_height[] = { 21, 25, 29, 39, 55 };

#define RGB(r,g,b) (0xff000000u | ((unsigned)(b) << 16) | ((unsigned)(g) << 8) | (unsigned)(r))
static const Color bg = RGB(0,0,0), panel = RGB(8,10,14), card = RGB(16,19,25);
static const Color border = RGB(39,45,55), white = RGB(244,246,249), muted = RGB(164,176,194);
static const Color amber = RGB(255,190,67), selected_bg = RGB(35,27,13), selected_edge = RGB(132,91,28);
static const Color ink = RGB(27,20,10), hero_bg = RGB(10,10,12);

static void fill(Surface s, int x, int y, int width, int height, Color color)
{
    for (int row = 0; row < height; ++row) {
        uint32_t *dest = s.pixels + (y + row) * s.stride + x;
        for (int col = 0; col < width; ++col)
            dest[col] = color;
    }
}

static void blend_pixel(Surface s, int x, int y, Color color, unsigned coverage)
{
    if (!coverage || x < 0 || y < 0 || x >= UI_WIDTH || y >= UI_HEIGHT)
        return;
    uint32_t *pixel = &s.pixels[y * s.stride + x];
    uint32_t result = 0xff000000u;
    for (unsigned shift = 0; shift <= 16; shift += 8) {
        unsigned src = (color >> shift) & 255;
        unsigned dst = (*pixel >> shift) & 255;
        result |= ((src * coverage + dst * (16 - coverage) + 8) / 16) << shift;
    }
    *pixel = result;
}

static void rounded_corner(Surface s, int x, int y, int radius, bool reverse_x,
                           bool reverse_y, Color color)
{
    const int samples = 4;
    const int total = samples * samples;
    for (int py = 0; py < radius; ++py) {
        for (int px = 0; px < radius; ++px) {
            int covered = 0;
            for (int sy = 0; sy < samples; ++sy) {
                for (int sx = 0; sx < samples; ++sx) {
                    float dx = (float)px + ((float)sx + 0.5f) / samples + 0.5f;
                    float dy = (float)py + ((float)sy + 0.5f) / samples + 0.5f;
                    float cx = (float)radius, cy = (float)radius;
                    float ox = cx - dx;
                    float oy = cy - dy;
                    covered += ox * ox + oy * oy <= (float)radius * radius;
                }
            }
            int tx = reverse_x ? x + radius - 1 - px : x + px;
            int ty = reverse_y ? y + radius - 1 - py : y + py;
            if (covered)
                blend_pixel(s, tx, ty, color, (unsigned)((covered * 16 + total / 2) / total));
        }
    }
}

static void rounded(Surface s, int x, int y, int width, int height, Color color)
{
    const int radius = 8;
    if (width <= 0 || height <= 0)
        return;
    if (width <= radius * 2 || height <= radius * 2) {
        fill(s, x, y, width, height, color);
        return;
    }
    fill(s, x + radius, y, width - radius * 2, height, color);
    fill(s, x, y + radius, radius, height - radius * 2, color);
    fill(s, x + width - radius, y + radius, radius, height - radius * 2, color);
    rounded_corner(s, x, y, radius, false, false, color);
    rounded_corner(s, x + width - radius, y, radius, true, false, color);
    rounded_corner(s, x, y + height - radius, radius, false, true, color);
    rounded_corner(s, x + width - radius, y + height - radius, radius, true, true, color);
}

static void box(Surface s, int x, int y, int w, int h, Color edge, Color face)
{
    rounded(s, x, y, w, h, edge);
    rounded(s, x + 1, y + 1, w - 2, h - 2, face);
}

static const Glyph *next_glyph(int face, const char **cursor)
{
    const unsigned char *s = (const unsigned char *)*cursor;
    unsigned c = *s++;
    if (c >= 0xc2 && c <= 0xf4) {
        int tail = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        c &= 0x7f >> (tail + 1);
        while (tail && (*s & 0xc0) == 0x80) {
            c = (c << 6) | (*s++ & 0x3f);
            --tail;
        }
        if (tail)
            c = '?';
    }
    *cursor = (const char *)s;
    unsigned index = '?' - 32;
    if (c >= 32 && c <= 126)
        index = c - 32;
    else if (c >= 160 && c <= 255)
        index = c - 65;
    else if (c == 0x2026)
        index = 191;
    else if (c == 0x2014)
        index = 192;
    else if (c == 0x2191 || c == 0x2193)
        index = 193 + (c == 0x2193);
    return &glyphs[face][index];
}

static int measure(int face, const char *text)
{
    int width = 0;
    while (*text)
        width += next_glyph(face, &text)->advance;
    return width;
}

static void draw_glyph(Surface s, int x, int y, int face, const Glyph *g, Color color)
{
    const uint8_t *data = masks[face] + g->offset;
    for (unsigned row = 0; row < g->height; ++row) {
        int gy = y + g->top + (int)row;
        if (gy < 0 || gy >= UI_HEIGHT)
            continue;
        for (unsigned col = 0; col < g->width; ++col) {
            int gx = x + g->left + (int)col;
            if (gx < 0 || gx >= UI_WIDTH)
                continue;
            unsigned n = row * g->width + col;
            unsigned a = (data[n / 2] >> (n % 2 ? 0 : 4)) & 15;
            if (!a)
                continue;
            uint32_t *pixel = &s.pixels[gy * s.stride + gx];
            uint32_t result = 0xff000000u;
            for (unsigned shift = 0; shift <= 16; shift += 8) {
                unsigned src = (color >> shift) & 255, dst = (*pixel >> shift) & 255;
                result |= ((src * a + dst * (15 - a) + 7) / 15) << shift;
            }
            *pixel = result;
        }
    }
}

static void text(Surface s, int x, int y, int width, int face, Color color, const char *value)
{
    const Glyph *ellipsis = &glyphs[face][191];
    bool clip = measure(face, value) > width;
    int limit = x + width - (clip ? ellipsis->advance : 0);
    while (*value) {
        const Glyph *g = next_glyph(face, &value);
        if (x + g->advance > limit)
            break;
        draw_glyph(s, x, y, face, g, color);
        x += g->advance;
    }
    if (clip)
        draw_glyph(s, x, y, face, ellipsis, color);
}

static void paragraph(Surface s, int x, int y, int width, int face, Color color,
                      const char *value, unsigned lines)
{
    while (*value && lines) {
        char line[256];
        const char *end = value, *space = NULL;
        int remaining = width;
        while (*end && *end != '\n') {
            const char *next = end;
            remaining -= next_glyph(face, &next)->advance;
            if (remaining < 0 || (size_t)(next - value) >= sizeof(line))
                break;
            if (*end == ' ')
                space = end;
            end = next;
        }
        if (lines == 1 || end == value) {
            text(s, x, y, width, face, color, value);
            return;
        }
        if (*end && *end != ' ' && *end != '\n' && space)
            end = space;
        size_t length = end - value;
        memcpy(line, value, length);
        line[length] = '\0';
        text(s, x, y, width, face, color, line);
        value = end;
        while (*value == ' ' || *value == '\n')
            ++value;
        y += line_height[face] + 7;
        --lines;
    }
}

static void right_text(Surface s, int right, int y, int width, int face, Color color, const char *value)
{
    int actual = measure(face, value);
    text(s, right - (actual < width ? actual : width), y, width, face, color, value);
}

typedef struct { const char *name, *description, *destination; } Section;
static const Section sections[] = {
    [CAT_INDICAX] = { "Atmosphère", "Compare o IndicaX do microSD com a versão mais recente antes de baixar.", "Pacote IndicaX" },
    [CAT_FIRMWARE] = { "Firmware", "Mostra as 2 versões mais recentes; verifica espaço e retoma downloads interrompidos.", "/firmware/" },
    [CAT_MODS] = { "Modificações", "Baixe e instale os mods compatíveis diretamente no Atmosphère.", "Atmosphère/contents e exefs_patches" },
    [CAT_TRANSLATIONS] = { "Traduções", "Veja todas em uma lista única e instale as traduções compatíveis.", "Atmosphère/contents" },
    [CAT_APP] = { "X Updater", "Consulte uma nova versão do aplicativo e escolha se deseja instalá-la.", "Atualização do aplicativo" },
};

typedef struct { int8_t x1, y1, x2, y2; } Segment;

static void stroke(Surface s, int x, int y, int end_x, int end_y, int width, Color color)
{
    int dx = end_x >= x ? end_x - x : x - end_x;
    int dy = end_y >= y ? y - end_y : end_y - y;
    int sx = x < end_x ? 1 : -1, sy = y < end_y ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        fill(s, x - width / 2, y - width / 2, width, width, color);
        if (x == end_x && y == end_y)
            return;
        int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x += sx;
        }
        if (twice <= dx) {
            error += dx;
            y += sy;
        }
    }
}

static void icon(Surface s, unsigned id, int x, int y, int scale, Color color)
{
    static const Segment shapes[][18] = {
        {{12,2,22,12},{22,12,12,22},{12,22,2,12},{2,12,12,2},{8,15,12,8},{12,8,16,15},{10,13,14,13}},
        {{5,5,19,5},{19,5,19,19},{19,19,5,19},{5,19,5,5},
         {9,9,15,9},{15,9,15,15},{15,15,9,15},{9,15,9,9},
         {9,2,9,5},{15,2,15,5},{9,19,9,22},{15,19,15,22},
         {2,9,5,9},{2,15,5,15},{19,9,22,9},{19,15,22,15}},
        {{3,5,10,5},{10,5,12,7},{12,7,21,7},{21,7,21,19},{21,19,3,19},{3,19,3,5},
         {8,13,16,13},{12,9,12,17}},
        {{2,6,13,6},{7,3,7,6},{10,6,9,10},{9,10,3,15},{5,9,11,14},
         {12,22,17,11},{17,11,22,22},{14,18,20,18}},
        {{3,10,6,6},{6,6,10,4},{10,4,15,4},{15,4,20,8},{20,8,20,3},{20,8,15,8},
         {21,14,18,18},{18,18,14,20},{14,20,9,20},{9,20,4,16},{4,16,4,21},{4,16,9,16}},
        {{4,4,20,4},{20,4,20,14},{20,14,17,20},{17,20,4,20},{4,20,4,4},
         {8,7,8,10},{12,7,12,10},{16,7,16,10},{8,16,15,16}},
    };
    const Segment *line = shapes[id];
    for (; line->x1; ++line)
        stroke(s, x + line->x1 * scale, y + line->y1 * scale,
               x + line->x2 * scale, y + line->y2 * scale, scale + 1, color);
}

static void hint(Surface s, int *x, const char *button, const char *label, bool primary)
{
    int key = measure(SMALL, button);
    int width = key + 24;
    Color face = primary ? amber : card;
    box(s, *x, 668, width, 32, primary ? amber : border, face);
    text(s, *x + 12, 672, key + 1, SMALL, primary ? ink : white, button);
    text(s, *x + width + 10, 671, 350, BODY, primary ? white : muted, label);
    *x += width + measure(BODY, label) + 40;
}

static void frame(Surface s, const UiView *v)
{
    fill(s, 0, 0, UI_WIDTH, UI_HEIGHT, bg);
    fill(s, 0, 0, UI_WIDTH, 104, panel);
    fill(s, 0, 103, UI_WIDTH, 1, border);
    fill(s, 0, 650, UI_WIDTH, 70, panel);
    fill(s, 0, 650, UI_WIDTH, 1, border);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            unsigned n = (y * 64 + x) * 3;
            s.pixels[(20 + y) * s.stride + 42 + x] = RGB(brand_icon[n], brand_icon[n + 1], brand_icon[n + 2]);
        }
    text(s, 122, 18, 400, SUBTITLE, white, "X Updater");
    text(s, 123, 61, 400, SMALL, muted, "IndicaX");
    const char *installed = v->update->installed;
    char status[96];
    snprintf(status, sizeof(status), "IndicaX no microSD  %s", *installed ? installed : "—");
    right_text(s, 1234, 26, 520, BODY, white, status);
    right_text(s, 1234, 59, 520, SMALL, muted, "X Updater " XU_VERSION);
    int x = 42;
    switch (v->screen) {
        case UI_STATUS:
            hint(s, &x, "A", "Abrir menu", true);
            break;
        case UI_HOME:
            hint(s, &x, "A", "Abrir", true);
            hint(s, &x, "Y", "Status", false);
            hint(s, &x, "↑ ↓", "Navegar", false);
            break;
        case UI_FILES:
            if (v->channel == CAT_INDICAX) {
                if (v->catalog->count) {
                    IndicaXStatus status = indicax_status(installed, v->catalog->assets[0].release);
                    if (status != INDICAX_OLDER)
                        hint(s, &x, "A", status == INDICAX_CURRENT ? "Baixar para reinstalar" :
                                         status == INDICAX_UPDATE ? "Baixar atualização" : "Baixar pacote", true);
                }
                hint(s, &x, "B", "Voltar", false);
                hint(s, &x, "Y", "Verificar novamente", false);
                break;
            }
            if (v->catalog->count)
                hint(s, &x, "A", v->catalog->curated ? "Ver detalhes" : "Baixar", true);
            hint(s, &x, "B", "Voltar", false);
            if ((v->channel == CAT_MODS || v->channel == CAT_TRANSLATIONS) && v->catalog->count > 8) {
                hint(s, &x, "L", "8 itens acima", false);
                hint(s, &x, "R", "8 itens abaixo", false);
            } else {
                if (v->catalog->page > 1)
                    hint(s, &x, "L", "Página anterior", false);
                if (v->catalog->next_page)
                    hint(s, &x, "R", "Próxima página", false);
            }
            break;
        case UI_CATALOG_ENTRY:
            hint(s, &x, "A", "Revisar requisitos", true);
            hint(s, &x, "B", "Voltar", false);
            break;
        case UI_CATALOG_CONFIRM:
            if (v->catalog->assets[v->selected].size)
                hint(s, &x, "A", "Baixar e instalar", true);
            hint(s, &x, "B", "Voltar", false);
            break;
        case UI_CLEANUP:
            hint(s, &x, "A", "Ativar ou desativar", true);
            hint(s, &x, "↑ ↓", "Selecionar", false);
            hint(s, &x, "B", "Voltar à revisão", false);
            break;
        case UI_REVIEW:
            hint(s, &x, "A", indicax_status(installed, v->update->version) == INDICAX_CURRENT ?
                             "Reinstalar" : "Instalar", true);
            hint(s, &x, "X", "Opções de limpeza", false);
            hint(s, &x, "B", "Cancelar", false);
            break;
        case UI_APP_UPDATE:
            hint(s, &x, "A", "Baixar e instalar", true);
            hint(s, &x, "B", "Agora não", false);
            break;
        case UI_APP_RESTART:
            hint(s, &x, "A", "Reabrir X Updater", true);
            hint(s, &x, "B", "Voltar", false);
            break;
        case UI_FIRMWARE_CONFIRM:
            hint(s, &x, "A", "Abrir Daybreak", true);
            hint(s, &x, "B", "Cancelar", false);
            break;
        case UI_MESSAGE:
            hint(s, &x, "B", "Voltar", true);
            break;
        case UI_RECOVERY:
            if (v->update && v->update->can_restore)
                hint(s, &x, "A", "Restaurar arquivos", true);
            break;
        case UI_BUSY:
            return;
    }
    x = 1126;
    hint(s, &x, "+", "Sair", false);
}

static void dashboard(Surface s, unsigned active)
{
    box(s, 42, 126, 330, 499, border, panel);
    text(s, 65, 143, 285, SMALL, muted, "Categorias");
    for (unsigned i = 0; i <= CAT_APP; ++i) {
        int y = 180 + i * 69;
        bool focus = i == active;
        if (focus) {
            box(s, 55, y, 304, 59, selected_edge, selected_bg);
            fill(s, 57, y + 10, 3, 39, amber);
        }
        icon(s, i, 75, y + 18, 1, focus ? amber : muted);
        text(s, 115, y + 14, 217, LABEL, focus ? amber : white, sections[i].name);
    }
    const Section *sec = &sections[active];
    box(s, 393, 126, 845, 345, border, hero_bg);
    fill(s, 425, 166, 45, 3, amber);
    text(s, 425, 192, 550, TITLE, white, sec->name);
    paragraph(s, 428, 260, 464, BODY, muted, sec->description, 3);
    box(s, 1014, 182, 166, 166, selected_edge, selected_bg);
    icon(s, active, 1049, 217, 4, amber);
    const char *action = active == CAT_APP ? "Buscar atualização" :
                         active == CAT_INDICAX ? "Verificar versão" : "Ver downloads";
    int action_width = measure(LABEL, action);
    box(s, 425, 369, action_width + 46, 55, amber, amber);
    text(s, 447, 383, action_width + 1, LABEL, ink, action);

    box(s, 393, 486, 845, 139, border, panel);
    const char *caption = active == CAT_INDICAX || active == CAT_APP ? "Conteúdo" : "Destino";
    text(s, 422, 513, 765, SMALL, muted, caption);
    text(s, 422, 544, 765, LABEL, white, sec->destination);
}

static void status_card(Surface s, int x, int y, const char *label,
                        const char *value, const char *description)
{
    box(s, x, y, 574, 184, border, panel);
    fill(s, x + 24, y + 24, 38, 3, amber);
    text(s, x + 24, y + 44, 520, SMALL, muted, label);
    text(s, x + 24, y + 76, 520, LABEL, white, value);
    text(s, x + 24, y + 132, 520, SMALL, muted, description);
}

static void system_status(Surface s, const UiView *v)
{
    const UiSystemStatus *state = v->system_status;
    char package_firmware[64], atmosphere_detail[80];
    snprintf(package_firmware, sizeof(package_firmware), "Firmware base: %s",
             state ? state->package_firmware : "—");
    snprintf(atmosphere_detail, sizeof(atmosphere_detail), "Atmosphère: %s",
             state ? state->atmosphere : "—");
    text(s, 43, 126, 1120, SUBTITLE, white, "Status do console");
    text(s, 44, 165, 1120, SMALL, muted,
         "Versões detectadas neste início; a compatibilidade final é verificada antes de preparar o firmware.");
    status_card(s, 42, 205, "PACOTE INDICAX INSTALADO",
                v->update && *v->update->installed ? v->update->installed : "Não identificado",
                package_firmware);
    status_card(s, 642, 205, "FIRMWARE ATUAL",
                state && *state->firmware ? state->firmware : "Não detectado",
                state ? state->mode : "Estado do sistema indisponível");
    status_card(s, 42, 414, "LIMITE DECLARADO PELO ATMOSPHÈRE",
                state && *state->firmware_limit ? state->firmware_limit : "Não informado",
                atmosphere_detail);
    status_card(s, 642, 414, "ESPAÇO LIVRE NO MICROSD",
                state && *state->free_space ? state->free_space : "Não disponível",
                "Usado para downloads, backups e instalação de atualizações");
}

static void format_mib(char *out, size_t capacity, uint64_t bytes);

static void indicax_offer(Surface s, const UiView *v)
{
    const Asset *asset = &v->catalog->assets[0];
    const char *installed = v->update->installed;
    IndicaXStatus status = indicax_status(installed, asset->release);
    const char *title, *detail;
    Color accent = amber;
    switch (status) {
        case INDICAX_CURRENT:
            title = "Você já tem a versão mais recente";
            detail = "Só baixe novamente se precisar reparar o pacote. Suas configurações serão preservadas.";
            accent = RGB(94, 211, 156);
            break;
        case INDICAX_UPDATE:
            title = "Atualização recomendada";
            detail = "Há uma versão mais nova do IndicaX. Depois do download, revise as mudanças antes de instalar.";
            break;
        case INDICAX_OLDER:
            title = "Sua versão é mais nova que a disponível";
            detail = "O download foi bloqueado para evitar a instalação de uma versão anterior.";
            accent = muted;
            break;
        default:
            title = "Versão instalada não identificada";
            detail = "Não foi possível ler a versão em indicax.txt. Você pode baixar o pacote e revisar antes de instalar.";
            accent = muted;
            break;
    }

    box(s, 42, 197, 1196, 427, border, panel);
    fill(s, 77, 228, 48, 3, accent);
    text(s, 75, 248, 1124, SUBTITLE, accent, title);
    paragraph(s, 77, 302, 1120, BODY, muted, detail, 2);
    box(s, 76, 380, 550, 128, border, card);
    box(s, 650, 380, 554, 128, status == INDICAX_UPDATE ? selected_edge : border,
        status == INDICAX_UPDATE ? selected_bg : card);
    text(s, 100, 401, 500, SMALL, muted, "IndicaX no microSD");
    text(s, 99, 441, 500, LABEL, white, status == INDICAX_UNKNOWN ? "Não identificado" : installed);
    text(s, 674, 401, 506, SMALL, muted, "Última versão publicada");
    text(s, 673, 441, 506, LABEL, status == INDICAX_UPDATE ? amber : white, asset->release);
    char size[40];
    format_mib(size, sizeof(size), asset->size);
    fill(s, 77, 538, 1126, 1, border);
    text(s, 77, 561, 918, BODY, white, asset->name);
    right_text(s, 1203, 561, 190, BODY, muted, size);
}

static void files(Surface s, const UiView *v)
{
    const Catalog *cat = v->catalog;
    text(s, 43, 115, 900, SUBTITLE, white, sections[v->channel].name);
    text(s, 44, 162, 860, SMALL, muted, cat->repo);
    if (v->channel == CAT_INDICAX && cat->count) {
        indicax_offer(s, v);
        return;
    }
    char page[96];
    unsigned first = v->selected / 8 * 8;
    if (cat->count && (v->channel == CAT_TRANSLATIONS || v->channel == CAT_MODS))
        snprintf(page, sizeof(page), "Lista única  ·  %u de %u", v->selected + 1, cat->count);
    else if (cat->count)
        snprintf(page, sizeof(page), "Página %u  ·  %u de %u", cat->page, v->selected + 1, cat->count);
    else
        snprintf(page, sizeof(page), "Página %u", cat->page);
    right_text(s, 1235, 161, 420, SMALL, muted, page);
    box(s, 42, 197, 1196, 427, border, panel);
    if (!cat->count) {
        text(s, 68, 231, 1128, LABEL, white, "Nenhum download disponível nesta página");
        if (!cat->curated)
            text(s, 68, 276, 1128, BODY, muted, "Os arquivos precisam ter um SHA-256 publicado.");
        return;
    }
    text(s, 75, 211, 145, SMALL, muted, cat->curated ? "Jogo ou mod" : "Versão");
    text(s, cat->curated ? 756 : 255, 211, 300, SMALL, muted, cat->curated ? "Autor" : "Arquivo");
    right_text(s, 1204, 211, 160, SMALL, muted, cat->curated ? "Disponibilidade" : "Tamanho");
    for (unsigned i = first; i < cat->count && i < first + 8; ++i) {
        const Asset *asset = &cat->assets[i];
        bool focus = i == v->selected;
        int y = 245 + (i - first) * 45;
        box(s, 57, y, 1166, 42, focus ? selected_edge : panel, focus ? selected_bg : card);
        if (focus)
            fill(s, 60, y + 8, 3, 26, amber);
        char size[40];
        unsigned mib = asset->size / 1048576u + (asset->size % 1048576u != 0);
        if (cat->curated) {
            text(s, 76, y + 8, 650, BODY, focus ? amber : white, asset->title);
            text(s, 756, y + 8, 238, BODY, white, asset->author);
            const char *availability = asset->size ? "Download" : "Indisponível";
            right_text(s, 1204, y + 9, 190, SMALL, muted, availability);
        } else {
            snprintf(size, sizeof(size), "%u MiB", mib);
            text(s, 76, y + 8, 165, BODY, focus ? amber : white, asset->release);
            text(s, 255, y + 8, 770, BODY, white, asset->name);
            right_text(s, 1204, y + 9, 150, SMALL, muted, size);
        }
    }
}

static void info(Surface s, int y, const char *label, const char *value)
{
    fill(s, 166, y, 948, 1, border);
    text(s, 166, y + 12, 530, BODY, muted, label);
    right_text(s, 1114, y + 12, 410, BODY, white, value);
}

static void format_mib(char *out, size_t capacity, uint64_t bytes)
{
    uint64_t tenths = (bytes * 10 + 524288) / 1048576;
    snprintf(out, capacity, "%llu,%llu MiB",
             (unsigned long long)(tenths / 10), (unsigned long long)(tenths % 10));
}

static void format_eta(char *out, size_t capacity, uint64_t remaining, uint64_t speed)
{
    if (!speed) {
        snprintf(out, capacity, "calculando");
        return;
    }
    uint64_t seconds = remaining / speed;
    uint64_t hours = seconds / 3600;
    uint64_t minutes = (seconds / 60) % 60;
    uint64_t secs = seconds % 60;
    if (hours)
        snprintf(out, capacity, "%llu:%02llu:%02llu",
                 (unsigned long long)hours, (unsigned long long)minutes, (unsigned long long)secs);
    else
        snprintf(out, capacity, "%02llu:%02llu",
                 (unsigned long long)minutes, (unsigned long long)secs);
}

static void cleanup_total(Surface s, const Update *u)
{
    unsigned count = 0;
    uint64_t bytes = 0;
    for (unsigned i = 0; i < CLEAN_COUNT; ++i) {
        if (!u->cleanup[i].enabled) continue;
        count += u->cleanup[i].count;
        bytes += u->cleanup[i].bytes;
    }
    char amount[32], value[72];
    format_mib(amount, sizeof(amount), bytes);
    snprintf(value, sizeof(value), "%u arquivo%s  /  %s", count, count == 1 ? "" : "s", amount);
    info(s, 515, "Limpeza selecionada", value);
}

static void cleanup_options(Surface s, const UiView *v)
{
    static const char *labels[] = {
        "Aplicativos e overlays órfãos", "Módulos obsoletos do pacote",
        "Cache de ícones do Tinfoil", "Cache de catálogos do Xfoil"
    };
    static const char *notes[] = {
        "Somente executáveis originais que saíram do pacote.",
        "Módulos personalizados ou de origem incerta serão mantidos.",
        "Inclui o arquivo temporário de títulos. As lojas e opções serão mantidas.",
        "Os catálogos precisarão ser baixados novamente. As fontes serão mantidas."
    };
    for (unsigned i = 0; i < CLEAN_COUNT; ++i) {
        const CleanupGroup *g = &v->update->cleanup[i];
        int y = 268 + 50 * i;
        bool focus = v->cleanup_row == i;
        if (focus) box(s, 161, y, 958, 46, selected_edge, selected_bg);
        text(s, 177, y + 10, 465, BODY, focus ? amber : white, labels[i]);
        char amount[32], value[72];
        format_mib(amount, sizeof(amount), g->bytes);
        snprintf(value, sizeof(value), "%u arq.  /  %s", g->count, amount);
        right_text(s, 924, y + 10, 278, BODY, muted, value);
        right_text(s, 1101, y + 10, 170, BODY, g->enabled ? amber : muted,
                   g->enabled ? "Ativada" : "Desativada");
    }
    const char *note = !v->update->inventory_valid && v->cleanup_row <= CLEAN_MODULES ?
        "Origem do pacote anterior não confirmada. Aplicativos e módulos serão mantidos." :
        notes[v->cleanup_row];
    text(s, 166, 478, 948, SMALL, muted, note);
    cleanup_total(s, v->update);
}

static void details(Surface s, const UiView *v)
{
    box(s, 129, 148, 1022, 436, border, panel);
    fill(s, 166, 188, 44, 3, amber);
    text(s, 164, 213, 950, SUBTITLE, white, v->title);
    if (v->detail && *v->detail)
        paragraph(s, 166, 275, 948, BODY, muted, v->detail, 5);

    if (v->screen == UI_APP_UPDATE) {
        info(s, 359, "Versão instalada", XU_VERSION);
        info(s, 416, "Versão disponível", v->catalog->assets[0].release);
    } else if (v->screen == UI_APP_RESTART) {
        info(s, 359, "Versão carregada ao reabrir", v->catalog->assets[0].release);
        info(s, 416, "Atalho", "A abre a versão recém-instalada");
    } else if (v->screen == UI_FIRMWARE_CONFIRM) {
        info(s, 449, "Destino do firmware", v->update->firmware_folder);
        info(s, 506, "Instalação", "A abre o Daybreak");
    } else if (v->screen == UI_CLEANUP) {
        cleanup_options(s, v);
    } else if (v->screen == UI_REVIEW) {
        char value[64];
        info(s, 269, "IndicaX no microSD", *v->update->installed ? v->update->installed : "Não identificado");
        info(s, 317, "Versão do pacote verificado", v->update->version);
        snprintf(value, sizeof(value), "%u", v->update->files - v->update->unchanged);
        info(s, 365, "Alterações no cartão", value);
        snprintf(value, sizeof(value), "%u", v->update->unchanged);
        if (v->update->tinfoil == TF_REPLACE_APPLET)
            info(s, 413, "Perfil do Tinfoil preservado", "Applet para Installer");
        else if (v->update->tinfoil == TF_REPLACE_INSTALLER)
            info(s, 413, "Tinfoil Installer", "15.0 para 23.0 R6");
        else if (v->update->tinfoil == TF_CURRENT)
            info(s, 413, "Tinfoil Installer", "23.0 R6 já instalado no SD");
        else if (v->update->tinfoil == TF_ADD)
            info(s, 413, "Tinfoil Installer", "Abrir uma vez pelo menu");
        else if (v->update->tinfoil == TF_KEEP)
            info(s, 413, "Tinfoil", "NRO e perfil preservados");
        else
            info(s, 413, "Arquivos já iguais ignorados", value);
        snprintf(value, sizeof(value), "%u", v->update->preserved);
        if (v->update->seed_titles)
            info(s, 461, "Base de títulos do Tinfoil", "Instalar cópia oficial");
        else
            info(s, 461, "Arquivos preservados", value);
        snprintf(value, sizeof(value), "Cerca de %llu MiB",
                 (unsigned long long)((v->update->bytes + 1048575) / 1048576));
        info(s, 509, "Espaço temporário", value);
    } else if (v->screen == UI_BUSY && v->phase) {
        char status[192], downloaded[40], total[40], remaining[40], rate[40], eta[24];
        text(s, 166, 447, 600, BODY, white, v->phase);
        if (v->total) {
            unsigned percent = (unsigned)(v->step * 100 / v->total);
            snprintf(status, sizeof(status), "%u%%", percent);
            right_text(s, 1114, 447, 300, BODY, amber, status);
            rounded(s, 166, 489, 948, 16, card);
            unsigned w = (unsigned)(v->step * 948 / v->total);
            if (w >= 14)
                rounded(s, 166, 489, w, 16, amber);
            else if (w)
                fill(s, 166, 491, w, 12, amber);
        } else {
            right_text(s, 1114, 447, 300, BODY, amber, "--");
            rounded(s, 166, 489, 948, 16, card);
        }
        if (v->transfer || v->byte_progress) {
            format_mib(downloaded, sizeof(downloaded), v->step);
            if (v->total) {
                format_mib(total, sizeof(total), v->total);
                format_mib(remaining, sizeof(remaining), v->step < v->total ? v->total - v->step : 0);
                format_mib(rate, sizeof(rate), v->transfer_speed);
                format_eta(eta, sizeof(eta), v->step < v->total ? v->total - v->step : 0,
                           v->transfer_speed);
                snprintf(status, sizeof(status), "%s: %s / %s",
                         v->transfer ? "Baixado" : "Neste arquivo", downloaded, total);
                text(s, 166, 519, 948, SMALL, white, status);
                snprintf(status, sizeof(status), "Faltam %s | Velocidade %s/s | Tempo ~%s",
                         remaining, rate, eta);
                text(s, 166, 548, 948, SMALL, muted, status);
            } else {
                format_mib(rate, sizeof(rate), v->transfer_speed);
                snprintf(status, sizeof(status), "%s %s | tamanho total desconhecido",
                         v->transfer ? "Baixado" : "Processado", downloaded);
                text(s, 166, 519, 948, SMALL, white, status);
                snprintf(status, sizeof(status), "Velocidade %s/s | tempo restante indisponivel", rate);
                text(s, 166, 548, 948, SMALL, muted, status);
            }
        } else if (v->total) {
            snprintf(status, sizeof(status), "Progresso: %llu de %llu",
                     (unsigned long long)v->step, (unsigned long long)v->total);
            text(s, 166, 519, 948, SMALL, white, status);
            text(s, 166, 548, 948, SMALL, muted, "O nome do arquivo atual aparece acima");
        } else {
            text(s, 166, 519, 948, SMALL, white, "Operacao em andamento");
            text(s, 166, 548, 948, SMALL, muted, "Aguarde; os arquivos do cartao estao sendo preparados");
        }
    }
}

static void catalog_entry(Surface s, const UiView *v)
{
    const Asset *asset = &v->catalog->assets[v->selected];
    box(s, 129, 148, 1022, 436, border, panel);
    fill(s, 166, 188, 44, 3, amber);
    text(s, 164, 213, 950, SUBTITLE, white, asset->title);
    text(s, 166, 272, 610, LABEL, amber, asset->author);
    right_text(s, 1114, 278, 316, SMALL, muted, asset->release);
    text(s, 166, 318, 948, SMALL, muted, "Jogo");
    text(s, 166, 341, 948, BODY, white, *asset->game ? asset->game : asset->title);
    if (*asset->note)
        paragraph(s, 166, 379, 948, SMALL, white, asset->note, 4);
}

static void catalog_confirm(Surface s, const UiView *v)
{
    const Asset *asset = &v->catalog->assets[v->selected];
    box(s, 112, 128, 1056, 496, border, panel);
    text(s, 148, 151, 975, SUBTITLE, white, "Confirmar seleção");
    text(s, 149, 207, 973, SMALL, muted, "Jogo");
    text(s, 149, 234, 973, LABEL, white, *asset->game ? asset->game : asset->title);
    text(s, 149, 290, 973, SMALL, muted, "Versão do jogo exigida");
    paragraph(s, 149, 318, 973, LABEL, amber,
              *asset->requirement ? asset->requirement : "Não confirmada. Confira as instruções do projeto.", 2);
    if (*asset->evidence)
        paragraph(s, 149, 395, 973, SMALL, muted, asset->evidence, 2);
    text(s, 149, 460, 973, SMALL, muted, "Arquivo");
    paragraph(s, 149, 487, 973, BODY, white, *asset->name ? asset->name : "Download não disponível no catálogo", 3);
}

void ui_render(uint32_t *pixels, unsigned stride, const UiView *view)
{
    Surface s = { pixels, stride };
    frame(s, view);
    if (view->screen == UI_STATUS)
        system_status(s, view);
    else if (view->screen == UI_HOME)
        dashboard(s, view->channel);
    else if (view->screen == UI_FILES)
        files(s, view);
    else if (view->screen == UI_CATALOG_ENTRY)
        catalog_entry(s, view);
    else if (view->screen == UI_CATALOG_CONFIRM)
        catalog_confirm(s, view);
    else
        details(s, view);
}
