#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <vita2d.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
#include "psv_cleaner_core.h"
#include "psv_cleaner_lang.h"
#include "psv_cleaner_tools.h"

#define APP_VERSION "v1.19"
#define TOTAL_CATEGORIES OPTION_COUNT
#define TOOLS_MENU_COUNT 11

static vita2d_pgf *g_draw_font = NULL;
static int g_animFrame = 0;
static ThemeColors g_theme;
static SceTouchPanelInfo g_touchPanel;

static int g_batPct = 100;
static int g_batChg = 0;

static char g_toastTitle[64] = "";
static char g_toastMsg[128] = "";
static int g_toastTimer = 0;
static int g_toastKind = 0;

static char s_sessionLogLines[SESSION_LOG_MAX_LINES][160];
static int s_sessionLogCount = 0;

static int isLatinChar(unsigned int c) {
    return c < 0x3000;
}

void drawProgressBar(vita2d_pgf *font, int percent);

void gpuMemoryCleanup() {
    vita2d_wait_rendering_done();
}

void showNotificationKind(const char *title, const char *message, int kind) {
    safe_strncpy(g_toastTitle, title ? title : "PSV Cleaner", sizeof(g_toastTitle));
    safe_strncpy(g_toastMsg, message ? message : "", sizeof(g_toastMsg));
    g_toastKind = kind;
    g_toastTimer = 210;
}

void showNotification(const char *title, const char *message) {
    showNotificationKind(title, message, 1);
}

void formatSize(unsigned long long size, char *out, size_t outSize) {
    if (size < 1024ULL)
        snprintf(out, outSize, "%llu B", size);
    else if (size < (1024ULL * 1024))
        snprintf(out, outSize, "%.1f KB", size / 1024.0);
    else if (size < (1024ULL * 1024 * 1024))
        snprintf(out, outSize, "%.2f MB", size / (1024.0 * 1024));
    else
        snprintf(out, outSize, "%.2f GB", size / (1024.0 * 1024 * 1024));
}

static int lerpChannel(int a, int b, int num, int den) {
    return a + ((b - a) * num) / den;
}

void drawBackground() {
    int r1 = g_theme.bg_primary & 0xFF;
    int g1 = (g_theme.bg_primary >> 8) & 0xFF;
    int b1 = (g_theme.bg_primary >> 16) & 0xFF;
    int r2 = g_theme.bg_secondary & 0xFF;
    int g2 = (g_theme.bg_secondary >> 8) & 0xFF;
    int b2 = (g_theme.bg_secondary >> 16) & 0xFF;

    for (int row = 0; row < 544; row += 8) {
        int r = lerpChannel(r1, r2, row, 544);
        int g = lerpChannel(g1, g2, row, 544);
        int b = lerpChannel(b1, b2, row, 544);
        vita2d_draw_rectangle(0, row, 960, 8, RGBA(r, g, b, 255));
    }
    vita2d_draw_fill_circle(110, 70, 170, g_theme.bg_glow1);
    vita2d_draw_fill_circle(880, 500, 200, g_theme.bg_glow2);
}

void drawCardBorder(int x, int y, int w, int h, int color) {
    vita2d_draw_rectangle(x, y, w, 1, color);
    vita2d_draw_rectangle(x, y + h - 1, w, 1, color);
    vita2d_draw_rectangle(x, y, 1, h, color);
    vita2d_draw_rectangle(x + w - 1, y, 1, h, color);
}

void drawCard(int x, int y, int w, int h) {
    vita2d_draw_rectangle(x + 2, y + 3, w, h, RGBA(0, 0, 0, 72));
    vita2d_draw_rectangle(x, y, w, h, g_theme.card);
    vita2d_draw_rectangle(x + 1, y + 1, w - 2, 1, RGBA(255, 255, 255, 20));
    drawCardBorder(x, y, w, h, g_theme.border);
}

static void drawGaugeBar(int x, int y, int w, int h, int percent, int fillColor) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    vita2d_draw_rectangle(x, y, w, h, g_theme.card_dark);
    vita2d_draw_rectangle(x + 1, y + 1, w - 2, 2, RGBA(0, 0, 0, 65));
    drawCardBorder(x, y, w, h, g_theme.border);
    int innerW = w - 2;
    int fillW = (percent * innerW) / 100;
    if (fillW > innerW) fillW = innerW;
    if (fillW > 0) {
        vita2d_draw_rectangle(x + 1, y + 1, fillW, h - 2, fillColor);
        int shineH = (h - 2) / 3;
        if (shineH < 2) shineH = 2;
        vita2d_draw_rectangle(x + 1, y + 1, fillW, shineH, RGBA(255, 255, 255, 48));
        if (fillW >= 3 && percent < 100) {
            vita2d_draw_rectangle(x + 1 + fillW - 2, y + 1, 2, h - 2, RGBA(255, 255, 255, 130));
        }
    }
}

static void drawBatteryIcon(int x, int y, int pct, int charging) {
    int col = pct <= 18 ? g_theme.danger : (pct <= 35 ? g_theme.warning : g_theme.success);
    if (charging) col = RGBA(56, 189, 248, 255);

    vita2d_draw_rectangle(x, y, 28, 14, g_theme.card_solid);
    drawCardBorder(x, y, 28, 14, g_theme.text_secondary);
    vita2d_draw_rectangle(x + 28, y + 4, 3, 6, g_theme.text_secondary);

    int maxFill = 24;
    int fillW = (pct * maxFill) / 100;
    if (pct > 0 && fillW < 3) fillW = 3;
    if (fillW > maxFill) fillW = maxFill;
    if (fillW > 0) {
        vita2d_draw_rectangle(x + 2, y + 2, fillW, 10, col);
        vita2d_draw_rectangle(x + 2, y + 2, fillW, 3, RGBA(255, 255, 255, 65));
    }
    vita2d_draw_rectangle(x + 10, y + 2, 1, 10, RGBA(0, 0, 0, 45));
    vita2d_draw_rectangle(x + 18, y + 2, 1, 10, RGBA(0, 0, 0, 45));

    if (charging) {
        int bx = x + 13;
        int by = y + 2;
        int bolt = RGBA(250, 204, 21, 255);
        vita2d_draw_line(bx + 2, by, bx - 2, by + 5, bolt);
        vita2d_draw_line(bx - 2, by + 5, bx + 2, by + 5, bolt);
        vita2d_draw_line(bx + 2, by + 5, bx - 1, by + 10, bolt);
        vita2d_draw_line(bx + 3, by, bx - 1, by + 5, bolt);
    }
}

static void drawMiniShield(int cx, int cy, int col, int isDry) {
    vita2d_draw_rectangle(cx - 5, cy - 6, 10, 7, col);
    vita2d_draw_line(cx - 5, cy + 1, cx, cy + 6, col);
    vita2d_draw_line(cx + 5, cy + 1, cx, cy + 6, col);
    vita2d_draw_line(cx - 3, cy + 1, cx, cy + 4, col);
    vita2d_draw_line(cx + 3, cy + 1, cx, cy + 4, col);
    if (isDry) {
        vita2d_draw_rectangle(cx - 1, cy - 4, 2, 4, RGBA(20, 15, 0, 255));
        vita2d_draw_rectangle(cx - 1, cy + 1, 2, 2, RGBA(20, 15, 0, 255));
    } else {
        vita2d_draw_line(cx - 2, cy - 2, cx, cy, RGBA(6, 30, 20, 255));
        vita2d_draw_line(cx, cy, cx + 3, cy - 4, RGBA(6, 30, 20, 255));
    }
}

static void drawModeIcon(int cx, int cy, int modeIdx, int selected) {
    int ring = selected ? g_theme.accent : g_theme.border;
    int fg = selected ? g_theme.accent : g_theme.text_secondary;
    vita2d_draw_fill_circle(cx, cy, 17, selected ? g_theme.accent_soft : g_theme.card_dark);
    vita2d_draw_fill_circle(cx, cy, 15, g_theme.card_solid);
    vita2d_draw_line(cx - 14, cy - 6, cx - 14, cy + 6, ring);
    vita2d_draw_line(cx + 14, cy - 6, cx + 14, cy + 6, ring);

    if (modeIdx == 0) {
        vita2d_draw_line(cx + 2, cy - 8, cx - 4, cy + 1, fg);
        vita2d_draw_line(cx - 4, cy + 1, cx + 2, cy + 1, fg);
        vita2d_draw_line(cx + 2, cy + 1, cx - 2, cy + 9, fg);
        vita2d_draw_line(cx + 3, cy - 8, cx - 3, cy + 1, fg);
    } else if (modeIdx == 1) {
        for (int k = -1; k <= 1; k++) {
            vita2d_draw_rectangle(cx - 7, cy + k * 5 - 1, 14, 3, fg);
        }
    } else if (modeIdx == 2) {
        vita2d_draw_rectangle(cx - 7, cy - 5, 14, 2, fg);
        vita2d_draw_rectangle(cx - 7, cy + 3, 14, 2, fg);
        vita2d_draw_rectangle(cx - 4, cy - 8, 4, 7, fg);
        vita2d_draw_rectangle(cx + 1, cy, 4, 7, fg);
    } else if (modeIdx == 3) {
        drawMiniShield(cx, cy, selected ? g_theme.success : fg, 0);
    } else if (modeIdx == 4) {
        vita2d_draw_fill_circle(cx - 2, cy - 2, 6, fg);
        vita2d_draw_fill_circle(cx - 2, cy - 2, 3, g_theme.card_solid);
        vita2d_draw_line(cx + 2, cy + 2, cx + 8, cy + 8, fg);
        vita2d_draw_line(cx + 3, cy + 2, cx + 8, cy + 7, fg);
    } else {
        vita2d_draw_rectangle(cx - 8, cy + 1, 4, 6, fg);
        vita2d_draw_rectangle(cx - 2, cy - 4, 4, 11, fg);
        vita2d_draw_rectangle(cx + 4, cy - 7, 4, 14, fg);
    }
}

static void drawToolIcon(int cx, int cy, int toolIdx, int selected) {
    int fg = selected ? g_theme.accent : g_theme.text_secondary;
    vita2d_draw_fill_circle(cx, cy, 18, selected ? g_theme.accent_soft : g_theme.card_dark);
    vita2d_draw_fill_circle(cx, cy, 16, g_theme.card_solid);

    if (toolIdx == 0) {
        vita2d_draw_rectangle(cx - 8, cy + 1, 4, 6, fg);
        vita2d_draw_rectangle(cx - 2, cy - 4, 4, 11, fg);
        vita2d_draw_rectangle(cx + 4, cy - 7, 4, 14, fg);
    } else if (toolIdx == 1) {
        drawMiniShield(cx, cy, selected ? g_theme.success : fg, 0);
    } else if (toolIdx == 2) {
        vita2d_draw_fill_circle(cx - 2, cy - 2, 6, fg);
        vita2d_draw_fill_circle(cx - 2, cy - 2, 3, g_theme.card_solid);
        vita2d_draw_line(cx + 2, cy + 2, cx + 8, cy + 8, fg);
    } else if (toolIdx == 3) {
        vita2d_draw_rectangle(cx - 8, cy - 7, 16, 6, fg);
        vita2d_draw_rectangle(cx - 8, cy + 1, 16, 6, fg);
        vita2d_draw_rectangle(cx - 5, cy - 5, 10, 2, g_theme.card_solid);
    } else if (toolIdx == 4) {
        vita2d_draw_rectangle(cx - 7, cy - 7, 14, 14, g_theme.card_dark);
        drawCardBorder(cx - 7, cy - 7, 14, 14, fg);
        vita2d_draw_rectangle(cx - 4, cy - 4, 8, 2, fg);
        vita2d_draw_rectangle(cx - 4, cy, 8, 2, fg);
        vita2d_draw_rectangle(cx - 4, cy + 4, 5, 2, fg);
    } else if (toolIdx == 5) {
        vita2d_draw_rectangle(cx - 7, cy - 4, 14, 12, g_theme.card_dark);
        drawCardBorder(cx - 7, cy - 4, 14, 12, selected ? g_theme.success : fg);
        vita2d_draw_rectangle(cx - 9, cy - 7, 18, 3, selected ? g_theme.success : fg);
    } else if (toolIdx == 6) {
        drawBatteryIcon(cx - 15, cy - 7, g_batPct, g_batChg);
    } else if (toolIdx == 7) {
        vita2d_draw_fill_circle(cx, cy, 9, fg);
        vita2d_draw_fill_circle(cx, cy, 7, g_theme.card_solid);
        vita2d_draw_line(cx, cy, cx, cy - 5, fg);
        vita2d_draw_line(cx, cy, cx + 4, cy + 2, fg);
    } else if (toolIdx == 8) {
        vita2d_draw_rectangle(cx - 6, cy - 1, 12, 8, fg);
        drawCardBorder(cx - 4, cy - 7, 8, 6, fg);
        vita2d_draw_rectangle(cx - 1, cy + 2, 2, 3, g_theme.card_solid);
    } else if (toolIdx == 9) {
        vita2d_draw_line(cx, cy - 7, cx, cy + 3, selected ? g_theme.success : fg);
        vita2d_draw_line(cx + 1, cy - 7, cx + 1, cy + 3, selected ? g_theme.success : fg);
        vita2d_draw_line(cx - 4, cy - 1, cx, cy + 4, selected ? g_theme.success : fg);
        vita2d_draw_line(cx + 4, cy - 1, cx, cy + 4, selected ? g_theme.success : fg);
        vita2d_draw_rectangle(cx - 7, cy + 6, 14, 2, selected ? g_theme.success : fg);
    } else {
        vita2d_draw_fill_circle(cx, cy, 9, fg);
        vita2d_draw_fill_circle(cx, cy, 7, g_theme.card_solid);
        vita2d_draw_rectangle(cx - 1, cy - 5, 2, 2, fg);
        vita2d_draw_rectangle(cx - 1, cy - 1, 2, 6, fg);
    }
}

void drawCheckBox(int x, int y, int size, int checked) {
    if (checked) {
        vita2d_draw_rectangle(x, y, size, size, g_theme.success);
        int ink = RGBA(6, 30, 20, 255);
        vita2d_draw_line(x + 3, y + size / 2, x + size / 2 - 1, y + size - 4, ink);
        vita2d_draw_line(x + 3, y + size / 2 + 1, x + size / 2 - 1, y + size - 3, ink);
        vita2d_draw_line(x + size / 2 - 1, y + size - 4, x + size - 3, y + 4, ink);
        vita2d_draw_line(x + size / 2 - 1, y + size - 3, x + size - 3, y + 5, ink);
    } else {
        vita2d_draw_rectangle(x, y, size, size, g_theme.card_dark);
        drawCardBorder(x, y, size, size, g_theme.border);
    }
}

void drawCenteredText(vita2d_pgf *font, int cx, int y, int color, float scale, const char *text) {
    int w = vita2d_pgf_text_width(font, scale, text);
    if (w <= 0) w = (int)(strlen(text) * 9 * scale);
    vita2d_pgf_draw_text(font, cx - w / 2, y, color, scale, text);
}

void drawHeader(vita2d_pgf *font, const char *title, const char *subtitle) {
    vita2d_draw_rectangle(36, 30, 8, 42, g_theme.accent_soft);
    vita2d_draw_rectangle(40, 34, 5, 36, g_theme.accent);
    vita2d_pgf_draw_text(font, 58, 59, g_theme.text_primary, 1.50f, title);
    if (subtitle) {
        vita2d_pgf_draw_text(font, 58, 82, g_theme.text_secondary, 0.82f, subtitle);
    }

    int badgeX = 602;
    if (isDryRunEnabled()) {
        vita2d_draw_rectangle(badgeX, 37, 102, 24, RGBA(202, 138, 4, 48));
        drawCardBorder(badgeX, 37, 102, 24, g_theme.warning);
        drawMiniShield(badgeX + 14, 49, g_theme.warning, 1);
        vita2d_pgf_draw_text(font, badgeX + 26, 54, g_theme.warning, 0.70f, "DRY-RUN");
    } else if (isQuarantineEnabled()) {
        vita2d_draw_rectangle(badgeX, 37, 102, 24, RGBA(52, 211, 153, 32));
        drawCardBorder(badgeX, 37, 102, 24, g_theme.success);
        drawMiniShield(badgeX + 14, 49, g_theme.success, 0);
        vita2d_pgf_draw_text(font, badgeX + 26, 54, g_theme.success, 0.70f, "SAFE-BIN");
    }

    int pct = g_batPct < 0 ? 0 : (g_batPct > 100 ? 100 : g_batPct);
    char batStr[16];
    snprintf(batStr, sizeof(batStr), "%d%%", pct);
    int batCol = pct <= 20 ? g_theme.danger : (g_batChg ? RGBA(56, 189, 248, 255) : g_theme.text_primary);
    vita2d_draw_rectangle(714, 37, 128, 24, g_theme.card_dark);
    drawCardBorder(714, 37, 128, 24, g_batChg ? g_theme.accent_dim : g_theme.border);
    drawBatteryIcon(722, 42, pct, g_batChg);
    vita2d_pgf_draw_text(font, 762, 54, batCol, 0.74f, batStr);

    vita2d_draw_rectangle(850, 37, 70, 24, g_theme.card_dark);
    drawCardBorder(850, 37, 70, 24, g_theme.border);
    drawCenteredText(font, 885, 54, g_theme.accent, 0.74f, APP_VERSION);

    vita2d_draw_rectangle(40, 94, 880, 1, g_theme.border);
    vita2d_draw_rectangle(40, 95, 880, 1, RGBA(255, 255, 255, 14));
}

void drawFooterBar() {
    vita2d_draw_rectangle(0, 495, 960, 49, g_theme.card_dark);
    vita2d_draw_rectangle(0, 495, 960, 2, g_theme.accent_dim);
    vita2d_draw_rectangle(0, 497, 960, 1, RGBA(255, 255, 255, 22));
}

void drawButtonHint(vita2d_pgf *font, int x, int y, const char *buttonText, const char *actionText) {
    int glyphColor = g_theme.text_secondary;
    int kind = 0;

    if (strcmp(buttonText, "X") == 0) {
        glyphColor = RGBA(96, 165, 250, 255);
        kind = 1;
    } else if (strcmp(buttonText, "O") == 0) {
        glyphColor = RGBA(248, 113, 113, 255);
        kind = 2;
    } else if (strcmp(buttonText, "T") == 0 || strcmp(buttonText, "△") == 0) {
        glyphColor = RGBA(74, 222, 128, 255);
        kind = 3;
    } else if (strcmp(buttonText, "S") == 0 || strcmp(buttonText, "□") == 0 || strcmp(buttonText, "■") == 0) {
        glyphColor = RGBA(244, 114, 182, 255);
        kind = 4;
    } else if (strcmp(buttonText, "↕") == 0 || strcmp(buttonText, "↔") == 0) {
        glyphColor = g_theme.accent;
        kind = 5;
    } else if (strcmp(buttonText, "SEL") == 0 || strcmp(buttonText, "SELECT") == 0) {
        glyphColor = g_theme.text_primary;
        kind = 6;
    } else if (strcmp(buttonText, "START") == 0) {
        glyphColor = g_theme.text_primary;
        kind = 7;
    } else if (strcmp(buttonText, "L") == 0) {
        glyphColor = g_theme.accent;
        kind = 8;
    } else if (strcmp(buttonText, "R") == 0) {
        glyphColor = g_theme.accent;
        kind = 9;
    } else if (strcmp(buttonText, "L/R") == 0) {
        glyphColor = g_theme.accent;
        kind = 10;
    }

    int textX = x + 28;

    if (kind >= 1 && kind <= 5) {
        int cx = x + 11;
        int cy = y - 6;

        vita2d_draw_fill_circle(cx, cy, 11, g_theme.border);
        vita2d_draw_fill_circle(cx, cy, 9, g_theme.card_solid);

        if (kind == 1) {
            for (int i = -1; i <= 1; i++) {
                vita2d_draw_line(cx - 4, cy - 4 + i, cx + 4, cy + 4 + i, glyphColor);
                vita2d_draw_line(cx - 4, cy + 4 + i, cx + 4, cy - 4 + i, glyphColor);
            }
        } else if (kind == 2) {
            vita2d_draw_fill_circle(cx, cy, 6, glyphColor);
            vita2d_draw_fill_circle(cx, cy, 3, g_theme.card_solid);
        } else if (kind == 3) {
            for (int i = 0; i <= 1; i++) {
                vita2d_draw_line(cx, cy - 5 + i, cx - 5, cy + 4 + i, glyphColor);
                vita2d_draw_line(cx, cy - 5 + i, cx + 5, cy + 4 + i, glyphColor);
                vita2d_draw_line(cx - 5, cy + 4 + i, cx + 5, cy + 4 + i, glyphColor);
            }
        } else if (kind == 4) {
            vita2d_draw_rectangle(cx - 4, cy - 4, 9, 2, glyphColor);
            vita2d_draw_rectangle(cx - 4, cy + 2, 9, 2, glyphColor);
            vita2d_draw_rectangle(cx - 4, cy - 4, 2, 8, glyphColor);
            vita2d_draw_rectangle(cx + 3, cy - 4, 2, 8, glyphColor);
        } else if (kind == 5) {
            vita2d_draw_rectangle(cx - 2, cy - 6, 4, 12, glyphColor);
            vita2d_draw_rectangle(cx - 6, cy - 2, 12, 4, glyphColor);
            vita2d_draw_rectangle(cx - 2, cy - 2, 4, 4, g_theme.card_solid);
        }
    } else if (kind == 6 || kind == 7) {
        const char *lbl = (kind == 6) ? "SELECT" : "START";
        int pw = (kind == 6) ? 46 : 42;
        int py = y - 16;
        int r = 9;
        vita2d_draw_fill_circle(x + r, py + r, r, g_theme.border);
        vita2d_draw_fill_circle(x + pw - r, py + r, r, g_theme.border);
        vita2d_draw_rectangle(x + r, py, pw - r * 2, 18, g_theme.border);
        vita2d_draw_fill_circle(x + r, py + r, r - 2, g_theme.card_solid);
        vita2d_draw_fill_circle(x + pw - r, py + r, r - 2, g_theme.card_solid);
        vita2d_draw_rectangle(x + r, py + 2, pw - r * 2, 14, g_theme.card_solid);
        drawCenteredText(font, x + pw / 2, y - 2, glyphColor, 0.58f, lbl);
        textX = x + pw + 6;
    } else if (kind == 8 || kind == 9) {
        int pw = 28;
        int py = y - 17;
        vita2d_draw_rectangle(x, py + 2, pw, 17, g_theme.card_solid);
        vita2d_draw_rectangle(x + (kind == 8 ? 5 : 0), py, pw - 5, 19, g_theme.card_solid);
        drawCardBorder(x, py + 2, pw, 17, glyphColor);
        vita2d_draw_rectangle(x + (kind == 8 ? 6 : 2), py + 2, pw - 8, 2, RGBA(255, 255, 255, 80));
        drawCenteredText(font, x + pw / 2, y - 2, g_theme.text_primary, 0.72f, kind == 8 ? "L" : "R");
        textX = x + pw + 6;
    } else if (kind == 10) {
        int pw = 42;
        int py = y - 17;
        vita2d_draw_rectangle(x, py + 2, 18, 17, g_theme.card_solid);
        drawCardBorder(x, py + 2, 18, 17, glyphColor);
        drawCenteredText(font, x + 9, y - 2, g_theme.text_primary, 0.66f, "L");
        vita2d_draw_rectangle(x + 22, py + 2, 18, 17, g_theme.card_solid);
        drawCardBorder(x + 22, py + 2, 18, 17, glyphColor);
        drawCenteredText(font, x + 31, y - 2, g_theme.text_primary, 0.66f, "R");
        textX = x + pw + 6;
    } else {
        char chip[12];
        safe_strncpy(chip, buttonText, sizeof(chip));
        int chipW = vita2d_pgf_text_width(font, 0.68f, chip) + 12;
        if (chipW < 26) chipW = 26;
        vita2d_draw_rectangle(x, y - 16, chipW, 18, g_theme.card_solid);
        drawCardBorder(x, y - 16, chipW, 18, g_theme.border);
        drawCenteredText(font, x + chipW / 2, y - 2, glyphColor, 0.68f, chip);
        textX = x + chipW + 6;
    }

    vita2d_pgf_draw_text(font, textX, y, g_theme.text_secondary, 0.78f, actionText);
}

void drawToastOverlay(vita2d_pgf *font) {
    if (g_toastTimer <= 0) return;
    g_toastTimer--;

    int accentCol = g_theme.accent;
    if (g_toastKind == 1) accentCol = g_theme.success;
    else if (g_toastKind == 2) accentCol = g_theme.warning;
    else if (g_toastKind == 3) accentCol = g_theme.danger;

    int x = 520, y = 14, w = 420, h = 58;
    vita2d_draw_rectangle(x, y, w, h, g_theme.card_solid);
    drawCardBorder(x, y, w, h, accentCol);
    vita2d_draw_rectangle(x, y, 5, h, accentCol);

    vita2d_pgf_draw_text(font, x + 16, y + 23, g_theme.text_primary, 0.85f, g_toastTitle);
    vita2d_pgf_draw_text(font, x + 16, y + 45, g_theme.text_secondary, 0.72f, g_toastMsg);
}

void drawSpinnerDots(int cx, int cy, int radius) {
    int step = (g_animFrame / 4) % 8;
    int r = g_theme.accent & 0xFF;
    int g = (g_theme.accent >> 8) & 0xFF;
    int b = (g_theme.accent >> 16) & 0xFF;
    for (int i = 0; i < 8; i++) {
        float angle = i * 0.785398f;
        int px = cx + (int)(radius * cosf(angle));
        int py = cy + (int)(radius * sinf(angle));
        int alpha = 55 + (((i - step + 8) % 8) * 25);
        if (alpha > 255) alpha = 255;
        vita2d_draw_fill_circle(px, py, 4, RGBA(r, g, b, alpha));
    }
}

void drawSpinner(vita2d_pgf *font, int cx, int cy, const char *label) {
    drawSpinnerDots(cx, cy, 22);
    drawCenteredText(font, cx, cy + 48, g_theme.text_secondary, 1.0f, label);
}

void drawProgressBar(vita2d_pgf *font, int percent) {
    drawBackground();

    drawCard(230, 150, 500, 250);
    vita2d_draw_rectangle(231, 151, 498, 3, isDryRunEnabled() ? g_theme.warning : g_theme.accent);

    drawCenteredText(font, 480, 195, g_theme.text_primary, 1.4f, TR(TXT_APP_NAME));

    if (isEmergencyStopRequested()) {
        drawCenteredText(font, 480, 230, g_theme.danger, 1.0f, TR(TXT_STOPPING_OP));
    } else if (isDryRunEnabled()) {
        drawCenteredText(font, 480, 230, g_theme.warning, 0.96f, "DRY-RUN SIMULATION...");
    } else {
        drawCenteredText(font, 480, 230, g_theme.accent, 1.0f, TR(TXT_CLEANING_PROGRESS));
    }

    int barX = 270, barY = 256, barW = 420, barH = 18;
    drawGaugeBar(barX, barY, barW, barH, percent, isDryRunEnabled() ? g_theme.warning : g_theme.accent);

    char text[32];
    snprintf(text, sizeof(text), "%d%%", percent);
    drawCenteredText(font, 480, 306, g_theme.text_primary, 1.3f, text);

    char filesText[64];
    snprintf(filesText, sizeof(filesText), "%s: %d", TR(TXT_FILES_DELETED), getDeletedFilesCount());
    drawCenteredText(font, 480, 336, g_theme.text_secondary, 0.85f, filesText);

    const char *stage;
    if (percent < 30) stage = TR(TXT_STAGE_SCANNING);
    else if (percent < 70) stage = TR(TXT_STAGE_DELETING);
    else stage = TR(TXT_STAGE_FINALIZING);

    drawSpinnerDots(280, 366, 9);
    vita2d_pgf_draw_text(font, 300, 372, g_theme.text_secondary, 0.9f, stage);

    drawFooterBar();
    if (isEmergencyStopRequested()) {
        drawCenteredText(font, 480, 526, g_theme.danger, 0.9f, TR(TXT_ESTOP_WAIT));
    } else {
        drawButtonHint(font, 350, 526, "O", TR(TXT_ESTOP_BTN));
    }
}

typedef struct {
    int selected;
    int total_options;
    int scrollOffset;
    int enabled[TOTAL_CATEGORIES];
} MenuOptions;

typedef struct {
    FileList *fileList;
    int *visibleIndices;
    int visibleCount;
    int visibleCapacity;
    int scrollOffset;
    int selectedRow;
    SortMode sortMode;
    char fileFilter[16];
    char searchQuery[64];
    unsigned long long totalVisibleSize;
} PreviewState;

typedef struct {
    AppList *appList;
    int *visibleIndices;
    int visibleCount;
    int visibleCapacity;
    int scrollOffset;
    int selectedRow;
    int showAppList;
    SortMode sortMode;
    char searchQuery[64];
} AppListState;

typedef enum {
    PROFILE_QUICK = 0,
    PROFILE_COMPLETE,
    PROFILE_SELECTIVE,
    PROFILE_SMART,
    PROFILE_ORPHAN,
    PROFILE_ANALYZER
} CleaningProfile;

typedef enum {
    RESULT_NONE = 0,
    RESULT_CLEAN_DONE = 1,
    RESULT_INTERRUPTED = 2,
    RESULT_APP_CLEANED = 3
} ResultKind;

static void truncateMiddleOrTail(const char *src, char *dst, size_t maxChars) {
    size_t len = strlen(src);
    if (len <= maxChars) {
        strcpy(dst, src);
        return;
    }
    if (maxChars <= 3) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, maxChars - 3);
    dst[maxChars - 3] = '.';
    dst[maxChars - 2] = '.';
    dst[maxChars - 1] = '.';
    dst[maxChars] = '\0';
}

static int isSpecialOptionIndex(int index) {
    return index == 8 || index == 14 || index == 15;
}

void syncMenuToGlobals(MenuOptions *menu) {
    cleanSystem = menu->enabled[0];
    cleanHomebrewCaches = menu->enabled[1];
    cleanAllAppsTempFiles = menu->enabled[2];
    cleanCrashDumps = menu->enabled[3];
    cleanEmptyDirs = menu->enabled[4];
    cleanOrphanedData = menu->enabled[5];
    cleanOrphanedDLC = menu->enabled[6];
    cleanEmptyLiveareaBubbles = menu->enabled[7];

    excludePictureFolder = menu->enabled[9];
    excludeVideoFolder = menu->enabled[10];
    excludeVpkFiles = menu->enabled[11];

    __atomic_store_n(&quarantineMode, menu->enabled[12] ? 1 : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&dryRunMode, menu->enabled[13] ? 1 : 0, __ATOMIC_RELEASE);

    invalidateSpaceCache();
}

void syncGlobalsToMenu(MenuOptions *menu) {
    menu->enabled[0] = cleanSystem;
    menu->enabled[1] = cleanHomebrewCaches;
    menu->enabled[2] = cleanAllAppsTempFiles;
    menu->enabled[3] = cleanCrashDumps;
    menu->enabled[4] = cleanEmptyDirs;
    menu->enabled[5] = cleanOrphanedData;
    menu->enabled[6] = cleanOrphanedDLC;
    menu->enabled[7] = cleanEmptyLiveareaBubbles;
    menu->enabled[8] = 1;
    menu->enabled[9] = excludePictureFolder;
    menu->enabled[10] = excludeVideoFolder;
    menu->enabled[11] = excludeVpkFiles;
    menu->enabled[12] = quarantineMode;
    menu->enabled[13] = dryRunMode;
    menu->enabled[14] = 1;
    menu->enabled[15] = 1;
}

void initMenuOptions(MenuOptions *menu, CleaningProfile profile) {
    menu->selected = 0;
    menu->scrollOffset = 0;
    menu->total_options = TOTAL_CATEGORIES;

    switch (profile) {
        case PROFILE_QUICK:
            for (int i = 0; i < TOTAL_CATEGORIES; i++) {
                menu->enabled[i] = 0;
            }
            menu->enabled[0] = 1;
            menu->enabled[1] = 1;
            menu->enabled[2] = 1;
            menu->enabled[3] = 1;
            menu->enabled[4] = 1;
            menu->enabled[9] = 1;
            menu->enabled[10] = 1;
            menu->enabled[11] = 1;
            menu->enabled[12] = quarantineMode;
            menu->enabled[13] = dryRunMode;
            break;

        case PROFILE_COMPLETE:
            for (int i = 0; i < TOTAL_CATEGORIES; i++) {
                menu->enabled[i] = 1;
            }
            menu->enabled[9] = 1;
            menu->enabled[10] = 1;
            menu->enabled[11] = 1;
            menu->enabled[12] = quarantineMode;
            menu->enabled[13] = dryRunMode;
            break;

        case PROFILE_SELECTIVE:
        default:
            syncGlobalsToMenu(menu);
            return;
    }

    syncMenuToGlobals(menu);
}

void drawScrollbar(int x, int y, int height, int visible, int total, int offset) {
    if (total <= visible) return;
    vita2d_draw_rectangle(x, y, 8, height, g_theme.card_dark);
    int thumbH = (visible * height) / total;
    if (thumbH < 12) thumbH = 12;
    int thumbY = y + (offset * (height - thumbH)) / (total - visible);
    vita2d_draw_rectangle(x, thumbY, 8, thumbH, g_theme.accent_dim);
}

static void rebuildPreviewView(PreviewState *preview) {
    preview->visibleCount = 0;
    preview->totalVisibleSize = 0;
    if (!preview->fileList || preview->fileList->count <= 0) return;

    if (preview->fileList->count > preview->visibleCapacity) {
        int *nv = (int *)realloc(preview->visibleIndices, sizeof(int) * preview->fileList->count);
        if (!nv) return;
        preview->visibleIndices = nv;
        preview->visibleCapacity = preview->fileList->count;
    }

    for (int i = 0; i < preview->fileList->count; i++) {
        const char *path = preview->fileList->files[i].path;
        const char *fn = strrchr(path, '/');
        fn = fn ? fn + 1 : path;
        if (matchesFileFilter(fn, preview->fileFilter) && matchesFileSearch(path, preview->searchQuery)) {
            preview->visibleIndices[preview->visibleCount++] = i;
            preview->totalVisibleSize += preview->fileList->files[i].size;
        }
    }

    if (preview->selectedRow >= preview->visibleCount) {
        preview->selectedRow = preview->visibleCount > 0 ? preview->visibleCount - 1 : 0;
    }
    if (preview->scrollOffset > preview->selectedRow) {
        preview->scrollOffset = preview->selectedRow;
    }
}

static void rebuildAppView(AppListState *appState) {
    appState->visibleCount = 0;
    if (!appState->appList || appState->appList->count <= 0) return;

    if (appState->appList->count > appState->visibleCapacity) {
        int *nv = (int *)realloc(appState->visibleIndices, sizeof(int) * appState->appList->count);
        if (!nv) return;
        appState->visibleIndices = nv;
        appState->visibleCapacity = appState->appList->count;
    }

    for (int i = 0; i < appState->appList->count; i++) {
        if (appState->searchQuery[0] == '\0' ||
            matchesFileSearch(appState->appList->apps[i].titleId, appState->searchQuery) ||
            matchesFileSearch(appState->appList->apps[i].appName, appState->searchQuery)) {
            appState->visibleIndices[appState->visibleCount++] = i;
        }
    }

    if (appState->selectedRow >= appState->visibleCount) {
        appState->selectedRow = appState->visibleCount > 0 ? appState->visibleCount - 1 : 0;
    }
    if (appState->scrollOffset > appState->selectedRow) {
        appState->scrollOffset = appState->selectedRow;
    }
}

static int countPreviewSelected(const PreviewState *preview) {
    if (!preview->fileList) return 0;
    int c = 0;
    for (int i = 0; i < preview->fileList->count; i++) {
        if (preview->fileList->files[i].selected) c++;
    }
    return c;
}

static unsigned long long sumPreviewSelectedSize(const PreviewState *preview) {
    if (!preview->fileList) return 0;
    unsigned long long s = 0;
    for (int i = 0; i < preview->fileList->count; i++) {
        if (preview->fileList->files[i].selected) s += preview->fileList->files[i].size;
    }
    return s;
}

static void utf8ToUtf16(const char *src, SceWChar16 *dst, size_t maxChars) {
    size_t i = 0;
    if (!src || maxChars == 0) return;
    while (*src && i + 1 < maxChars) {
        unsigned char c = (unsigned char)*src;
        if (c < 0x80) {
            dst[i++] = (SceWChar16)c;
            src++;
        } else if ((c & 0xE0) == 0xC0 && src[1]) {
            dst[i++] = (SceWChar16)(((c & 0x1F) << 6) | ((unsigned char)src[1] & 0x3F));
            src += 2;
        } else if ((c & 0xF0) == 0xE0 && src[1] && src[2]) {
            dst[i++] = (SceWChar16)(((c & 0x0F) << 12) | (((unsigned char)src[1] & 0x3F) << 6) | ((unsigned char)src[2] & 0x3F));
            src += 3;
        } else {
            src++;
        }
    }
    dst[i] = 0;
}

static void utf16ToUtf8(const SceWChar16 *src, char *dst, size_t maxBytes) {
    size_t o = 0;
    if (!src || maxBytes == 0) return;
    while (*src && o + 4 < maxBytes) {
        unsigned int c = (unsigned int)*src++;
        if (c < 0x80) {
            dst[o++] = (char)c;
        } else if (c < 0x800) {
            dst[o++] = (char)(0xC0 | (c >> 6));
            dst[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            dst[o++] = (char)(0xE0 | (c >> 12));
            dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            dst[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    dst[o] = '\0';
}

static int openImeKeyboard(vita2d_pgf *font, const char *title, const char *initialText, char *outUtf8, size_t outSize) {
    SceWChar16 titleW[128];
    SceWChar16 initW[128];
    SceWChar16 inputW[128];
    memset(titleW, 0, sizeof(titleW));
    memset(initW, 0, sizeof(initW));
    memset(inputW, 0, sizeof(inputW));

    utf8ToUtf16(title ? title : "Search", titleW, 127);
    utf8ToUtf16(initialText ? initialText : "", initW, 127);

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0;
    param.languagesForced = SCE_FALSE;
    param.type = SCE_IME_TYPE_BASIC_LATIN;
    param.option = SCE_IME_OPTION_NO_ASSISTANCE;
    param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    param.title = titleW;
    param.maxTextLength = (SceUInt32)(outSize < 127 ? outSize - 1 : 126);
    param.initialText = initW;
    param.inputTextBuffer = inputW;

    if (sceImeDialogInit(&param) < 0) {
        return 0;
    }

    int accepted = 0;
    while (1) {
        vita2d_start_drawing();
        vita2d_clear_screen();
        drawBackground();
        drawHeader(font, TR(TXT_APP_NAME), title);
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();

        SceCommonDialogStatus status = sceImeDialogGetStatus();
        if (status == SCE_COMMON_DIALOG_STATUS_FINISHED) {
            SceImeDialogResult result;
            memset(&result, 0, sizeof(result));
            sceImeDialogGetResult(&result);
            if (result.button == SCE_IME_DIALOG_BUTTON_ENTER) {
                utf16ToUtf8(inputW, outUtf8, outSize);
                accepted = 1;
            }
            break;
        }
        sceKernelDelayThread(16 * 1000);
    }

    sceImeDialogTerm();
    return accepted;
}

void drawMainScreen(vita2d_pgf *font, const char *spaceText, int spaceKnown, int homeCursor) {
    drawBackground();
    drawHeader(font, TR(TXT_APP_NAME), TR(TXT_APP_SUBTITLE));

    drawCard(40, 104, 452, 160);
    vita2d_draw_rectangle(41, 105, 450, 3, isDryRunEnabled() ? g_theme.warning : g_theme.accent);

    vita2d_pgf_draw_text(font, 60, 130, g_theme.text_secondary, 0.78f, TR(TXT_SYSTEM_STATUS));
    if (isDryRunEnabled()) {
        vita2d_pgf_draw_text(font, 60, 155, g_theme.warning, 1.02f, "DRY-RUN SIMULATION");
    } else {
        vita2d_pgf_draw_text(font, 60, 155, g_theme.success, 1.04f, TR(TXT_READY_CLEANUP));
    }

    vita2d_draw_rectangle(60, 168, 412, 1, g_theme.border);
    vita2d_pgf_draw_text(font, 60, 192, g_theme.text_secondary, 0.78f, TR(TXT_SPACE_TO_FREE));
    if (spaceKnown) {
        vita2d_pgf_draw_text(font, 60, 228, g_theme.accent, 1.48f, spaceText);
    } else {
        drawSpinnerDots(76, 216, 10);
        vita2d_pgf_draw_text(font, 100, 222, g_theme.text_secondary, 0.92f, TR(TXT_SCANNING));
    }

    LifetimeStats stats;
    historyGetLifetimeStats(&stats);
    char totalFreedBuf[32];
    formatSize(stats.totalBytesFreed, totalFreedBuf, sizeof(totalFreedBuf));
    char statsLine[128];
    snprintf(statsLine, sizeof(statsLine), "Bin: %s | Runs: %u (%s)",
             isQuarantineEnabled() ? "ON" : "OFF", stats.totalCleanups, totalFreedBuf);
    vita2d_pgf_draw_text(font, 60, 253, g_theme.text_faint, 0.72f, statsLine);

    drawCard(508, 104, 412, 160);
    vita2d_draw_rectangle(509, 105, 410, 3, g_theme.accent_dim);
    vita2d_pgf_draw_text(font, 526, 129, g_theme.text_primary, 0.84f, "STORAGE HEALTH");
    vita2d_draw_rectangle(526, 138, 376, 1, g_theme.border);

    int vCount = g_analyzerVolumeCount;
    if (vCount <= 0) {
        vita2d_pgf_draw_text(font, 526, 185, g_theme.text_faint, 0.80f, TR(TXT_NO_VOLUMES));
    } else {
        for (int i = 0; i < vCount && i < 3; i++) {
            AnalyzerVolumeState *v = &g_analyzerVolumes[i];
            int y = 144 + i * 33;
            char fStr[24], tStr[24];
            formatSize(v->freeSize, fStr, sizeof(fStr));
            formatSize(v->totalSize, tStr, sizeof(tStr));

            int lowUr0 = (strcasecmp(v->volume, "ur0:") == 0 && v->freeSize > 0 && v->freeSize < 100ULL * 1024ULL * 1024ULL);
            int barCol = g_theme.accent;
            if (lowUr0 || v->usedPercent >= 92) barCol = g_theme.danger;
            else if (v->usedPercent >= 82) barCol = g_theme.warning;

            char vHdr[128];
            snprintf(vHdr, sizeof(vHdr), "%.7s Free %.23s / %.23s (%d%%)", v->volume, fStr, tStr, v->usedPercent);
            vita2d_pgf_draw_text(font, 526, y + 12, lowUr0 ? g_theme.danger : g_theme.text_secondary, 0.68f, vHdr);
            drawGaugeBar(526, y + 17, 376, 9, v->usedPercent, barCol);
        }
    }

    char qStr[32], qLine[96];
    formatSize(quarantineTotalBytes(), qStr, sizeof(qStr));
    snprintf(qLine, sizeof(qLine), "Restore Bin: %d items (%s)", (int)g_quarantineCount, qStr);
    vita2d_pgf_draw_text(font, 526, 255, g_theme.text_secondary, 0.72f, qLine);

    const char *tileNames[6] = {
        TR(TXT_MODE_SMART),
        TR(TXT_BTN_PREVIEW_CLEAN),
        TR(TXT_SELECT_APP),
        TR(TXT_SELECT_MODE),
        TR(TXT_TOOLS_TITLE),
        TR(TXT_ADV_OPTIONS)
    };
    const char *tileSubs[6] = {
        "Safe 1-Click Cleanup",
        "Inspect temp & trash files",
        "Clean games, apps & ports",
        "Quick / Complete / Custom",
        "Bin, SysDiag & GitHub Update",
        "Safety, Theme & Language"
    };
    const int tileIcons[6] = {1, 3, 4, 2, 9, 8};

    for (int i = 0; i < 6; i++) {
        int col = i % 3;
        int row = i / 3;
        int tx = 40 + col * 299;
        int ty = 276 + row * 104;
        int tw = 282;
        int th = 94;
        int isSel = (i == homeCursor);

        vita2d_draw_rectangle(tx + 2, ty + 3, tw, th, RGBA(0, 0, 0, 72));
        vita2d_draw_rectangle(tx, ty, tw, th, isSel ? g_theme.card_solid : g_theme.card);
        drawCardBorder(tx, ty, tw, th, isSel ? g_theme.accent : g_theme.border);
        if (isSel) {
            vita2d_draw_rectangle(tx + 1, ty + 1, tw - 2, 4, i == 0 ? g_theme.success : g_theme.accent);
            vita2d_draw_rectangle(tx + 1, ty + 5, tw - 2, th - 6, g_theme.accent_soft);
        }

        drawToolIcon(tx + 32, ty + 47, tileIcons[i], isSel);
        vita2d_pgf_draw_text(font, tx + 62, ty + 38, isSel ? g_theme.text_primary : g_theme.text_secondary, 0.90f, tileNames[i]);

        char shortSub[36];
        safe_strncpy(shortSub, tileSubs[i], sizeof(shortSub));
        vita2d_pgf_draw_text(font, tx + 62, ty + 64, g_theme.text_faint, 0.70f, shortSub);
    }

    drawFooterBar();
    drawButtonHint(font, 120, 526, "↕", TR(TXT_BTN_NAVIGATE));
    drawButtonHint(font, 390, 526, "X", TR(TXT_BTN_CONFIRM));
    drawButtonHint(font, 690, 526, "O", TR(TXT_BTN_EXIT));
}

void drawProfileSelect(vita2d_pgf *font, CleaningProfile selected) {
    drawBackground();
    drawHeader(font, TR(TXT_SELECT_MODE), TR(TXT_SELECT_MODE_SUB));

    const char* names[] = {
        TR(TXT_MODE_QUICK),
        TR(TXT_MODE_COMPLETE),
        TR(TXT_MODE_SELECTIVE),
        TR(TXT_MODE_SMART),
        TR(TXT_MODE_ORPHAN),
        TR(TXT_MODE_ANALYZER)
    };
    const char* descs[] = {
        TR(TXT_DESC_QUICK),
        TR(TXT_DESC_COMPLETE),
        TR(TXT_DESC_SELECTIVE),
        TR(TXT_DESC_SMART),
        TR(TXT_DESC_ORPHAN),
        TR(TXT_DESC_ANALYZER)
    };
    const char* tags[] = {
        "FAST",
        "DEEP",
        "CUSTOM",
        "SMART",
        "ORPHAN",
        "STORAGE"
    };

    for (int i = 0; i < 6; i++) {
        int y = 110 + i * 62;
        int isSelected = (i == (int)selected);

        vita2d_draw_rectangle(112, y + 3, 740, 56, RGBA(0, 0, 0, 68));
        vita2d_draw_rectangle(110, y, 740, 56, isSelected ? g_theme.card_solid : g_theme.card);
        drawCardBorder(110, y, 740, 56, isSelected ? g_theme.accent : g_theme.border);

        if (isSelected) {
            vita2d_draw_rectangle(111, y + 1, 5, 54, g_theme.accent);
            vita2d_draw_rectangle(111, y + 1, 738, 54, g_theme.accent_soft);
        }

        drawModeIcon(142, y + 28, i, isSelected);

        int titleColor = isSelected ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 172, y + 26, titleColor, 1.02f, names[i]);
        vita2d_pgf_draw_text(font, 172, y + 46, g_theme.text_faint, 0.76f, descs[i]);

        int tagColor = isSelected ? g_theme.accent : g_theme.text_faint;
        vita2d_draw_rectangle(754, y + 16, 82, 24, g_theme.card_dark);
        drawCardBorder(754, y + 16, 82, 24, isSelected ? g_theme.accent_dim : g_theme.border);
        drawCenteredText(font, 795, y + 33, tagColor, 0.74f, tags[i]);
    }

    drawFooterBar();
    drawButtonHint(font, 180, 526, "↕", TR(TXT_BTN_NAVIGATE));
    drawButtonHint(font, 400, 526, "X", TR(TXT_BTN_CONFIRM));
    drawButtonHint(font, 620, 526, "O", TR(TXT_BTN_DASHBOARD));
}

void drawOptionsMenu(vita2d_pgf *font, MenuOptions *menu) {
    drawBackground();
    drawHeader(font, TR(TXT_ADV_OPTIONS), TR(TXT_ADV_OPTIONS_SUB));

    drawCard(80, 110, 800, 372);

    int maxVisible = 7;
    int startIdx = menu->scrollOffset;
    int endIdx = startIdx + maxVisible;
    if (endIdx > menu->total_options) endIdx = menu->total_options;

    for (int i = startIdx; i < endIdx; i++) {
        int displayIndex = i - startIdx;
        int y = 120 + displayIndex * 38;
        int isSelected = (i == menu->selected);

        if (isSelected) {
            vita2d_draw_rectangle(82, y, 780, 36, g_theme.selected);
            vita2d_draw_rectangle(82, y, 4, 36, g_theme.accent);
        }

        if (!isSpecialOptionIndex(i)) {
            drawCheckBox(112, y + 9, 18, menu->enabled[i]);
        }

        int textColor = isSelected ? g_theme.text_primary : (menu->enabled[i] ? g_theme.text_secondary : g_theme.text_faint);
        vita2d_pgf_draw_text(font, 152, y + 24, textColor, 0.94f, TR_OptionName(i));

        if (i == 14) {
            vita2d_pgf_draw_text(font, 710, y + 24, g_theme.accent, 0.84f, getThemeName(currentTheme));
        } else if (i == 15) {
            vita2d_pgf_draw_text(font, 710, y + 24, g_theme.accent, 0.84f, getLanguageName(languageMode));
        } else if (i != 8) {
            const char *stateText = menu->enabled[i] ? "ON" : "OFF";
            int stateColor = (i == 13 && menu->enabled[i]) ? g_theme.warning : (menu->enabled[i] ? g_theme.success : g_theme.text_faint);
            vita2d_pgf_draw_text(font, 815, y + 24, stateColor, 0.82f, stateText);
        }
    }

    drawScrollbar(868, 120, 260, maxVisible, menu->total_options, menu->scrollOffset);

    vita2d_draw_rectangle(100, 396, 760, 1, g_theme.border);
    vita2d_pgf_draw_text(font, 100, 422, g_theme.accent, 0.82f, TR(TXT_DETAILS));
    vita2d_pgf_draw_text(font, 100, 450, g_theme.text_secondary, 0.84f, TR_OptionDesc(menu->selected));

    drawFooterBar();
    drawButtonHint(font, 90, 526, "↕", TR(TXT_BTN_NAVIGATE));
    drawButtonHint(font, 320, 526, "X", TR(TXT_BTN_TOGGLE));
    drawButtonHint(font, 540, 526, "□", TR(TXT_BTN_PREVIEW));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawPreviewScreen(vita2d_pgf *font, PreviewState *preview, int scanning) {
    drawBackground();
    drawHeader(font, TR(TXT_PREVIEW), TR(TXT_PREVIEW_SUB));

    if (scanning) {
        drawSpinner(font, 480, 260, TR(TXT_SCANNING_FILES));
        drawFooterBar();
        return;
    }

    if (!preview->fileList || preview->fileList->count == 0) {
        drawCard(260, 210, 440, 100);
        drawCenteredText(font, 480, 268, g_theme.warning, 1.05f, TR(TXT_NO_TEMP_FILES));
        drawFooterBar();
        drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    const char* sortLabel = (preview->sortMode == SORT_BY_SIZE) ? TR(TXT_SORT_SIZE) : TR(TXT_SORT_NAME);
    char infoText[160];
    snprintf(infoText, sizeof(infoText), "%s: %s  |  %s: %s%s%s",
             TR(TXT_BTN_SORT), sortLabel,
             TR(TXT_BTN_FILTER),
             strlen(preview->fileFilter) > 0 ? preview->fileFilter : TR(TXT_FILTER_ALL),
             preview->searchQuery[0] ? "  |  Query: " : "",
             preview->searchQuery[0] ? preview->searchQuery : "");
    vita2d_pgf_draw_text(font, 40, 120, g_theme.text_secondary, 0.80f, infoText);

    int selCount = countPreviewSelected(preview);
    char totalText[128];
    char sizeBuf[32];
    if (selCount > 0) {
        formatSize(sumPreviewSelectedSize(preview), sizeBuf, sizeof(sizeBuf));
        snprintf(totalText, sizeof(totalText), "Sel: %d (%s)  |  Vis: %d/%d",
                 selCount, sizeBuf, preview->visibleCount, preview->fileList->count);
    } else {
        formatSize(preview->totalVisibleSize, sizeBuf, sizeof(sizeBuf));
        snprintf(totalText, sizeof(totalText), "Files: %d/%d  |  %s",
                 preview->visibleCount, preview->fileList->count, sizeBuf);
    }
    vita2d_pgf_draw_text(font, 595, 120, g_theme.success, 0.80f, totalText);

    if (preview->visibleCount == 0) {
        drawCard(240, 210, 480, 100);
        drawCenteredText(font, 480, 268, g_theme.warning, 1.0f, "No matching files for current filter/search.");
        drawFooterBar();
        drawButtonHint(font, 260, 526, "□", TR(TXT_BTN_ACTIONS));
        drawButtonHint(font, 580, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    int maxVisible = 13;
    int startIdx = preview->scrollOffset;
    int endIdx = startIdx + maxVisible;
    if (endIdx > preview->visibleCount) endIdx = preview->visibleCount;

    for (int i = startIdx; i < endIdx; i++) {
        int fileIdx = preview->visibleIndices[i];
        int rowIdx = i - startIdx;
        int y = 134 + rowIdx * 26;

        if (i == preview->selectedRow) {
            vita2d_draw_rectangle(40, y, 880, 25, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 25, g_theme.accent);
        } else if (rowIdx % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 25, g_theme.row_alt);
        }

        drawCheckBox(48, y + 5, 16, preview->fileList->files[fileIdx].selected);

        char displayPath[64];
        truncateMiddleOrTail(preview->fileList->files[fileIdx].path, displayPath, 58);

        int color = (i == preview->selectedRow) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 74, y + 19, color, 0.82f, displayPath);

        char sizeText[32];
        formatSize(preview->fileList->files[fileIdx].size, sizeText, sizeof(sizeText));
        vita2d_pgf_draw_text(font, 818, y + 19, g_theme.accent, 0.82f, sizeText);
    }

    drawScrollbar(928, 134, 338, maxVisible, preview->visibleCount, preview->scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 70, 526, "X", TR(TXT_BTN_TOGGLE));
    drawButtonHint(font, 290, 526, "△", TR(TXT_BTN_CLEAN));
    drawButtonHint(font, 510, 526, "□", TR(TXT_BTN_ACTIONS));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawPreviewActionsModal(vita2d_pgf *font, int actionIdx) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 175));
    drawCard(230, 86, 500, 372);
    vita2d_draw_rectangle(231, 87, 498, 3, g_theme.accent);

    drawCenteredText(font, 480, 118, g_theme.text_primary, 1.12f, TR(TXT_BTN_ACTIONS));
    vita2d_draw_rectangle(250, 132, 460, 1, g_theme.border);

    const char *items[8] = {
        "Sort by Size / Name",
        "Filter Type (All/tmp/log/cache/dmp/vpk)",
        "Search Text (Keyboard)",
        "Clear Search & Filter",
        "Select All Visible",
        "Unselect All Visible",
        "Delete Highlighted File",
        "Add Path to Whitelist"
    };

    for (int i = 0; i < 8; i++) {
        int y = 144 + i * 36;
        if (i == actionIdx) {
            vita2d_draw_rectangle(250, y, 460, 32, g_theme.selected);
            vita2d_draw_rectangle(250, y, 4, 32, g_theme.accent);
        }
        int col = (i == actionIdx) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 266, y + 22, col, 0.84f, items[i]);
    }
}

void drawAppActionsModal(vita2d_pgf *font, int actionIdx) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 175));
    drawCard(240, 140, 480, 260);
    vita2d_draw_rectangle(241, 141, 478, 3, g_theme.accent);

    drawCenteredText(font, 480, 174, g_theme.text_primary, 1.12f, TR(TXT_BTN_ACTIONS));
    vita2d_draw_rectangle(260, 190, 440, 1, g_theme.border);

    const char *items[4] = {
        "Sort by Size / Name",
        "Search App / Port (Keyboard)",
        "Clear Search Filter",
        "Add Highlighted App to Whitelist"
    };

    for (int i = 0; i < 4; i++) {
        int y = 206 + i * 44;
        if (i == actionIdx) {
            vita2d_draw_rectangle(260, y, 440, 38, g_theme.selected);
            vita2d_draw_rectangle(260, y, 4, 38, g_theme.accent);
        }
        int col = (i == actionIdx) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 276, y + 25, col, 0.88f, items[i]);
    }
}

void drawAppListScreen(vita2d_pgf *font, AppListState *appState, int scanning) {
    drawBackground();
    drawHeader(font, TR(TXT_SELECT_APP), TR(TXT_SELECT_APP_SUB));

    if (scanning) {
        drawSpinner(font, 480, 260, TR(TXT_SCANNING_APPS));
        drawFooterBar();
        return;
    }

    if (!appState->appList || appState->appList->count == 0) {
        drawCard(260, 210, 440, 100);
        drawCenteredText(font, 480, 268, g_theme.warning, 1.05f, TR(TXT_NO_APPS_FOUND));
        drawFooterBar();
        drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    unsigned long long totalSize = 0;
    for (int i = 0; i < appState->visibleCount; i++) {
        int idx = appState->visibleIndices[i];
        totalSize += appState->appList->apps[idx].tempSize;
    }

    char totalText[140];
    char sizeBuf[32];
    formatSize(totalSize, sizeBuf, sizeof(sizeBuf));
    snprintf(totalText, sizeof(totalText), "Apps/Ports: %d/%d  |  Temp: %s%s%s",
             appState->visibleCount, appState->appList->count, sizeBuf,
             appState->searchQuery[0] ? "  |  Query: " : "",
             appState->searchQuery[0] ? appState->searchQuery : "");
    vita2d_pgf_draw_text(font, 40, 120, g_theme.success, 0.84f, totalText);

    int maxVisible = 13;
    int startIdx = appState->scrollOffset;
    int endIdx = startIdx + maxVisible;
    if (endIdx > appState->visibleCount) endIdx = appState->visibleCount;

    for (int i = startIdx; i < endIdx; i++) {
        int appIdx = appState->visibleIndices[i];
        int rowIdx = i - startIdx;
        int y = 136 + rowIdx * 26;

        if (i == appState->selectedRow) {
            vita2d_draw_rectangle(40, y, 880, 25, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 25, g_theme.accent);
        } else if (rowIdx % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 25, g_theme.row_alt);
        }

        AppInfo *app = &appState->appList->apps[appIdx];
        int color = (i == appState->selectedRow) ? g_theme.text_primary : g_theme.text_secondary;

        char idColBuf[20];
        if (app->isDataPort) {
            safe_strncpy(idColBuf, "[DATA/PORT]", sizeof(idColBuf));
        } else {
            safe_strncpy(idColBuf, app->titleId, sizeof(idColBuf));
        }
        vita2d_pgf_draw_text(font, 52, y + 19, app->isDataPort ? g_theme.warning : g_theme.accent, 0.82f, idColBuf);

        char nameBuf[44];
        if (app->appName[0]) {
            truncateMiddleOrTail(app->appName, nameBuf, 38);
        } else {
            strcpy(nameBuf, "-");
        }
        vita2d_pgf_draw_text(font, 198, y + 19, color, 0.88f, nameBuf);

        char sizeText[32];
        formatSize(app->tempSize, sizeText, sizeof(sizeText));
        vita2d_pgf_draw_text(font, 810, y + 19, color, 0.86f, sizeText);
    }

    drawScrollbar(928, 136, 338, maxVisible, appState->visibleCount, appState->scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 110, 526, "X", TR(TXT_BTN_CLEAN));
    drawButtonHint(font, 390, 526, "□", TR(TXT_BTN_ACTIONS));
    drawButtonHint(font, 740, 526, "O", TR(TXT_BTN_BACK));
}

void drawAppCleaningScreen(vita2d_pgf *font) {
    drawBackground();
    drawHeader(font, TR(TXT_CLEANING_APP), TR(TXT_REMOVING_TEMP));
    drawSpinner(font, 480, 260, TR(TXT_CLEANING_ELIPSIS));
    drawFooterBar();
    drawButtonHint(font, 380, 526, "O", TR(TXT_ESTOP_BTN));
}

void drawDeleteConfirmation(vita2d_pgf *font, PreviewState *preview) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 170));

    drawCard(220, 170, 520, 210);
    vita2d_draw_rectangle(221, 171, 518, 3, g_theme.danger);

    drawCenteredText(font, 480, 210, g_theme.text_primary, 1.25f, TR(TXT_DELETE_FILE));
    drawCenteredText(font, 480, 245, g_theme.warning, 0.92f, TR(TXT_DELETE_FILE_Q));

    vita2d_draw_rectangle(250, 262, 460, 1, g_theme.border);

    char filename[80] = {0};
    char sizeText[32] = {0};
    if (preview->fileList && preview->selectedRow >= 0 && preview->selectedRow < preview->visibleCount) {
        int idx = preview->visibleIndices[preview->selectedRow];
        char *path = preview->fileList->files[idx].path;
        char *basename = strrchr(path, '/');
        basename = basename ? basename + 1 : path;
        truncateMiddleOrTail(basename, filename, 68);
        formatSize(preview->fileList->files[idx].size, sizeText, sizeof(sizeText));
    }

    drawCenteredText(font, 480, 295, g_theme.text_secondary, 0.88f, filename);
    drawCenteredText(font, 480, 322, g_theme.accent, 0.88f, sizeText);

    drawButtonHint(font, 300, 360, "X", TR(TXT_DELETE_FILE));
    drawButtonHint(font, 540, 360, "O", TR(TXT_BTN_CANCEL));
}

void drawCleanAllConfirmation(vita2d_pgf *font, int targetCount, unsigned long long targetBytes) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 170));

    drawCard(220, 175, 520, 200);
    vita2d_draw_rectangle(221, 176, 518, 3, isDryRunEnabled() ? g_theme.accent : g_theme.warning);

    drawCenteredText(font, 480, 215, g_theme.text_primary, 1.25f, TR(TXT_CLEAN_ALL));
    drawCenteredText(font, 480, 248, g_theme.warning, 0.92f,
                     isDryRunEnabled() ? "Run Dry-Run Simulation on target files?" : TR(TXT_CLEAN_ALL_Q));

    vita2d_draw_rectangle(250, 266, 460, 1, g_theme.border);

    char sizeBuf[32];
    formatSize(targetBytes, sizeBuf, sizeof(sizeBuf));
    char filesCountText[96];
    snprintf(filesCountText, sizeof(filesCountText), "%s: %d  (%s)", TR(TXT_TOTAL_TO_DEL), targetCount, sizeBuf);
    drawCenteredText(font, 480, 302, g_theme.text_secondary, 0.92f, filesCountText);

    drawButtonHint(font, 300, 348, "X", TR(TXT_BTN_CLEAN));
    drawButtonHint(font, 540, 348, "O", TR(TXT_BTN_CANCEL));
}

void drawCheckIcon(int cx, int cy) {
    vita2d_draw_fill_circle(cx, cy, 48, RGBA(52, 211, 153, 50));
    vita2d_draw_fill_circle(cx, cy, 36, g_theme.success);
    for (int i = -1; i <= 1; i++) {
        vita2d_draw_line(cx - 16, cy + i, cx - 4, cy + 12 + i, RGBA(6, 30, 20, 255));
        vita2d_draw_line(cx - 4, cy + 12 + i, cx + 18, cy - 12 + i, RGBA(6, 30, 20, 255));
    }
}

void drawWarningIcon(int cx, int cy) {
    vita2d_draw_fill_circle(cx, cy, 48, RGBA(250, 204, 21, 45));
    vita2d_draw_fill_circle(cx, cy, 36, g_theme.warning);
    vita2d_pgf_draw_text(g_draw_font, cx - 6, cy + 15, RGBA(40, 30, 0, 255), 1.8f, "!");
}

void drawStatBox(vita2d_pgf *font, int x, int y, const char *label, const char *value, int valueColor) {
    drawCard(x, y, 230, 96);
    vita2d_pgf_draw_text(font, x + 22, y + 34, g_theme.text_secondary, 0.88f, label);
    vita2d_pgf_draw_text(font, x + 22, y + 70, valueColor, 1.12f, value);
}

void drawResultScreen(vita2d_pgf *font, ResultKind kind, int cleanupCount, const char *titleId, const char *spaceText, int filesDeleted) {
    drawBackground();

    if (kind == RESULT_INTERRUPTED) {
        drawWarningIcon(480, 125);
        drawCenteredText(font, 480, 208, g_theme.warning, 1.70f, TR(TXT_OP_INTERRUPTED));
        drawCenteredText(font, 480, 245, g_theme.text_secondary, 0.92f, TR(TXT_OP_INTERRUPTED_DESC));
    } else if (g_bgDryRunWasActive) {
        drawWarningIcon(480, 125);
        drawCenteredText(font, 480, 208, g_theme.warning, 1.65f, TR(TXT_DRY_RUN_DONE));
        drawCenteredText(font, 480, 245, g_theme.text_secondary, 0.92f, TR(TXT_DRY_RUN_DESC));
    } else if (kind == RESULT_APP_CLEANED) {
        drawCheckIcon(480, 120);
        drawCenteredText(font, 480, 200, g_theme.success, 1.70f, TR(TXT_APP_CLEANED));
        char titleText[96];
        snprintf(titleText, sizeof(titleText), "Target: %s", titleId);
        drawCenteredText(font, 480, 238, g_theme.text_secondary, 0.95f, titleText);
    } else {
        drawCheckIcon(480, 125);
        drawCenteredText(font, 480, 208, g_theme.success, 1.70f, TR(TXT_CLEANING_DONE));
        drawCenteredText(font, 480, 245, g_theme.text_secondary, 0.98f, TR(TXT_GREAT_JOB));
    }

    drawStatBox(font, 235, 280, TR(TXT_SPACE_FREED), spaceText, g_theme.accent);

    char filesText[64];
    snprintf(filesText, sizeof(filesText), "%d", filesDeleted);
    drawStatBox(font, 495, 280, TR(TXT_FILES_DELETED), filesText, g_theme.success);

    if (g_bgQuarantinedCount > 0) {
        char qTxt[96];
        snprintf(qTxt, sizeof(qTxt), "Safely moved to Quarantine Restore Bin: %d", (int)g_bgQuarantinedCount);
        drawCenteredText(font, 480, 405, g_theme.success, 0.84f, qTxt);
    } else if (kind == RESULT_CLEAN_DONE && !g_bgDryRunWasActive) {
        char countText[64];
        snprintf(countText, sizeof(countText), "Session #%d", cleanupCount);
        drawCenteredText(font, 480, 412, g_theme.text_faint, 0.88f, countText);
    }

    drawFooterBar();
    drawButtonHint(font, 380, 526, "X", TR(TXT_BTN_CONTINUE));
    drawButtonHint(font, 540, 526, "O", TR(TXT_BTN_BACK));
}

void startPreviewScan(PreviewState *preview) {
    waitBgIdle();
    preview->scrollOffset = 0;
    preview->selectedRow = 0;
    if (preview->fileList) {
        freeFileList(preview->fileList);
        preview->fileList = NULL;
    }
    preview->fileList = createFileList();
    if (!preview->fileList) return;
    g_bgPreviewList = preview->fileList;
    g_bgSortMode = preview->sortMode;
    safe_strncpy(g_bgFileFilter, preview->fileFilter, MAX_FILE_FILTER_LENGTH);
    safe_strncpy(g_bgSearchQuery, preview->searchQuery, sizeof(g_bgSearchQuery));
    g_bgVisibleSize = 0;
    requestBgTask(BG_TASK_SCAN_PREVIEW);
}

void startAppScan(AppListState *appState) {
    waitBgIdle();
    if (!appState->appList) {
        appState->appList = createAppList();
    }
    if (!appState->appList) return;
    g_bgAppList = appState->appList;
    requestBgTask(BG_TASK_SCAN_APPS);
}

void drawToolsMenu(vita2d_pgf *font, int selected, int scrollOffset) {
    drawBackground();
    drawHeader(font, TR(TXT_TOOLS_TITLE), TR(TXT_TOOLS_SUB));

    const char* names[TOOLS_MENU_COUNT] = {
        TR(TXT_TOOL_ANALYZER),
        TR(TXT_TOOL_SMART),
        TR(TXT_TOOL_ORPHAN),
        TR(TXT_TOOL_LARGE),
        TR(TXT_TOOL_TAI),
        TR(TXT_TOOL_QUARANTINE),
        TR(TXT_TOOL_SYSDIAG),
        TR(TXT_TOOL_HISTORY),
        TR(TXT_TOOL_WHITELIST),
        TR(TXT_TOOL_UPDATE),
        TR(TXT_TOOL_ABOUT)
    };
    const char* descs[TOOLS_MENU_COUNT] = {
        TR(TXT_TOOL_ANALYZER_DESC),
        TR(TXT_TOOL_SMART_DESC),
        TR(TXT_TOOL_ORPHAN_DESC),
        TR(TXT_TOOL_LARGE_DESC),
        TR(TXT_TOOL_TAI_DESC),
        TR(TXT_TOOL_QUARANTINE_DESC),
        TR(TXT_TOOL_SYSDIAG_DESC),
        TR(TXT_TOOL_HISTORY_DESC),
        TR(TXT_TOOL_WHITELIST_DESC),
        TR(TXT_TOOL_UPDATE_DESC),
        TR(TXT_TOOL_ABOUT_DESC)
    };

    int maxVisible = 5;
    int cardX = 104, cardW = 752, cardH = 68;
    int startIdx = scrollOffset;
    int endIdx = startIdx + maxVisible;
    if (endIdx > TOOLS_MENU_COUNT) endIdx = TOOLS_MENU_COUNT;

    for (int i = startIdx; i < endIdx; i++) {
        int row = i - startIdx;
        int y = 108 + row * 76;
        int isSelected = (i == selected);

        vita2d_draw_rectangle(cardX + 2, y + 3, cardW, cardH, RGBA(0, 0, 0, 68));
        vita2d_draw_rectangle(cardX, y, cardW, cardH, isSelected ? g_theme.card_solid : g_theme.card);
        drawCardBorder(cardX, y, cardW, cardH, isSelected ? g_theme.accent : g_theme.border);

        if (isSelected) {
            vita2d_draw_rectangle(cardX + 1, y + 1, 5, cardH - 2, g_theme.accent);
            vita2d_draw_rectangle(cardX + 1, y + 1, cardW - 2, cardH - 2, g_theme.accent_soft);
        }

        drawToolIcon(cardX + 34, y + 34, i, isSelected);
        vita2d_pgf_draw_text(font, cardX + 66, y + 28, isSelected ? g_theme.text_primary : g_theme.text_secondary, 1.04f, names[i]);
        vita2d_pgf_draw_text(font, cardX + 66, y + 52, g_theme.text_faint, 0.76f, descs[i]);
    }

    drawScrollbar(866, 108, 372, maxVisible, TOOLS_MENU_COUNT, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 100, 526, "↕", TR(TXT_BTN_NAVIGATE));
    drawButtonHint(font, 360, 526, "X", TR(TXT_BTN_CONFIRM));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawAnalyzerScreen(vita2d_pgf *font, int scanning, int selectedIdx, int scrollOffset) {
    drawBackground();
    drawHeader(font, TR(TXT_ANALYZER_TITLE), g_analyzerPathDepth > 0 ? g_analyzerBrowsePath : TR(TXT_ANALYZER_SUB));

    if (scanning) {
        drawSpinner(font, 480, 260, TR(TXT_ANALYZER_WAIT));
        drawFooterBar();
        return;
    }

    if (g_analyzerVolumeCount == 0 || g_analyzerActiveVolume < 0) {
        drawCenteredText(font, 480, 278, g_theme.warning, 1.1f, TR(TXT_NO_VOLUMES));
        drawFooterBar();
        drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    AnalyzerVolumeState *vol = (AnalyzerVolumeState*)&g_analyzerVolumes[g_analyzerActiveVolume];

    drawCard(40, 102, 880, 82);

    char volText[128];
    if (g_analyzerPathDepth > 0) {
        truncateMiddleOrTail(g_analyzerBrowsePath, volText, 58);
    } else {
        snprintf(volText, sizeof(volText), "<  %s  >", vol->volume);
    }
    drawCenteredText(font, 480, 126, g_theme.accent, 1.05f, volText);

    char tStr[32], uStr[32], fStr[32];
    formatSize(vol->totalSize, tStr, sizeof(tStr));
    formatSize(vol->usedSize, uStr, sizeof(uStr));
    formatSize(vol->freeSize, fStr, sizeof(fStr));

    char spaceText[128];
    snprintf(spaceText, sizeof(spaceText), "Total: %s   Used: %s (%d%%)   Free: %s",
             tStr, uStr, vol->usedPercent, fStr);
    drawCenteredText(font, 480, 148, g_theme.text_secondary, 0.80f, spaceText);

    int barW = 800, barH = 12, barX = 80, barY = 160;
    drawGaugeBar(barX, barY, barW, barH, vol->usedPercent, g_theme.accent);

    drawCard(40, 192, 330, 290);
    vita2d_pgf_draw_text(font, 60, 218, g_theme.text_secondary, 0.88f, TR(TXT_CATEGORIES));
    vita2d_draw_rectangle(56, 228, 298, 1, g_theme.border);

    for (int i = 0; i < vol->categoryCount && i < 8; i++) {
        char catStr[32];
        formatSize(vol->categories[i].size, catStr, sizeof(catStr));
        int y = 254 + i * 27;
        vita2d_pgf_draw_text(font, 60, y, g_theme.text_primary, 0.78f, vol->categories[i].name);
        vita2d_pgf_draw_text(font, 240, y, g_theme.accent, 0.78f, catStr);
    }

    drawCard(386, 192, 534, 290);
    vita2d_pgf_draw_text(font, 404, 218, g_theme.text_secondary, 0.88f, TR(TXT_TOP_DIRS));
    vita2d_draw_rectangle(402, 228, 502, 1, g_theme.border);

    int maxVis = 8;
    int start = scrollOffset;
    int end = start + maxVis;
    if (end > g_analyzerDirEntryCount) end = g_analyzerDirEntryCount;

    for (int i = start; i < end; i++) {
        int row = i - start;
        int y = 236 + row * 29;
        AnalyzerDirEntry *e = &g_analyzerDirEntries[i];

        if (i == selectedIdx) {
            vita2d_draw_rectangle(392, y, 512, 27, g_theme.selected);
            vita2d_draw_rectangle(392, y, 3, 27, g_theme.accent);
        }

        const char *tag = e->isDir ? "[D]" : "[F]";
        vita2d_pgf_draw_text(font, 400, y + 20, e->isDir ? g_theme.accent : g_theme.text_faint, 0.78f, tag);

        char shortName[30];
        truncateMiddleOrTail(e->name, shortName, 24);
        int nameCol = (i == selectedIdx) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 436, y + 20, nameCol, 0.84f, shortName);

        char dirStr[32];
        formatSize(e->size, dirStr, sizeof(dirStr));
        vita2d_pgf_draw_text(font, 744, y + 20, g_theme.accent, 0.84f, dirStr);

        if (!e->deletable) {
            vita2d_pgf_draw_text(font, 856, y + 20, g_theme.danger, 0.70f, "LOCK");
        }
    }

    drawScrollbar(908, 236, 232, maxVis, g_analyzerDirEntryCount, scrollOffset);

    drawFooterBar();
    if (g_analyzerPathDepth == 0) {
        drawButtonHint(font, 80, 526, "L/R", TR(TXT_BTN_SWITCH_VOL));
    } else {
        drawButtonHint(font, 80, 526, "L/R", "Page");
    }
    drawButtonHint(font, 310, 526, "X", TR(TXT_BTN_OPEN));
    drawButtonHint(font, 520, 526, "□", TR(TXT_BTN_ACTIONS));
    drawButtonHint(font, 760, 526, "O", g_analyzerPathDepth > 0 ? TR(TXT_BTN_UP) : TR(TXT_BTN_BACK));
}

void drawAnalyzerActionsModal(vita2d_pgf *font, int actionIdx) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 175));
    drawCard(240, 140, 480, 260);
    vita2d_draw_rectangle(241, 141, 478, 3, g_theme.accent);
    drawCenteredText(font, 480, 174, g_theme.text_primary, 1.12f, TR(TXT_BTN_ACTIONS));
    vita2d_draw_rectangle(260, 190, 440, 1, g_theme.border);

    const char *items[4] = {
        "Delete / Quarantine Selected",
        "Add Path to Whitelist",
        "Switch Partition (ux0/uma0/imc0)",
        "Rescan Current Volume / Folder"
    };
    for (int i = 0; i < 4; i++) {
        int y = 206 + i * 44;
        if (i == actionIdx) {
            vita2d_draw_rectangle(260, y, 440, 38, g_theme.selected);
            vita2d_draw_rectangle(260, y, 4, 38, g_theme.accent);
        }
        vita2d_pgf_draw_text(font, 276, y + 25, i == actionIdx ? g_theme.text_primary : g_theme.text_secondary, 0.88f, items[i]);
    }
}

void drawSmartPreview(vita2d_pgf *font, int cursor) {
    drawBackground();
    drawHeader(font, TR(TXT_SMART_TITLE), TR(TXT_SMART_SUB));

    drawCard(60, 104, 840, 378);

    const char *labels[4] = {
        TR(TXT_SMART_TEMP),
        TR(TXT_SMART_CACHE),
        TR(TXT_SMART_CRASH),
        TR(TXT_SMART_ORPHAN)
    };
    const ItemGroup groups[4] = {GRP_TEMPORARY, GRP_CACHE, GRP_CRASH, GRP_ORPHANED};

    for (int i = 0; i < 4; i++) {
        int y = 118 + i * 35;
        ItemGroup grp = groups[i];
        if (i == cursor) {
            vita2d_draw_rectangle(76, y - 4, 808, 32, g_theme.selected);
            vita2d_draw_rectangle(76, y - 4, 4, 32, g_theme.accent);
        }
        drawCheckBox(94, y + 3, 18, g_smartCleanPlan.enabled[grp]);
        vita2d_pgf_draw_text(font, 126, y + 19, g_smartCleanPlan.enabled[grp] ? g_theme.text_primary : g_theme.text_faint, 0.90f, labels[i]);

        char sz[32], rowTxt[64];
        formatSize(g_smartCleanPlan.bytes[grp], sz, sizeof(sz));
        snprintf(rowTxt, sizeof(rowTxt), "%llu items  (%s)", g_smartCleanPlan.files[grp], sz);
        vita2d_pgf_draw_text(font, 420, y + 19, g_smartCleanPlan.enabled[grp] ? g_theme.accent : g_theme.text_faint, 0.90f, rowTxt);
    }

    vita2d_draw_rectangle(90, 260, 780, 1, g_theme.border);

    char totS[32];
    formatSize(safetyPlanPotentialBytes(&g_smartCleanPlan), totS, sizeof(totS));
    char totText[128];
    snprintf(totText, sizeof(totText), "%llu files  |  %s", safetyPlanPotentialFiles(&g_smartCleanPlan), totS);
    vita2d_pgf_draw_text(font, 100, 294, g_theme.success, 1.08f, TR(TXT_SMART_POTENTIAL));
    vita2d_pgf_draw_text(font, 420, 294, g_theme.success, 1.08f, totText);

    char reviewText[128];
    snprintf(reviewText, sizeof(reviewText), TR(TXT_SMART_REVIEW_INFO), g_smartCleanPlan.files[GRP_REVIEW]);
    vita2d_pgf_draw_text(font, 100, 330, g_theme.warning, 0.78f, reviewText);

    char protText[128];
    snprintf(protText, sizeof(protText), TR(TXT_SMART_PROT_INFO), g_smartCleanPlan.files[GRP_PROTECTED]);
    vita2d_pgf_draw_text(font, 100, 358, g_theme.text_faint, 0.78f, protText);

    int btnY = 408;
    int btnSel = (cursor == 4);
    vita2d_draw_rectangle(310, btnY + 3, 340, 44, RGBA(0, 0, 0, 75));
    vita2d_draw_rectangle(310, btnY, 340, 44, btnSel ? g_theme.success : g_theme.card_solid);
    drawCardBorder(310, btnY, 340, 44, g_theme.success);
    drawCenteredText(font, 480, btnY + 28, btnSel ? RGBA(6, 30, 20, 255) : g_theme.success, 1.04f, TR(TXT_BTN_CLEAN));

    drawFooterBar();
    drawButtonHint(font, 90, 526, "↕", TR(TXT_BTN_NAVIGATE));
    drawButtonHint(font, 290, 526, "X", cursor == 4 ? TR(TXT_BTN_CLEAN) : TR(TXT_BTN_TOGGLE));
    drawButtonHint(font, 520, 526, "△", TR(TXT_BTN_CLEAN));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_CANCEL));
}

void drawSmartReport(vita2d_pgf *font) {
    drawBackground();
    if (g_cleanReport.dryRun) {
        drawWarningIcon(480, 125);
        drawCenteredText(font, 480, 205, g_theme.warning, 1.50f, TR(TXT_DRY_RUN_DONE));
    } else {
        drawCheckIcon(480, 125);
        drawCenteredText(font, 480, 205, g_theme.success, 1.55f, TR(TXT_SMART_REPORT_DONE));
    }

    drawCard(120, 235, 720, 236);

    char str[128];
    snprintf(str, sizeof(str), "Files Scanned: %llu", g_cleanReport.filesScanned);
    vita2d_pgf_draw_text(font, 160, 276, g_theme.text_primary, 0.88f, str);

    snprintf(str, sizeof(str), "%s: %llu  (Quar: %llu)", TR(TXT_FILES_DELETED), g_cleanReport.filesDeleted, g_cleanReport.filesQuarantined);
    vita2d_pgf_draw_text(font, 160, 314, g_theme.success, 0.88f, str);

    snprintf(str, sizeof(str), "Skipped / Protected: %llu", g_cleanReport.filesSkipped);
    vita2d_pgf_draw_text(font, 510, 276, g_theme.text_secondary, 0.88f, str);

    snprintf(str, sizeof(str), "Failed: %llu", g_cleanReport.filesFailed);
    vita2d_pgf_draw_text(font, 510, 314, g_cleanReport.filesFailed > 0 ? g_theme.warning : g_theme.text_secondary, 0.88f, str);

    vita2d_draw_rectangle(150, 348, 660, 1, g_theme.border);

    char s[32];
    formatSize(g_cleanReport.bytesRecovered, s, sizeof(s));
    snprintf(str, sizeof(str), "%s: %s", TR(TXT_SPACE_FREED), s);
    vita2d_pgf_draw_text(font, 160, 392, g_theme.accent, 1.08f, str);

    snprintf(str, sizeof(str), "Elapsed Time: %u s", g_cleanReport.elapsedSeconds);
    vita2d_pgf_draw_text(font, 510, 392, g_theme.text_secondary, 0.90f, str);

    if (g_cleanReport.dryRun) {
        drawCenteredText(font, 480, 444, g_theme.warning, 0.78f, TR(TXT_DRY_RUN_DESC));
    }

    drawFooterBar();
    drawButtonHint(font, 380, 526, "X", TR(TXT_BTN_CONTINUE));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawOrphanScanScreen(vita2d_pgf *font, int phase, int scrollOffset, int selectedItem) {
    drawBackground();
    drawHeader(font, TR(TXT_ORPHAN_TITLE), TR(TXT_ORPHAN_SUB));

    if (phase == 0) {
        drawSpinner(font, 480, 260, TR(TXT_ORPHAN_WAIT));
        drawFooterBar();
        return;
    }

    if (g_orphanItemCount == 0) {
        drawCenteredText(font, 480, 278, g_theme.success, 1.05f, TR(TXT_ORPHAN_CLEAN));
        drawFooterBar();
        drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    if (g_orphanTruncated) {
        vita2d_pgf_draw_text(font, 40, 114, g_theme.warning, 0.82f, TR(TXT_ORPHAN_TRUNCATED));
    }

    int maxVisible = 13;
    int startIdx = scrollOffset;
    int endIdx = startIdx + maxVisible;
    if (endIdx > g_orphanItemCount) endIdx = g_orphanItemCount;

    for (int i = startIdx; i < endIdx; i++) {
        int rowIdx = i - startIdx;
        int y = 132 + rowIdx * 27;

        SafetyItem *item = (SafetyItem*)&g_orphanItems[i];

        if (i == selectedItem) {
            vita2d_draw_rectangle(40, y, 880, 26, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 26, g_theme.accent);
        } else if (rowIdx % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 26, g_theme.row_alt);
        }

        if (item->category != CAT_PROTECTED) {
            drawCheckBox(50, y + 5, 16, item->user_selected);
        }

        int color = (item->category == CAT_PROTECTED) ? g_theme.danger :
                    (item->category == CAT_REVIEW ? g_theme.warning : g_theme.text_primary);

        char labelBuf[96];
        if (item->appName[0]) {
            char shortPath[24];
            truncateMiddleOrTail(item->path, shortPath, 20);
            snprintf(labelBuf, sizeof(labelBuf), "%s (%s)", item->appName, shortPath);
        } else {
            truncateMiddleOrTail(item->path, labelBuf, 36);
        }
        char clippedLabel[42];
        truncateMiddleOrTail(labelBuf, clippedLabel, 36);

        vita2d_pgf_draw_text(font, 76, y + 19, color, 0.82f, item->titleId[0] ? item->titleId : "-");
        vita2d_pgf_draw_text(font, 184, y + 19, color, 0.84f, clippedLabel);

        char s[32];
        formatSize(item->size, s, sizeof(s));
        vita2d_pgf_draw_text(font, 646, y + 19, g_theme.accent, 0.84f, s);

        const char *catName = (item->category == CAT_PROTECTED) ? "SAVE/PROT" : safetyCategoryName(item->category);
        int catCol = (item->category == CAT_ORPHANED) ? g_theme.success :
                     (item->category == CAT_REVIEW ? g_theme.warning : g_theme.danger);
        vita2d_pgf_draw_text(font, 766, y + 19, catCol, 0.80f, catName);
    }

    drawScrollbar(930, 132, 351, maxVisible, g_orphanItemCount, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 70, 526, "X", TR(TXT_BTN_TOGGLE));
    drawButtonHint(font, 290, 526, "△", TR(TXT_BTN_DELETE_SEL));
    drawButtonHint(font, 510, 526, "□", TR(TXT_BTN_ACTIONS));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

static int isSavedataPathUI(const char *path) {
    if (!path) return 0;
    return strncasecmp(path, "ux0:user/00/savedata/", 21) == 0 ||
           strncasecmp(path, "uma0:user/00/savedata/", 22) == 0 ||
           strncasecmp(path, "imc0:user/00/savedata/", 22) == 0;
}

void drawOrphanActionsModal(vita2d_pgf *font, const SafetyItem *item, int actionIdx, int isSavedata) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 175));
    drawCard(220, 115, 520, 310);
    vita2d_draw_rectangle(221, 116, 518, 3, g_theme.accent);

    drawCenteredText(font, 480, 152, g_theme.text_primary, 1.12f, item->titleId[0] ? item->titleId : TR(TXT_BTN_ACTIONS));
    vita2d_draw_rectangle(240, 168, 480, 1, g_theme.border);

    int count = isSavedata ? 5 : 3;
    const char *saveActions[5] = {
        "Select All Safe Orphan Items",
        "Backup Highlighted Save to ZIP",
        "Backup ZIP + Delete Original Save",
        "Backup ALL Orphan Saves (ZIP)",
        "Add Highlighted to Whitelist"
    };
    const char *otherActions[3] = {
        "Select All Safe Orphan Items",
        "Backup ALL Orphan Saves (ZIP)",
        "Add Highlighted to Whitelist"
    };

    for (int i = 0; i < count; i++) {
        int y = 184 + i * 42;
        if (i == actionIdx) {
            vita2d_draw_rectangle(240, y, 480, 36, g_theme.selected);
            vita2d_draw_rectangle(240, y, 4, 36, g_theme.accent);
        }
        const char *txt = isSavedata ? saveActions[i] : otherActions[i];
        int col = (i == actionIdx) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 258, y + 24, col, 0.86f, txt);
    }
}

void drawOrphanDeleteConfirmation(vita2d_pgf *font) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 170));
    drawCard(220, 180, 520, 190);
    vita2d_draw_rectangle(221, 181, 518, 3, g_theme.warning);

    drawCenteredText(font, 480, 220, g_theme.text_primary, 1.25f, TR(TXT_ORPHAN_DEL_TITLE));
    drawCenteredText(font, 480, 255, g_theme.warning, 0.92f, TR(TXT_ORPHAN_DEL_Q));

    vita2d_draw_rectangle(250, 272, 460, 1, g_theme.border);

    int selCount = 0;
    for (int i = 0; i < g_orphanItemCount; i++) {
        if (g_orphanItems[i].user_selected) selCount++;
    }

    char txt[64];
    snprintf(txt, sizeof(txt), "%s: %d", TR(TXT_TOTAL_TO_DEL), selCount);
    drawCenteredText(font, 480, 305, g_theme.text_secondary, 0.92f, txt);

    drawButtonHint(font, 300, 345, "X", TR(TXT_BTN_DELETE_SEL));
    drawButtonHint(font, 540, 345, "O", TR(TXT_BTN_CANCEL));
}

void drawLargeFilesScreen(vita2d_pgf *font, int scanning, int scrollOffset, int selectedItem) {
    drawBackground();
    drawHeader(font, TR(TXT_LARGE_TITLE), TR(TXT_LARGE_SUB));

    if (scanning) {
        drawSpinner(font, 480, 260, TR(TXT_LARGE_WAIT));
        drawFooterBar();
        return;
    }

    const char *fName = "All";
    if (g_largeFilterMode == LARGE_FILTER_PACKAGES) fName = "VPK/PKG";
    else if (g_largeFilterMode == LARGE_FILTER_ARCHIVES) fName = "Archives";

    int selCount = 0;
    unsigned long long selBytes = 0;
    for (int i = 0; i < g_largeItemCount; i++) {
        if (g_largeItems[i].selected) {
            selCount++;
            selBytes += g_largeItems[i].size;
        }
    }
    char selSz[32];
    formatSize(selBytes, selSz, sizeof(selSz));

    char hdr[140];
    snprintf(hdr, sizeof(hdr), "Min: >=%dMB | Filter: %s | Found: %d%s | Sel: %d (%s)",
             g_largeMinSizeMB, fName, g_largeItemCount, g_largeTruncated ? "+" : "", selCount, selSz);
    vita2d_pgf_draw_text(font, 40, 118, g_theme.accent, 0.78f, hdr);

    if (g_largeItemCount == 0) {
        drawCard(220, 210, 520, 100);
        drawCenteredText(font, 480, 268, g_theme.success, 1.0f, TR(TXT_LARGE_NONE));
        drawFooterBar();
        drawButtonHint(font, 260, 526, "□", TR(TXT_BTN_ACTIONS));
        drawButtonHint(font, 580, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    int maxVisible = 13;
    int start = scrollOffset;
    int end = start + maxVisible;
    if (end > g_largeItemCount) end = g_largeItemCount;

    for (int i = start; i < end; i++) {
        int row = i - start;
        int y = 136 + row * 27;
        LargeFileItem *it = &g_largeItems[i];

        if (i == selectedItem) {
            vita2d_draw_rectangle(40, y, 880, 26, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 26, g_theme.accent);
        } else if (row % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 26, g_theme.row_alt);
        }

        drawCheckBox(50, y + 5, 16, it->selected);

        const char *tag = "LARGE";
        int tagCol = g_theme.warning;
        if (it->kind == LARGE_KIND_VPK) { tag = "VPK"; tagCol = g_theme.accent; }
        else if (it->kind == LARGE_KIND_PKG) { tag = "PKG"; tagCol = g_theme.accent; }
        else if (it->kind == LARGE_KIND_ARCHIVE) { tag = "ARCH"; tagCol = g_theme.text_secondary; }

        vita2d_pgf_draw_text(font, 76, y + 19, tagCol, 0.78f, tag);

        char shortPath[56];
        truncateMiddleOrTail(it->path, shortPath, 48);
        int textCol = (i == selectedItem) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 152, y + 19, textCol, 0.84f, shortPath);

        char s[32];
        formatSize(it->size, s, sizeof(s));
        vita2d_pgf_draw_text(font, 814, y + 19, g_theme.accent, 0.84f, s);
    }

    drawScrollbar(930, 136, 351, maxVisible, g_largeItemCount, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 70, 526, "X", TR(TXT_BTN_TOGGLE));
    drawButtonHint(font, 290, 526, "△", TR(TXT_BTN_DELETE_SEL));
    drawButtonHint(font, 510, 526, "□", TR(TXT_BTN_ACTIONS));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawLargeActionsModal(vita2d_pgf *font, int actionIdx) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 175));
    drawCard(240, 140, 480, 260);
    vita2d_draw_rectangle(241, 141, 478, 3, g_theme.accent);
    drawCenteredText(font, 480, 174, g_theme.text_primary, 1.12f, TR(TXT_BTN_ACTIONS));
    vita2d_draw_rectangle(260, 190, 440, 1, g_theme.border);

    const char *items[4] = {
        "Cycle Min Size (10 / 50 / 100 / 250 MB)",
        "Cycle Filter (All / VPK+PKG / Archives)",
        "Select All VPK / PKG",
        "Add Highlighted Path to Whitelist"
    };
    for (int i = 0; i < 4; i++) {
        int y = 206 + i * 44;
        if (i == actionIdx) {
            vita2d_draw_rectangle(260, y, 440, 38, g_theme.selected);
            vita2d_draw_rectangle(260, y, 4, 38, g_theme.accent);
        }
        vita2d_pgf_draw_text(font, 276, y + 25, i == actionIdx ? g_theme.text_primary : g_theme.text_secondary, 0.86f, items[i]);
    }
}

void drawTaiAuditScreen(vita2d_pgf *font, int scanning, int scrollOffset, int selectedItem) {
    drawBackground();
    drawHeader(font, TR(TXT_TAI_TITLE), TR(TXT_TAI_SUB));

    if (scanning) {
        drawSpinner(font, 480, 260, TR(TXT_TAI_WAIT));
        drawFooterBar();
        return;
    }

    drawCard(40, 102, 880, 66);
    vita2d_pgf_draw_text(font, 56, 126,
                         g_taiAudit.conflictDetected ? g_theme.danger : g_theme.success,
                         0.85f,
                         g_taiAudit.conflictDetected ? TR(TXT_TAI_CONFLICT) : TR(TXT_TAI_NO_CONFLICT));

    char summary[160];
    snprintf(summary, sizeof(summary), "Config: %s  |  Unused/Bak: %d  |  Broken: %d  |  Dup: %d",
             g_taiAudit.activeConfig, g_taiAudit.unusedCount, g_taiAudit.brokenCount, g_taiAudit.duplicateCount);
    vita2d_pgf_draw_text(font, 56, 152, g_theme.text_secondary, 0.78f, summary);

    if (g_taiAudit.entryCount == 0) {
        drawCenteredText(font, 480, 280, g_theme.text_secondary, 1.0f, "No TaiHEN entries found.");
        drawFooterBar();
        drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    int maxVisible = 10;
    int start = scrollOffset;
    int end = start + maxVisible;
    if (end > g_taiAudit.entryCount) end = g_taiAudit.entryCount;

    for (int i = start; i < end; i++) {
        int row = i - start;
        int y = 178 + row * 30;
        TaiAuditEntry *e = &g_taiAudit.entries[i];

        if (i == selectedItem) {
            vita2d_draw_rectangle(40, y, 880, 28, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 28, g_theme.accent);
        } else if (row % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 28, g_theme.row_alt);
        }

        int canSel = ((e->status == TAI_UNUSED || e->status == TAI_BACKUP) && !e->isCritical);
        if (canSel) {
            drawCheckBox(50, y + 6, 16, e->userSelected);
        }

        const char *stLabel = "OK";
        int stCol = g_theme.success;
        if (e->status == TAI_UNUSED) { stLabel = "UNUSED"; stCol = g_theme.warning; }
        else if (e->status == TAI_BACKUP) { stLabel = "BACKUP"; stCol = g_theme.accent; }
        else if (e->status == TAI_BROKEN) { stLabel = "BROKEN"; stCol = g_theme.danger; }
        else if (e->status == TAI_DUPLICATE) { stLabel = "DUP"; stCol = g_theme.warning; }

        vita2d_pgf_draw_text(font, 76, y + 21, stCol, 0.80f, stLabel);
        vita2d_pgf_draw_text(font, 158, y + 21, g_theme.text_faint, 0.78f, e->section);

        char shortPath[48];
        truncateMiddleOrTail(e->path, shortPath, 42);
        int pCol = (i == selectedItem) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 276, y + 21, pCol, 0.84f, shortPath);

        if (e->isCritical) {
            vita2d_pgf_draw_text(font, 756, y + 21, g_theme.success, 0.74f, "[CRIT]");
        }
        if (e->size > 0) {
            char sz[32];
            formatSize(e->size, sz, sizeof(sz));
            vita2d_pgf_draw_text(font, 822, y + 21, g_theme.accent, 0.82f, sz);
        }
    }

    drawScrollbar(930, 178, 300, maxVisible, g_taiAudit.entryCount, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 70, 526, "X", TR(TXT_BTN_TOGGLE));
    drawButtonHint(font, 290, 526, "△", TR(TXT_BTN_DELETE_SEL));
    drawButtonHint(font, 510, 526, "□", TR(TXT_BTN_ACTIONS));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawTaiActionsModal(vita2d_pgf *font, int actionIdx) {
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 175));
    drawCard(240, 155, 480, 225);
    vita2d_draw_rectangle(241, 156, 478, 3, g_theme.accent);
    drawCenteredText(font, 480, 190, g_theme.text_primary, 1.12f, TR(TXT_BTN_ACTIONS));
    vita2d_draw_rectangle(260, 206, 440, 1, g_theme.border);

    const char *items[3] = {
        "Auto-Disable Broken & Duplicate Lines",
        "Backup config.txt to .bak",
        "Rescan Plugins & Folders"
    };
    for (int i = 0; i < 3; i++) {
        int y = 222 + i * 44;
        if (i == actionIdx) {
            vita2d_draw_rectangle(260, y, 440, 36, g_theme.selected);
            vita2d_draw_rectangle(260, y, 4, 36, g_theme.accent);
        }
        vita2d_pgf_draw_text(font, 276, y + 24, i == actionIdx ? g_theme.text_primary : g_theme.text_secondary, 0.86f, items[i]);
    }
}

void drawQuarantineScreen(vita2d_pgf *font, int busy, int scrollOffset, int selectedItem) {
    drawBackground();
    drawHeader(font, TR(TXT_QUARANTINE_TITLE), TR(TXT_QUARANTINE_SUB));

    if (busy) {
        drawSpinner(font, 480, 260, "Updating Quarantine Bin...");
        drawFooterBar();
        return;
    }

    char szBuf[32], hdr[128];
    formatSize(quarantineTotalBytes(), szBuf, sizeof(szBuf));
    snprintf(hdr, sizeof(hdr), "Quarantined Items: %d   |   Total Size: %s", (int)g_quarantineCount, szBuf);
    vita2d_pgf_draw_text(font, 40, 118, g_theme.accent, 0.82f, hdr);

    if (g_quarantineCount == 0) {
        drawCard(240, 210, 480, 100);
        drawCenteredText(font, 480, 268, g_theme.text_secondary, 1.0f, TR(TXT_QUARANTINE_EMPTY));
        drawFooterBar();
        drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    int maxVisible = 13;
    int start = scrollOffset;
    int end = start + maxVisible;
    if (end > g_quarantineCount) end = g_quarantineCount;

    for (int i = start; i < end; i++) {
        int row = i - start;
        int y = 136 + row * 27;
        QuarantineItem *q = &g_quarantineItems[i];

        if (i == selectedItem) {
            vita2d_draw_rectangle(40, y, 880, 26, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 26, g_theme.accent);
        } else if (row % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 26, g_theme.row_alt);
        }

        vita2d_pgf_draw_text(font, 50, y + 19, q->isDir ? g_theme.accent : g_theme.text_faint, 0.78f, q->isDir ? "[D]" : "[F]");
        vita2d_pgf_draw_text(font, 88, y + 19, g_theme.text_faint, 0.78f, q->timestamp);

        char shortOrig[48];
        truncateMiddleOrTail(q->origPath, shortOrig, 42);
        vita2d_pgf_draw_text(font, 248, y + 19, (i == selectedItem) ? g_theme.text_primary : g_theme.text_secondary, 0.84f, shortOrig);

        char s[32];
        formatSize(q->size, s, sizeof(s));
        vita2d_pgf_draw_text(font, 814, y + 19, g_theme.accent, 0.82f, s);
    }

    drawScrollbar(930, 136, 351, maxVisible, g_quarantineCount, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 70, 526, "X", TR(TXT_BTN_RESTORE));
    drawButtonHint(font, 290, 526, "△", TR(TXT_BTN_REMOVE));
    drawButtonHint(font, 510, 526, "□", TR(TXT_BTN_EMPTY_BIN));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawSysDiagScreen(vita2d_pgf *font, int scanning) {
    drawBackground();
    drawHeader(font, TR(TXT_SYSDIAG_TITLE), TR(TXT_SYSDIAG_SUB));

    if (scanning) {
        drawSpinner(font, 480, 260, "Reading system & battery sensors...");
        drawFooterBar();
        return;
    }

    drawCard(40, 108, 425, 372);
    vita2d_pgf_draw_text(font, 60, 138, g_theme.accent, 0.92f, "HARDWARE & BATTERY HEALTH");
    vita2d_draw_rectangle(60, 150, 385, 1, g_theme.border);

    const char *modelStr = "PS Vita";
    if (g_sysDiag.isPstv) modelStr = "PlayStation TV";
    else if (g_sysDiag.model == 0x00010000) modelStr = "PS Vita 1000 (OLED)";
    else if (g_sysDiag.model == 0x00020000) modelStr = "PS Vita 2000 (Slim LCD)";

    char line[128];
    snprintf(line, sizeof(line), "Model: %s", modelStr);
    vita2d_pgf_draw_text(font, 60, 178, g_theme.text_primary, 0.80f, line);

    snprintf(line, sizeof(line), "User: %s  (Confirm: %s)", g_sysDiag.username,
             g_sysDiag.enterButton == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE ? "O" : "X");
    vita2d_pgf_draw_text(font, 60, 204, g_theme.text_secondary, 0.78f, line);

    vita2d_draw_rectangle(60, 220, 385, 1, g_theme.border);

    snprintf(line, sizeof(line), "Battery: %d%% %s  |  Temp: %d C  |  %d mV",
             g_sysDiag.batPercent, g_sysDiag.batCharging ? "(Charging)" : "(Discharging)",
             g_sysDiag.batTempC, g_sysDiag.batVoltMv);
    vita2d_pgf_draw_text(font, 60, 248, g_sysDiag.batPercent <= 20 ? g_theme.danger : g_theme.success, 0.78f, line);

    snprintf(line, sizeof(line), "Battery SOH: %d%%  |  Cycles: %d",
             g_sysDiag.batSoh, g_sysDiag.batCycles);
    vita2d_pgf_draw_text(font, 60, 276, g_sysDiag.batSoh >= 80 ? g_theme.text_primary : g_theme.warning, 0.80f, line);

    vita2d_draw_rectangle(60, 294, 385, 1, g_theme.border);

    snprintf(line, sizeof(line), "Clocks: ARM %d MHz | BUS %d MHz | GPU %d MHz",
             g_sysDiag.armClk, g_sysDiag.busClk, g_sysDiag.gpuClk);
    vita2d_pgf_draw_text(font, 60, 322, g_theme.accent, 0.76f, line);

    char m1[24], m2[24], m3[24];
    formatSize(g_sysDiag.freeUserMem, m1, sizeof(m1));
    formatSize(g_sysDiag.freeCdram, m2, sizeof(m2));
    formatSize(g_sysDiag.freePhycont, m3, sizeof(m3));
    snprintf(line, sizeof(line), "Free User RAM: %s", m1);
    vita2d_pgf_draw_text(font, 60, 352, g_theme.text_secondary, 0.78f, line);
    snprintf(line, sizeof(line), "CDRAM: %s  |  PhyCont: %s", m2, m3);
    vita2d_pgf_draw_text(font, 60, 378, g_theme.text_secondary, 0.78f, line);

    vita2d_draw_rectangle(60, 400, 385, 1, g_theme.border);
    if (g_sysDiag.ur0LowSpace) {
        vita2d_pgf_draw_text(font, 60, 434, g_theme.danger, 0.82f, "ALERT: ur0: free space < 100 MB! Clean ur0!");
    } else {
        vita2d_pgf_draw_text(font, 60, 434, g_theme.success, 0.82f, "ur0: internal flash health is GOOD.");
    }

    drawCard(485, 108, 435, 372);
    vita2d_pgf_draw_text(font, 505, 138, g_theme.accent, 0.92f, "MOUNTED PARTITIONS");
    vita2d_draw_rectangle(505, 150, 395, 1, g_theme.border);

    for (int i = 0; i < g_sysDiag.volumeCount && i < 8; i++) {
        SysDiagVolume *v = &g_sysDiag.volumes[i];
        int y = 166 + i * 38;
        char fStr[24], tStr[24];
        formatSize(v->freeSize, fStr, sizeof(fStr));
        formatSize(v->totalSize, tStr, sizeof(tStr));

        vita2d_pgf_draw_text(font, 505, y + 12, g_theme.text_primary, 0.78f, v->name);
        if (v->totalSize > 0) {
            snprintf(line, sizeof(line), "%s free / %s (%d%%)", fStr, tStr, v->usedPercent);
            vita2d_pgf_draw_text(font, 575, y + 12, g_theme.text_secondary, 0.74f, line);

            int col = v->usedPercent >= 90 ? g_theme.danger : (v->usedPercent >= 80 ? g_theme.warning : g_theme.accent);
            drawGaugeBar(505, y + 18, 395, 9, v->usedPercent, col);
        } else {
            vita2d_pgf_draw_text(font, 575, y + 12, g_theme.text_faint, 0.74f, "Mounted (read-only / system)");
        }
    }

    drawFooterBar();
    drawButtonHint(font, 260, 526, "□", TR(TXT_BTN_RESCAN));
    drawButtonHint(font, 580, 526, "O", TR(TXT_BTN_BACK));
}

void drawHistoryScreen(vita2d_pgf *font, int scrollOffset, int showSessionLog) {
    drawBackground();
    if (showSessionLog) {
        drawHeader(font, TR(TXT_SESSION_LOG_TITLE), TR(TXT_SESSION_LOG_SUB));
        if (s_sessionLogCount == 0) {
            drawCard(240, 220, 480, 100);
            drawCenteredText(font, 480, 276, g_theme.text_secondary, 1.0f, TR(TXT_SESSION_LOG_EMPTY));
            drawFooterBar();
            drawButtonHint(font, 220, 526, "△", TR(TXT_TOOL_HISTORY));
            drawButtonHint(font, 600, 526, "O", TR(TXT_BTN_BACK));
            return;
        }

        int maxVisible = 13;
        int start = scrollOffset;
        int end = start + maxVisible;
        if (end > s_sessionLogCount) end = s_sessionLogCount;

        for (int i = start; i < end; i++) {
            int row = i - start;
            int y = 114 + row * 27;
            if (row % 2 == 1) vita2d_draw_rectangle(40, y, 880, 26, g_theme.row_alt);
            char clipped[82];
            truncateMiddleOrTail(s_sessionLogLines[i], clipped, 74);
            int col = g_theme.text_secondary;
            if (strncmp(s_sessionLogLines[i], "DELETE", 6) == 0 || strncmp(s_sessionLogLines[i], "QUARANTINE", 10) == 0) col = g_theme.success;
            else if (strncmp(s_sessionLogLines[i], "SKIP", 4) == 0 || strncmp(s_sessionLogLines[i], "DRY-RUN", 7) == 0) col = g_theme.warning;
            else if (strncmp(s_sessionLogLines[i], "FAIL", 4) == 0) col = g_theme.danger;
            else if (s_sessionLogLines[i][0] == '[') col = g_theme.accent;
            vita2d_pgf_draw_text(font, 50, y + 19, col, 0.80f, clipped);
        }
        drawScrollbar(930, 114, 351, maxVisible, s_sessionLogCount, scrollOffset);

        drawFooterBar();
        drawButtonHint(font, 80, 526, "↕", TR(TXT_BTN_NAVIGATE));
        drawButtonHint(font, 290, 526, "L/R", "Page");
        drawButtonHint(font, 460, 526, "△", "History");
        drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    drawHeader(font, TR(TXT_HISTORY_TITLE), TR(TXT_HISTORY_SUB));

    LifetimeStats st;
    historyGetLifetimeStats(&st);
    char totalBuf[32];
    formatSize(st.totalBytesFreed, totalBuf, sizeof(totalBuf));

    drawCard(40, 102, 880, 50);
    char hdr[140];
    snprintf(hdr, sizeof(hdr), "Lifetime Cleanups: %u   |   Files Processed: %llu   |   Total Freed: %s",
             st.totalCleanups, st.totalFilesDeleted, totalBuf);
    drawCenteredText(font, 480, 134, g_theme.accent, 0.88f, hdr);

    int count = historyGetCount();
    if (count == 0) {
        drawCard(240, 220, 480, 100);
        drawCenteredText(font, 480, 276, g_theme.text_secondary, 1.0f, TR(TXT_HISTORY_EMPTY));
        drawFooterBar();
        drawButtonHint(font, 220, 526, "△", TR(TXT_BTN_SESSION_LOG));
        drawButtonHint(font, 600, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    int maxVisible = 13;
    int start = scrollOffset;
    int end = start + maxVisible;
    if (end > count) end = count;

    for (int i = start; i < end; i++) {
        int row = i - start;
        int y = 164 + row * 24;
        const HistoryEntry *e = historyGetEntry(i);
        if (!e) continue;

        if (row % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 23, g_theme.row_alt);
        }

        char sz[32];
        formatSize(e->bytesFreed, sz, sizeof(sz));
        vita2d_pgf_draw_text(font, 52, y + 18, g_theme.text_faint, 0.80f, e->timestamp);
        vita2d_pgf_draw_text(font, 260, y + 18, g_theme.text_primary, 0.82f, e->mode);

        char files[32];
        snprintf(files, sizeof(files), "%d files", e->deleted);
        vita2d_pgf_draw_text(font, 510, y + 18, g_theme.text_secondary, 0.82f, files);
        vita2d_pgf_draw_text(font, 650, y + 18, g_theme.accent, 0.82f, sz);
        vita2d_pgf_draw_text(font, 795, y + 18, e->interrupted ? g_theme.warning : g_theme.success, 0.78f,
                             e->interrupted ? "PARTIAL" : "OK");
    }

    drawScrollbar(930, 164, 312, maxVisible, count, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 40, 526, "↕", TR(TXT_BTN_NAVIGATE));
    drawButtonHint(font, 240, 526, "△", TR(TXT_BTN_SESSION_LOG));
    drawButtonHint(font, 480, 526, "□", TR(TXT_BTN_CLEAR));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawWhitelistScreen(vita2d_pgf *font, int scrollOffset, int selectedItem) {
    drawBackground();
    drawHeader(font, TR(TXT_WHITELIST_TITLE), TR(TXT_WHITELIST_SUB));

    int count = whitelistGetCount();
    if (count == 0) {
        drawCard(220, 210, 520, 100);
        drawCenteredText(font, 480, 268, g_theme.text_secondary, 1.0f, TR(TXT_WHITELIST_EMPTY));
        drawFooterBar();
        drawButtonHint(font, 260, 526, "□", "Add Entry");
        drawButtonHint(font, 620, 526, "O", TR(TXT_BTN_BACK));
        return;
    }

    int maxVisible = 13;
    int start = scrollOffset;
    int end = start + maxVisible;
    if (end > count) end = count;

    for (int i = start; i < end; i++) {
        int row = i - start;
        int y = 114 + row * 28;

        if (i == selectedItem) {
            vita2d_draw_rectangle(40, y, 880, 27, g_theme.selected);
            vita2d_draw_rectangle(40, y, 3, 27, g_theme.accent);
        } else if (row % 2 == 1) {
            vita2d_draw_rectangle(40, y, 880, 27, g_theme.row_alt);
        }

        char buf[76];
        truncateMiddleOrTail(whitelistGetItem(i), buf, 68);
        int col = (i == selectedItem) ? g_theme.text_primary : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 56, y + 20, col, 0.88f, buf);
    }

    drawScrollbar(930, 114, 364, maxVisible, count, scrollOffset);

    drawFooterBar();
    drawButtonHint(font, 40, 526, "X", TR(TXT_BTN_REMOVE));
    drawButtonHint(font, 230, 526, "□", "Add Entry");
    drawButtonHint(font, 440, 526, "△", TR(TXT_BTN_CLEAR));
    drawButtonHint(font, 760, 526, "O", TR(TXT_BTN_BACK));
}

void drawUpdateScreen(vita2d_pgf *font, int busy) {
    drawBackground();
    drawHeader(font, TR(TXT_UPDATE_TITLE), TR(TXT_UPDATE_SUB));

    drawCard(60, 108, 840, 118);
    vita2d_draw_rectangle(61, 109, 838, 3, g_theme.accent);

    char verLine[96];
    snprintf(verLine, sizeof(verLine), "Current Version: %s", APP_VERSION);
    vita2d_pgf_draw_text(font, 88, 146, g_theme.text_primary, 0.96f, verLine);

    if (g_updateState.latestVer[0]) {
        char latLine[96];
        snprintf(latLine, sizeof(latLine), "GitHub Latest: v%.15s", g_updateState.latestVer);
        int lcol = g_updateState.updateAvailable ? g_theme.success : g_theme.text_secondary;
        vita2d_pgf_draw_text(font, 420, 146, lcol, 0.96f, latLine);
    }

    int stCol = g_theme.text_secondary;
    if (g_updateState.netError) stCol = g_theme.danger;
    else if (g_updateState.installedDirect || g_updateState.updateAvailable) stCol = g_theme.success;
    else if (g_updateState.hasChecked) stCol = g_theme.accent;
    else if (busy) stCol = g_theme.warning;

    vita2d_pgf_draw_text(font, 88, 184, stCol, 0.92f,
                         g_updateState.statusMsg[0] ? g_updateState.statusMsg : "Ready to check GitHub releases");

    if (g_updateState.expectedSize > 0) {
        char szBuf[24], szLine[64];
        formatSize(g_updateState.expectedSize, szBuf, sizeof(szBuf));
        snprintf(szLine, sizeof(szLine), "Package: %.23s", szBuf);
        vita2d_pgf_draw_text(font, 680, 184, g_theme.text_faint, 0.80f, szLine);
    }

    drawCard(60, 238, 840, 236);
    if (busy && g_updateState.expectedSize > 0) {
        int pct = (int)((g_updateState.downloadedBytes * 100ULL) / g_updateState.expectedSize);
        drawGaugeBar(100, 300, 760, 18, pct, g_theme.accent);
        char dlBuf[32], totBuf[32], progLine[96];
        formatSize(g_updateState.downloadedBytes, dlBuf, sizeof(dlBuf));
        formatSize(g_updateState.expectedSize, totBuf, sizeof(totBuf));
        snprintf(progLine, sizeof(progLine), "Downloaded %.23s / %.23s (%d%%)", dlBuf, totBuf, pct);
        drawCenteredText(font, 480, 354, g_theme.text_primary, 0.94f, progLine);
    } else if (busy) {
        drawSpinner(font, 480, 326, g_updateState.statusMsg[0] ? g_updateState.statusMsg : "Contacting GitHub...");
    } else {
        vita2d_pgf_draw_text(font, 88, 272, g_theme.accent, 0.86f, "RELEASE DETAILS & SAFETY");
        vita2d_draw_rectangle(88, 284, 784, 1, g_theme.border);

        const char *notes = g_updateState.releaseNotes[0]
                                ? g_updateState.releaseNotes
                                : "Repository: github.com/theheroGAC/PSV-Cleaner (ZIP CRC-32 verified)";
        char lineBuf[96];
        int len = (int)strlen(notes);
        int offset = 0;
        for (int row = 0; row < 4 && offset < len; row++) {
            int chunk = 78;
            if (offset + chunk > len) chunk = len - offset;
            memcpy(lineBuf, notes + offset, (size_t)chunk);
            lineBuf[chunk] = '\0';
            vita2d_pgf_draw_text(font, 88, 314 + row * 28, g_theme.text_secondary, 0.76f, lineBuf);
            offset += chunk;
        }

        if (g_updateState.installedDirect) {
            vita2d_pgf_draw_text(font, 88, 444, g_theme.success, 0.84f,
                                 "Update verified & installed to ux0:app/CLEAN0000! Press [X] to restart.");
        } else if (!g_updateState.netError && g_updateState.savedVpkPath[0]) {
            vita2d_pgf_draw_text(font, 88, 444, g_theme.accent, 0.82f,
                                 "Verified VPK saved: ux0:data/PSV_Cleaner/PSV_Cleaner_update.vpk (install via VitaShell)");
        } else {
            vita2d_pgf_draw_text(font, 88, 444, g_theme.text_faint, 0.76f,
                                 "All downloads are CRC-32 checked before modifying app0:/eboot.bin.");
        }
    }

    drawFooterBar();
    if (busy) {
        drawButtonHint(font, 410, 526, "O", TR(TXT_BTN_CANCEL));
    } else {
        if (g_updateState.installedDirect) {
            drawButtonHint(font, 180, 526, "X", "Restart App");
        } else if (g_updateState.updateAvailable && g_updateState.downloadUrl[0]) {
            drawButtonHint(font, 180, 526, "X", TR(TXT_BTN_INSTALL_UPD));
        }
        drawButtonHint(font, 430, 526, "□", TR(TXT_BTN_CHECK_UPD));
        drawButtonHint(font, 700, 526, "O", TR(TXT_BTN_BACK));
    }
}

void drawAboutScreen(vita2d_pgf *font) {
    drawBackground();
    drawHeader(font, TR(TXT_ABOUT_TITLE), TR(TXT_ABOUT_SUB));

    drawCard(40, 108, 430, 368);
    vita2d_pgf_draw_text(font, 60, 140, g_theme.accent, 0.95f, "CONTROLS & SHORTCUTS");
    vita2d_draw_rectangle(60, 152, 390, 1, g_theme.border);

    const char *controls[] = {
        "D-Pad / Left Stick: Navigate tiles & lists",
        "Touch Screen: Tap tiles, rows & modals",
        "[X] Cross: Open, Confirm or Toggle item",
        "[△] Triangle: Clean / Delete highlighted",
        "[□] Square: Actions (Sort/Filter/Backup)",
        "[O] Circle: Always Back / Cancel / Exit",
        "[L / R] Triggers: Fast Page (or Switch Vol)",
        "Home Grid: Pick any tool with 1 tap or X",
        "Quarantine: X Restores, △ Purges forever",
        "TaiHEN / Orphan: Extra tools inside [□]"
    };
    for (int i = 0; i < 10; i++) {
        vita2d_pgf_draw_text(font, 60, 182 + i * 28, g_theme.text_secondary, 0.74f, controls[i]);
    }

    drawCard(490, 108, 430, 368);
    vita2d_pgf_draw_text(font, 510, 140, g_theme.accent, 0.95f, "SAFETY ENGINE v2 & CREDITS");
    vita2d_draw_rectangle(510, 152, 390, 1, g_theme.border);

    vita2d_pgf_draw_text(font, 510, 182, g_theme.success, 0.80f, "QUARANTINE SAFE BIN & DRY-RUN:");
    vita2d_pgf_draw_text(font, 510, 204, g_theme.text_secondary, 0.73f, "ux0: <=64MB moves to Restore Bin; Dry-Run tests safely.");

    vita2d_pgf_draw_text(font, 510, 236, g_theme.accent, 0.80f, "UNIVERSAL APP & PORT ENGINE:");
    vita2d_pgf_draw_text(font, 510, 258, g_theme.text_secondary, 0.73f, "Cleans caches/logs across all games & homebrew ports.");

    vita2d_pgf_draw_text(font, 510, 290, g_theme.warning, 0.80f, "REVIEW & CARTRIDGE AWARE:");
    vita2d_pgf_draw_text(font, 510, 312, g_theme.text_secondary, 0.73f, "Screenshots, VPK/PKG, and cartridge bubbles need review.");

    vita2d_pgf_draw_text(font, 510, 344, g_theme.danger, 0.80f, "STRICTLY PROTECTED:");
    vita2d_pgf_draw_text(font, 510, 366, g_theme.text_secondary, 0.73f, "os0/vs0/gro0/tai/savedata, id.dat, app.db & Whitelist.");

    vita2d_draw_rectangle(510, 392, 390, 1, g_theme.border);
    vita2d_pgf_draw_text(font, 510, 422, g_theme.text_primary, 0.82f, "Original Creator: theheroGAC");
    vita2d_pgf_draw_text(font, 510, 448, g_theme.text_faint, 0.74f, "v1.19 | VitaSDK & vita2d");

    drawFooterBar();
    drawButtonHint(font, 420, 526, "O", TR(TXT_BTN_BACK));
}

void startSizeCalc() {
    if (isBgBusy()) return;
    requestBgTask(BG_TASK_CALC_SIZE);
}

static void adjustScroll(int selected, int *scroll, int maxVisible) {
    if (selected < *scroll) *scroll = selected;
    if (selected >= *scroll + maxVisible) *scroll = selected - maxVisible + 1;
    if (*scroll < 0) *scroll = 0;
}

static void pageMove(int *selected, int *scroll, int count, int maxVisible, int delta) {
    if (count <= 0) return;
    *selected += delta;
    if (*selected < 0) *selected = 0;
    if (*selected >= count) *selected = count - 1;
    adjustScroll(*selected, scroll, maxVisible);
}

int main() {
    sceSysmoduleLoadModule(SCE_SYSMODULE_PGF);
    sceSysmoduleLoadModule(SCE_SYSMODULE_APPUTIL);
    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);

    SceAppUtilInitParam initParam;
    SceAppUtilBootParam bootParam;
    memset(&initParam, 0, sizeof(initParam));
    memset(&bootParam, 0, sizeof(bootParam));
    sceAppUtilInit(&initParam, &bootParam);

    SceCommonDialogConfigParam dlgCfg;
    sceCommonDialogConfigParamInit(&dlgCfg);
    sceCommonDialogSetConfigParam(&dlgCfg);

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    memset(&g_touchPanel, 0, sizeof(g_touchPanel));
    sceTouchGetPanelInfo(SCE_TOUCH_PORT_FRONT, &g_touchPanel);

    vita2d_init();
    vita2d_system_pgf_config fontConfigs[2] = {
        {SCE_FONT_LANGUAGE_LATIN, isLatinChar},
        {SCE_FONT_LANGUAGE_JAPANESE, NULL}
    };
    vita2d_pgf *font = vita2d_load_system_pgf(2, fontConfigs);
    if (!font) font = vita2d_load_default_pgf();
    g_draw_font = font;
    if (!font) {
        sceAppUtilShutdown();
        vita2d_fini();
        return -1;
    }

    SceCtrlData pad;
    SceTouchData touch;
    unsigned int prevButtons = 0;
    int prevAnalogDir = 0;
    int analogCooldown = 0;
    int prevAnalogX = 0;
    int analogXCooldown = 0;
    int prevTouchDown = 0;
    int touchStartY = 0;
    int touchLastX = 0;
    int touchLastY = 0;
    int touchDragged = 0;

    initEmergencyStop();
    loadSettings();
    detectSystemLanguage();
    applyThemeColors(&g_theme);
    startBgWorker();

    g_batPct = scePowerGetBatteryLifePercent();
    g_batChg = scePowerIsBatteryCharging();

    char spaceValueText[32];
    strcpy(spaceValueText, TR(TXT_SCANNING));
    int spaceKnown = 0;

    MenuOptions menu;
    initMenuOptions(&menu, PROFILE_SELECTIVE);

    PreviewState preview;
    memset(&preview, 0, sizeof(preview));
    preview.sortMode = SORT_BY_NAME;

    AppListState appState;
    memset(&appState, 0, sizeof(appState));
    appState.sortMode = SORT_BY_SIZE;

    int previewScanning = 0;
    int appScanning = 0;
    int cleaningInProgress = 0;
    int appCleaningInProgress = 0;
    int sizeCalcQueued = 0;

    int showMenu = 0;
    int showPreview = 0;
    int showPreviewActions = 0;
    int previewActionIdx = 0;
    int showDeleteConfirmation = 0;
    int showCleanAllConfirmation = 0;
    int cleanSubsetTarget = 0;
    int showProfileSelect = 0;
    CleaningProfile selectedProfile = PROFILE_SMART;
    int homeCursor = 0;
    int running = 1;
    int currentFrame = 0;

    int showToolsMenu = 0;
    int toolsMenuSelected = 0;
    int toolsMenuScroll = 0;

    int showAnalyzer = 0;
    int analyzerScanning = 0;
    int analyzerSelected = 0;
    int analyzerScroll = 0;
    int showAnalyzerDeleteConfirm = 0;
    int showAnalyzerActions = 0;
    int analyzerActionIdx = 0;
    char analyzerPathStack[ANALYZER_MAX_DEPTH][MAX_PATH_LENGTH];

    int showAppActions = 0;
    int appActionIdx = 0;

    int showSmartClean = 0;
    int smartCleanPhase = 0;
    int smartGroupCursor = 0;

    int showOrphanScan = 0;
    int orphanScanPhase = 0;
    int orphanScrollOffset = 0;
    int orphanSelectedItem = 0;
    int showOrphanDeleteConfirm = 0;
    int orphanDeleting = 0;
    int showOrphanActions = 0;
    int orphanActionIdx = 0;
    int orphanBackupBusy = 0;

    int showLargeFiles = 0;
    int largeScanning = 0;
    int largeDeleting = 0;
    int largeScrollOffset = 0;
    int largeSelectedItem = 0;
    int showLargeDeleteConfirm = 0;
    int showLargeActions = 0;
    int largeActionIdx = 0;

    int showTaiAudit = 0;
    int taiScanning = 0;
    int taiBusy = 0;
    int taiScrollOffset = 0;
    int taiSelectedItem = 0;
    int showTaiDeleteConfirm = 0;
    int showTaiActions = 0;
    int taiActionIdx = 0;

    int showQuarantine = 0;
    int quarantineBusy = 0;
    int quarantineScroll = 0;
    int quarantineSelected = 0;
    int showQuarantineEmptyConfirm = 0;

    int showSysDiag = 0;
    int sysDiagScanning = 0;

    int showHistory = 0;
    int historyScroll = 0;
    int showSessionLog = 0;

    int showWhitelist = 0;
    int whitelistScroll = 0;
    int whitelistSelected = 0;

    int showUpdate = 0;
    int updateBusy = 0;

    int showAbout = 0;

    ResultKind resultKind = RESULT_NONE;
    int resultCleanupNum = 0;
    int resultFilesDeleted = 0;
    char resultSpaceText[32] = "";
    char resultTitleId[128] = "";

    startSizeCalc();

    while (running) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        memset(&touch, 0, sizeof(touch));
        sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
        currentFrame++;
        g_animFrame++;

        if ((currentFrame % 60) == 0) {
            g_batPct = scePowerGetBatteryLifePercent();
            g_batChg = scePowerIsBatteryCharging();
        }

        unsigned int pressed = pad.buttons & ~prevButtons;
        prevButtons = pad.buttons;

        int analogDir = 0;
        if (pad.ly < 60) analogDir = -1;
        else if (pad.ly > 196) analogDir = 1;
        int analogUp = 0, analogDown = 0;
        if (analogDir != 0) {
            if (analogDir != prevAnalogDir || analogCooldown <= 0) {
                if (analogDir < 0) analogUp = 1;
                else analogDown = 1;
                analogCooldown = (analogDir != prevAnalogDir) ? 14 : 5;
            } else {
                analogCooldown--;
            }
        } else {
            analogCooldown = 0;
        }
        prevAnalogDir = analogDir;

        int analogX = 0;
        if (pad.lx < 60) analogX = -1;
        else if (pad.lx > 196) analogX = 1;
        int analogLeft = 0, analogRight = 0;
        if (analogX != 0) {
            if (analogX != prevAnalogX || analogXCooldown <= 0) {
                if (analogX < 0) analogLeft = 1;
                else analogRight = 1;
                analogXCooldown = (analogX != prevAnalogX) ? 14 : 5;
            } else {
                analogXCooldown--;
            }
        } else {
            analogXCooldown = 0;
        }
        prevAnalogX = analogX;

        int tapX = -1, tapY = -1, swipeSteps = 0;
        if (touch.reportNum > 0) {
            int maxX = (g_touchPanel.maxDispX > 0) ? g_touchPanel.maxDispX : 1920;
            int maxY = (g_touchPanel.maxDispY > 0) ? g_touchPanel.maxDispY : 1088;
            int tx = (touch.report[0].x * 960) / maxX;
            int ty = (touch.report[0].y * 544) / maxY;
            if (!prevTouchDown) {
                prevTouchDown = 1;
                touchStartY = ty;
                touchLastX = tx;
                touchLastY = ty;
                touchDragged = 0;
            } else {
                int dy = ty - touchLastY;
                if (abs(ty - touchStartY) > 16) touchDragged = 1;
                touchLastX = tx;
                if (dy >= 24) {
                    swipeSteps = -1;
                    touchLastY = ty;
                } else if (dy <= -24) {
                    swipeSteps = 1;
                    touchLastY = ty;
                }
            }
        } else {
            if (prevTouchDown && !touchDragged) {
                tapX = touchLastX;
                tapY = touchLastY;
            }
            prevTouchDown = 0;
            touchDragged = 0;
        }

        int navUp = (pressed & SCE_CTRL_UP) || analogUp || (swipeSteps < 0);
        int navDown = (pressed & SCE_CTRL_DOWN) || analogDown || (swipeSteps > 0);
        int navLeft = (pressed & SCE_CTRL_LEFT) || analogLeft;
        int navRight = (pressed & SCE_CTRL_RIGHT) || analogRight;
        int bgDone = !isBgBusy();

        if (appCleaningInProgress && bgDone) {
            appCleaningInProgress = 0;
            endOperation();

            if (!g_bgDryRunWasActive) {
                resultCleanupNum = loadCleanupCounter() + 1;
                saveCleanupCounter(resultCleanupNum);
            }
            resultFilesDeleted = getDeletedFilesCount();
            formatSize(g_bgSpaceFreed, resultSpaceText, sizeof(resultSpaceText));
            if (appState.appList && appState.selectedRow < appState.visibleCount) {
                AppInfo *a = &appState.appList->apps[appState.visibleIndices[appState.selectedRow]];
                if (a->isDataPort) {
                    snprintf(resultTitleId, sizeof(resultTitleId), "%s", a->appName);
                } else {
                    snprintf(resultTitleId, sizeof(resultTitleId), "%s%s%s",
                             a->titleId, a->appName[0] ? " - " : "", a->appName);
                }
            }
            resultKind = RESULT_APP_CLEANED;

            startAppScan(&appState);
            appScanning = 1;
            sizeCalcQueued = 1;
            spaceKnown = 0;
            strcpy(spaceValueText, TR(TXT_SCANNING));
        }

        if (showAnalyzer && analyzerScanning && bgDone) {
            analyzerScanning = 0;
            analyzerSelected = 0;
            analyzerScroll = 0;
        }

        if (showSmartClean && bgDone) {
            if (smartCleanPhase == 0) {
                smartCleanPhase = 1;
                smartGroupCursor = 0;
            } else if (smartCleanPhase == 2) {
                smartCleanPhase = 3;
            }
        }

        if (showOrphanScan && orphanScanPhase == 0 && bgDone && !orphanDeleting && !orphanBackupBusy) {
            orphanScanPhase = 1;
            orphanSelectedItem = 0;
            orphanScrollOffset = 0;
        }

        if (orphanBackupBusy && bgDone) {
            orphanBackupBusy = 0;
            if (g_bgLastActionOk) {
                showNotificationKind("Backup ZIP OK", g_bgLastActionMsg, 1);
            } else {
                showNotificationKind("Backup Info", g_bgLastActionMsg[0] ? g_bgLastActionMsg : "Could not create ZIP archive", 2);
            }
            if (orphanSelectedItem >= g_orphanItemCount && g_orphanItemCount > 0) {
                orphanSelectedItem = g_orphanItemCount - 1;
            }
        }

        if (orphanDeleting && bgDone) {
            orphanDeleting = 0;
            showOrphanScan = 0;
            showSmartClean = 1;
            smartCleanPhase = 3;
            if (orphanSelectedItem >= g_orphanItemCount) orphanSelectedItem = 0;
        }

        if (showLargeFiles && largeScanning && bgDone) {
            largeScanning = 0;
            largeSelectedItem = 0;
            largeScrollOffset = 0;
        }

        if (largeDeleting && bgDone) {
            largeDeleting = 0;
            showLargeFiles = 0;
            showSmartClean = 1;
            smartCleanPhase = 3;
        }

        if (showTaiAudit && (taiScanning || taiBusy) && bgDone) {
            if (taiBusy) {
                showNotificationKind(g_bgLastActionOk ? "Config Fixed" : "TaiHEN Auditor", g_bgLastActionMsg, g_bgLastActionOk ? 1 : 2);
            }
            taiScanning = 0;
            taiBusy = 0;
            taiSelectedItem = 0;
            taiScrollOffset = 0;
        }

        if (showQuarantine && quarantineBusy && bgDone) {
            quarantineBusy = 0;
            if (g_bgLastActionMsg[0]) {
                showNotificationKind("Quarantine", g_bgLastActionMsg, g_bgLastActionOk ? 1 : 3);
                g_bgLastActionMsg[0] = '\0';
            }
            if (quarantineSelected >= g_quarantineCount) {
                quarantineSelected = g_quarantineCount > 0 ? g_quarantineCount - 1 : 0;
            }
            adjustScroll(quarantineSelected, &quarantineScroll, 14);
        }

        if (showSysDiag && sysDiagScanning && bgDone) {
            sysDiagScanning = 0;
        }

        if (showUpdate && updateBusy && bgDone) {
            updateBusy = 0;
            if (!g_updateState.netError && (g_updateState.installedDirect || g_updateState.savedVpkPath[0] || g_updateState.updateAvailable)) {
                showNotificationKind("PSV Cleaner", g_updateState.statusMsg, 1);
            } else if (g_updateState.netError) {
                showNotificationKind("Update", g_updateState.statusMsg[0] ? g_updateState.statusMsg : "Check failed", 3);
            }
        }

        if (cleaningInProgress && bgDone) {
            cleaningInProgress = 0;
            g_progressCallback = NULL;

            int cleaningInterrupted = isEmergencyStopRequested();
            endOperation();

            resultFilesDeleted = getDeletedFilesCount();
            unsigned long long freedDisp = g_bgSpaceFreed;
            formatSize(freedDisp, resultSpaceText, sizeof(resultSpaceText));

            if (cleaningInterrupted) {
                cleanupAfterEmergencyStop();
                resultKind = RESULT_INTERRUPTED;
            } else {
                if (!g_bgDryRunWasActive) {
                    resultCleanupNum = loadCleanupCounter() + 1;
                    saveCleanupCounter(resultCleanupNum);
                    showNotification("PSV Cleaner", TR(TXT_CLEANING_DONE));
                } else {
                    showNotificationKind("Dry Run", TR(TXT_DRY_RUN_DESC), 2);
                }
                resultKind = RESULT_CLEAN_DONE;
            }

            if (preview.fileList) {
                freeFileList(preview.fileList);
                preview.fileList = NULL;
                preview.visibleCount = 0;
            }

            spaceKnown = 0;
            strcpy(spaceValueText, TR(TXT_SCANNING));
            startSizeCalc();
        }

        if (bgDone) {
            if (previewScanning) {
                previewScanning = 0;
                rebuildPreviewView(&preview);
                g_bgPreviewList = NULL;
            }
            if (appScanning) {
                appScanning = 0;
                rebuildAppView(&appState);
                g_bgAppList = NULL;
            }
            if (sizeCalcQueued) {
                sizeCalcQueued = 0;
                requestBgTask(BG_TASK_CALC_SIZE);
            } else {
                formatSize(g_cachedSpaceSize, spaceValueText, sizeof(spaceValueText));
                spaceKnown = 1;
            }
        }

        if ((previewScanning || appScanning || cleaningInProgress || appCleaningInProgress ||
             largeScanning || orphanBackupBusy || analyzerScanning || taiScanning || updateBusy) && currentFrame % 120 == 0) {
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        }

        vita2d_start_drawing();
        vita2d_clear_screen();

        if (cleaningInProgress || largeDeleting || (showOrphanScan && orphanDeleting) || (showSmartClean && smartCleanPhase == 2)) {
            drawProgressBar(font, cleaningInProgress ? getLastProgressPercent() : getScanProgress());
        } else if (appCleaningInProgress) {
            drawAppCleaningScreen(font);
        } else if (resultKind != RESULT_NONE) {
            drawResultScreen(font, resultKind, resultCleanupNum, resultTitleId, resultSpaceText, resultFilesDeleted);
        } else if (orphanBackupBusy) {
            drawBackground();
            drawHeader(font, TR(TXT_ORPHAN_TITLE), "ZIP Save Backup");
            drawSpinner(font, 480, 260, "Creating & verifying ZIP backup...");
            drawFooterBar();
        } else if (showCleanAllConfirmation) {
            drawPreviewScreen(font, &preview, previewScanning);
            int cnt = 0;
            unsigned long long sz = 0;
            if (cleanSubsetTarget == 1) {
                cnt = countPreviewSelected(&preview);
                sz = sumPreviewSelectedSize(&preview);
            } else {
                cnt = preview.visibleCount;
                sz = preview.totalVisibleSize;
            }
            drawCleanAllConfirmation(font, cnt, sz);
        } else if (showDeleteConfirmation) {
            drawPreviewScreen(font, &preview, previewScanning);
            drawDeleteConfirmation(font, &preview);
        } else if (showPreviewActions) {
            drawPreviewScreen(font, &preview, previewScanning);
            drawPreviewActionsModal(font, previewActionIdx);
        } else if (showAppActions) {
            drawAppListScreen(font, &appState, appScanning);
            drawAppActionsModal(font, appActionIdx);
        } else if (appState.showAppList) {
            drawAppListScreen(font, &appState, appScanning);
        } else if (showOrphanDeleteConfirm) {
            drawOrphanScanScreen(font, orphanScanPhase, orphanScrollOffset, orphanSelectedItem);
            drawOrphanDeleteConfirmation(font);
        } else if (showOrphanActions && g_orphanItemCount > 0) {
            drawOrphanScanScreen(font, orphanScanPhase, orphanScrollOffset, orphanSelectedItem);
            SafetyItem *it = &g_orphanItems[orphanSelectedItem];
            int isSave = (it->category == CAT_PROTECTED && isSavedataPathUI(it->path));
            drawOrphanActionsModal(font, it, orphanActionIdx, isSave);
        } else if (showOrphanScan) {
            drawOrphanScanScreen(font, orphanScanPhase, orphanScrollOffset, orphanSelectedItem);
        } else if (showSmartClean) {
            if (smartCleanPhase == 0) {
                drawBackground(); drawHeader(font, TR(TXT_SMART_TITLE), ""); drawSpinner(font, 480, 260, TR(TXT_SMART_SCAN_WAIT)); drawFooterBar();
            } else if (smartCleanPhase == 1) {
                drawSmartPreview(font, smartGroupCursor);
            } else if (smartCleanPhase == 3) {
                drawSmartReport(font);
            }
        } else if (showAnalyzerDeleteConfirm) {
            drawAnalyzerScreen(font, analyzerScanning, analyzerSelected, analyzerScroll);
            vita2d_draw_rectangle(0, 0, 960, 544, RGBA(0, 0, 0, 170));
            drawCard(220, 180, 520, 190);
            vita2d_draw_rectangle(221, 181, 518, 3, g_theme.danger);
            drawCenteredText(font, 480, 220, g_theme.text_primary, 1.25f, TR(TXT_DELETE_FILE));
            char nm[52];
            truncateMiddleOrTail(g_analyzerDirEntries[analyzerSelected].name, nm, 48);
            drawCenteredText(font, 480, 265, g_theme.warning, 0.9f, nm);
            drawButtonHint(font, 300, 336, "X", TR(TXT_BTN_CONFIRM));
            drawButtonHint(font, 540, 336, "O", TR(TXT_BTN_CANCEL));
        } else if (showAnalyzerActions) {
            drawAnalyzerScreen(font, analyzerScanning, analyzerSelected, analyzerScroll);
            drawAnalyzerActionsModal(font, analyzerActionIdx);
        } else if (showAnalyzer) {
            drawAnalyzerScreen(font, analyzerScanning, analyzerSelected, analyzerScroll);
        } else if (showLargeDeleteConfirm) {
            drawLargeFilesScreen(font, largeScanning, largeScrollOffset, largeSelectedItem);
            int selCount = 0;
            unsigned long long selBytes = 0;
            for (int i = 0; i < g_largeItemCount; i++) {
                if (g_largeItems[i].selected) { selCount++; selBytes += g_largeItems[i].size; }
            }
            drawCleanAllConfirmation(font, selCount, selBytes);
        } else if (showLargeActions) {
            drawLargeFilesScreen(font, largeScanning, largeScrollOffset, largeSelectedItem);
            drawLargeActionsModal(font, largeActionIdx);
        } else if (showLargeFiles) {
            drawLargeFilesScreen(font, largeScanning, largeScrollOffset, largeSelectedItem);
        } else if (showTaiDeleteConfirm) {
            drawTaiAuditScreen(font, taiScanning || taiBusy, taiScrollOffset, taiSelectedItem);
            int selCount = 0;
            unsigned long long selBytes = 0;
            for (int i = 0; i < g_taiAudit.entryCount; i++) {
                if (g_taiAudit.entries[i].userSelected) { selCount++; selBytes += g_taiAudit.entries[i].size; }
            }
            drawCleanAllConfirmation(font, selCount, selBytes);
        } else if (showTaiActions) {
            drawTaiAuditScreen(font, taiScanning || taiBusy, taiScrollOffset, taiSelectedItem);
            drawTaiActionsModal(font, taiActionIdx);
        } else if (showTaiAudit) {
            drawTaiAuditScreen(font, taiScanning || taiBusy, taiScrollOffset, taiSelectedItem);
        } else if (showQuarantineEmptyConfirm) {
            drawQuarantineScreen(font, quarantineBusy, quarantineScroll, quarantineSelected);
            drawCleanAllConfirmation(font, g_quarantineCount, quarantineTotalBytes());
        } else if (showQuarantine) {
            drawQuarantineScreen(font, quarantineBusy, quarantineScroll, quarantineSelected);
        } else if (showSysDiag) {
            drawSysDiagScreen(font, sysDiagScanning);
        } else if (showHistory) {
            drawHistoryScreen(font, historyScroll, showSessionLog);
        } else if (showWhitelist) {
            drawWhitelistScreen(font, whitelistScroll, whitelistSelected);
        } else if (showUpdate) {
            drawUpdateScreen(font, updateBusy);
        } else if (showAbout) {
            drawAboutScreen(font);
        } else if (showToolsMenu) {
            drawToolsMenu(font, toolsMenuSelected, toolsMenuScroll);
        } else if (showPreview) {
            drawPreviewScreen(font, &preview, previewScanning);
        } else if (showMenu) {
            drawOptionsMenu(font, &menu);
        } else if (showProfileSelect) {
            drawProfileSelect(font, selectedProfile);
        } else {
            drawMainScreen(font, spaceValueText, spaceKnown, homeCursor);
        }

        drawToastOverlay(font);
        vita2d_end_drawing();
        vita2d_swap_buffers();
        gpuMemoryCleanup();

        if (cleaningInProgress || appCleaningInProgress || (showSmartClean && smartCleanPhase == 2) ||
            (showOrphanScan && orphanDeleting) || largeDeleting) {
            if (pad.buttons & SCE_CTRL_CIRCLE) {
                requestEmergencyStop();
            }
        } else if (showUpdate) {
            if (updateBusy) {
                if (pressed & SCE_CTRL_CIRCLE) {
                    requestEmergencyStop();
                }
            } else {
                if (pressed & SCE_CTRL_CROSS) {
                    if (g_updateState.installedDirect) {
                        stopBgWorker();
                        sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
                    } else if (g_updateState.updateAvailable && g_updateState.downloadUrl[0]) {
                        updateBusy = 1;
                        requestBgTask(BG_TASK_UPDATE_INSTALL);
                    } else {
                        updateBusy = 1;
                        requestBgTask(BG_TASK_UPDATE_CHECK);
                    }
                }
                if (pressed & SCE_CTRL_SQUARE) {
                    updateBusy = 1;
                    requestBgTask(BG_TASK_UPDATE_CHECK);
                }
                if (pressed & SCE_CTRL_CIRCLE) {
                    showUpdate = 0;
                    showToolsMenu = 1;
                }
            }
        } else if (resultKind != RESULT_NONE) {
            if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) {
                resultKind = RESULT_NONE;
            }
        } else if (showOrphanDeleteConfirm) {
            if (pressed & SCE_CTRL_CROSS) {
                showOrphanDeleteConfirm = 0;
                orphanDeleting = 1;
                resetDeletedFilesCount();
                resetScanProgress();
                requestBgTask(BG_TASK_ORPHAN_DELETE);
            } else if (pressed & SCE_CTRL_CIRCLE) {
                showOrphanDeleteConfirm = 0;
            }
        } else if (showOrphanActions && g_orphanItemCount > 0) {
            SafetyItem *it = &g_orphanItems[orphanSelectedItem];
            int isSave = (it->category == CAT_PROTECTED && isSavedataPathUI(it->path));
            int maxAct = isSave ? 5 : 3;
            if (navUp && orphanActionIdx > 0) orphanActionIdx--;
            if (navDown && orphanActionIdx < maxAct - 1) orphanActionIdx++;
            if (tapX >= 240 && tapX <= 720 && tapY >= 184 && tapY < 184 + maxAct * 42) {
                int tapped = (tapY - 184) / 42;
                if (tapped >= 0 && tapped < maxAct) {
                    orphanActionIdx = tapped;
                    pressed |= SCE_CTRL_CROSS;
                }
            } else if (tapY >= 0 && (tapX < 220 || tapX > 740 || tapY < 115 || tapY > 425)) {
                showOrphanActions = 0;
            }
            if (pressed & SCE_CTRL_CROSS) {
                showOrphanActions = 0;
                if (orphanActionIdx == 0) {
                    for (int i = 0; i < g_orphanItemCount; i++) {
                        if (g_orphanItems[i].category != CAT_PROTECTED) {
                            g_orphanItems[i].user_selected = 1;
                            safetyRecompute(&g_orphanItems[i]);
                        }
                    }
                    showNotification("Orphan Scanner", "Safe orphan items selected");
                } else if (isSave && (orphanActionIdx == 1 || orphanActionIdx == 2)) {
                    safe_strncpy(g_bgTargetTitleId, it->titleId, sizeof(g_bgTargetTitleId));
                    safe_strncpy(g_bgTargetPath, it->path, sizeof(g_bgTargetPath));
                    orphanBackupBusy = 1;
                    resetDeletedFilesCount();
                    requestBgTask(orphanActionIdx == 2 ? BG_TASK_BACKUP_DELETE_SAVE : BG_TASK_BACKUP_SAVE);
                } else if ((isSave && orphanActionIdx == 3) || (!isSave && orphanActionIdx == 1)) {
                    orphanBackupBusy = 1;
                    requestBgTask(BG_TASK_BACKUP_ALL_SAVES);
                } else {
                    if (whitelistAdd(it->titleId[0] ? it->titleId : it->path)) {
                        showNotification("Whitelist", "Added to whitelist");
                    }
                }
            } else if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE)) {
                showOrphanActions = 0;
            }
        } else if (showOrphanScan) {
            if (orphanScanPhase == 1) {
                if (navUp && orphanSelectedItem > 0) {
                    orphanSelectedItem--;
                    adjustScroll(orphanSelectedItem, &orphanScrollOffset, 13);
                }
                if (navDown && orphanSelectedItem < g_orphanItemCount - 1) {
                    orphanSelectedItem++;
                    adjustScroll(orphanSelectedItem, &orphanScrollOffset, 13);
                }
                if (pressed & SCE_CTRL_LTRIGGER) pageMove(&orphanSelectedItem, &orphanScrollOffset, g_orphanItemCount, 13, -13);
                if (pressed & SCE_CTRL_RTRIGGER) pageMove(&orphanSelectedItem, &orphanScrollOffset, g_orphanItemCount, 13, 13);
                if (tapY >= 132 && tapY < 483 && g_orphanItemCount > 0) {
                    int tapped = orphanScrollOffset + (tapY - 132) / 27;
                    if (tapped >= 0 && tapped < g_orphanItemCount) {
                        if (tapped == orphanSelectedItem && g_orphanItems[tapped].category != CAT_PROTECTED) {
                            g_orphanItems[tapped].user_selected = !g_orphanItems[tapped].user_selected;
                            safetyRecompute(&g_orphanItems[tapped]);
                        }
                        orphanSelectedItem = tapped;
                    }
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (g_orphanItemCount > 0) {
                        SafetyItem *item = &g_orphanItems[orphanSelectedItem];
                        if (item->category != CAT_PROTECTED) {
                            item->user_selected = !item->user_selected;
                            safetyRecompute(item);
                        } else {
                            showOrphanActions = 1;
                            orphanActionIdx = 0;
                        }
                    }
                }
                if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_SELECT)) {
                    if (g_orphanItemCount > 0) {
                        showOrphanActions = 1;
                        orphanActionIdx = 0;
                    }
                }
                if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_START)) {
                    int anySel = 0;
                    for (int i = 0; i < g_orphanItemCount; i++) {
                        if (g_orphanItems[i].user_selected) anySel = 1;
                    }
                    if (anySel) showOrphanDeleteConfirm = 1;
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showOrphanScan = 0;
                showToolsMenu = 0;
            }
        } else if (showSmartClean) {
            if (smartCleanPhase == 1) {
                if (navUp && smartGroupCursor > 0) smartGroupCursor--;
                if (navDown && smartGroupCursor < 4) smartGroupCursor++;
                if (tapY >= 114 && tapY < 258 && tapX >= 76 && tapX <= 884) {
                    int idx = (tapY - 114) / 35;
                    if (idx >= 0 && idx < 4) {
                        smartGroupCursor = idx;
                        const ItemGroup groups[4] = {GRP_TEMPORARY, GRP_CACHE, GRP_CRASH, GRP_ORPHANED};
                        g_smartCleanPlan.enabled[groups[idx]] = !g_smartCleanPlan.enabled[groups[idx]];
                    }
                } else if (tapY >= 404 && tapY <= 456 && tapX >= 310 && tapX <= 650) {
                    smartGroupCursor = 4;
                    pressed |= SCE_CTRL_TRIANGLE;
                }
                if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_SQUARE)) {
                    if (smartGroupCursor < 4) {
                        const ItemGroup groups[4] = {GRP_TEMPORARY, GRP_CACHE, GRP_CRASH, GRP_ORPHANED};
                        ItemGroup grp = groups[smartGroupCursor];
                        g_smartCleanPlan.enabled[grp] = !g_smartCleanPlan.enabled[grp];
                    } else if (pressed & SCE_CTRL_CROSS) {
                        pressed |= SCE_CTRL_TRIANGLE;
                    }
                }
                if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_START)) {
                    smartCleanPhase = 2;
                    resetDeletedFilesCount();
                    resetQuarantinedFilesCount();
                    resetScanProgress();
                    requestBgTask(BG_TASK_SMART_CLEAN);
                } else if (pressed & SCE_CTRL_CIRCLE) {
                    showSmartClean = 0;
                    showToolsMenu = 0;
                }
            } else if (smartCleanPhase == 3) {
                if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) {
                    showSmartClean = 0;
                    showToolsMenu = 0;
                    spaceKnown = 0;
                    strcpy(spaceValueText, TR(TXT_SCANNING));
                    startSizeCalc();
                }
            }
        } else if (showAnalyzerDeleteConfirm) {
            if (pressed & SCE_CTRL_CROSS) {
                showAnalyzerDeleteConfirm = 0;
                if (analyzerSelected >= 0 && analyzerSelected < g_analyzerDirEntryCount) {
                    if (analyzerDeleteEntry(g_analyzerDirEntries[analyzerSelected].fullPath)) {
                        showNotification("Storage Analyzer", isDryRunEnabled() ? "Dry-Run simulated" : "Item processed");
                        safe_strncpy(g_bgTargetPath, g_analyzerBrowsePath, sizeof(g_bgTargetPath));
                        analyzerScanning = 1;
                        requestBgTask(BG_TASK_ANALYZE_DIR);
                    } else {
                        showNotificationKind("Protected", "Cannot remove protected item", 3);
                    }
                }
            } else if (pressed & SCE_CTRL_CIRCLE) {
                showAnalyzerDeleteConfirm = 0;
            }
        } else if (showAnalyzerActions) {
            if (navUp && analyzerActionIdx > 0) analyzerActionIdx--;
            if (navDown && analyzerActionIdx < 3) analyzerActionIdx++;
            if (tapX >= 260 && tapX <= 700 && tapY >= 206 && tapY < 382) {
                int tapped = (tapY - 206) / 44;
                if (tapped >= 0 && tapped < 4) {
                    analyzerActionIdx = tapped;
                    pressed |= SCE_CTRL_CROSS;
                }
            } else if (tapY >= 0 && (tapX < 240 || tapX > 720 || tapY < 140 || tapY > 400)) {
                showAnalyzerActions = 0;
            }
            if (pressed & SCE_CTRL_CROSS) {
                showAnalyzerActions = 0;
                if (analyzerActionIdx == 0) {
                    if (g_analyzerDirEntryCount > 0 && analyzerSelected < g_analyzerDirEntryCount) {
                        if (g_analyzerDirEntries[analyzerSelected].deletable) {
                            showAnalyzerDeleteConfirm = 1;
                        } else {
                            showNotificationKind("Protected", "System/Whitelisted directory is locked", 2);
                        }
                    }
                } else if (analyzerActionIdx == 1) {
                    if (g_analyzerDirEntryCount > 0 && analyzerSelected < g_analyzerDirEntryCount) {
                        if (whitelistAdd(g_analyzerDirEntries[analyzerSelected].fullPath)) {
                            g_analyzerDirEntries[analyzerSelected].deletable = 0;
                            showNotification("Whitelist", g_analyzerDirEntries[analyzerSelected].name);
                        }
                    }
                } else if (analyzerActionIdx == 2) {
                    if (g_analyzerVolumeCount > 0) {
                        g_analyzerPathDepth = 0;
                        g_analyzerActiveVolume = (g_analyzerActiveVolume + 1) % g_analyzerVolumeCount;
                        analyzerScanning = 1;
                        requestBgTask(BG_TASK_ANALYZE_VOLUME);
                    }
                } else if (analyzerActionIdx == 3) {
                    if (g_analyzerPathDepth > 0) {
                        safe_strncpy(g_bgTargetPath, g_analyzerBrowsePath, sizeof(g_bgTargetPath));
                        analyzerScanning = 1;
                        requestBgTask(BG_TASK_ANALYZE_DIR);
                    } else if (g_analyzerVolumeCount > 0) {
                        analyzerScanning = 1;
                        requestBgTask(BG_TASK_ANALYZE_VOLUME_FORCE);
                    }
                }
            } else if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE)) {
                showAnalyzerActions = 0;
            }
        } else if (showAnalyzer) {
            if (!analyzerScanning) {
                if (navUp && analyzerSelected > 0) {
                    analyzerSelected--;
                    adjustScroll(analyzerSelected, &analyzerScroll, 8);
                }
                if (navDown && analyzerSelected < g_analyzerDirEntryCount - 1) {
                    analyzerSelected++;
                    adjustScroll(analyzerSelected, &analyzerScroll, 8);
                }
                if (tapY >= 236 && tapY < 468 && tapX >= 392 && tapX <= 904 && g_analyzerDirEntryCount > 0) {
                    int tapped = analyzerScroll + (tapY - 236) / 29;
                    if (tapped >= 0 && tapped < g_analyzerDirEntryCount) {
                        if (tapped == analyzerSelected) pressed |= SCE_CTRL_CROSS;
                        else analyzerSelected = tapped;
                    }
                }
                if (g_analyzerPathDepth == 0) {
                    if (pressed & SCE_CTRL_LTRIGGER) {
                        if (g_analyzerVolumeCount > 0) {
                            g_analyzerActiveVolume = (g_analyzerActiveVolume - 1 + g_analyzerVolumeCount) % g_analyzerVolumeCount;
                            analyzerScanning = 1;
                            requestBgTask(BG_TASK_ANALYZE_VOLUME);
                        }
                    }
                    if (pressed & SCE_CTRL_RTRIGGER) {
                        if (g_analyzerVolumeCount > 0) {
                            g_analyzerActiveVolume = (g_analyzerActiveVolume + 1) % g_analyzerVolumeCount;
                            analyzerScanning = 1;
                            requestBgTask(BG_TASK_ANALYZE_VOLUME);
                        }
                    }
                } else {
                    if (pressed & SCE_CTRL_LTRIGGER) pageMove(&analyzerSelected, &analyzerScroll, g_analyzerDirEntryCount, 8, -8);
                    if (pressed & SCE_CTRL_RTRIGGER) pageMove(&analyzerSelected, &analyzerScroll, g_analyzerDirEntryCount, 8, 8);
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (g_analyzerDirEntryCount > 0 && analyzerSelected < g_analyzerDirEntryCount) {
                        if (g_analyzerDirEntries[analyzerSelected].isDir && g_analyzerPathDepth + 1 < ANALYZER_MAX_DEPTH) {
                            safe_strncpy(analyzerPathStack[g_analyzerPathDepth], g_analyzerBrowsePath, MAX_PATH_LENGTH);
                            g_analyzerPathDepth++;
                            safe_strncpy(g_bgTargetPath, g_analyzerDirEntries[analyzerSelected].fullPath, sizeof(g_bgTargetPath));
                            analyzerScanning = 1;
                            requestBgTask(BG_TASK_ANALYZE_DIR);
                        } else if (!g_analyzerDirEntries[analyzerSelected].isDir) {
                            showAnalyzerActions = 1;
                            analyzerActionIdx = 0;
                        }
                    }
                }
                if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_SELECT)) {
                    showAnalyzerActions = 1;
                    analyzerActionIdx = 0;
                }
                if (pressed & SCE_CTRL_TRIANGLE) {
                    if (g_analyzerDirEntryCount > 0 && analyzerSelected < g_analyzerDirEntryCount) {
                        if (g_analyzerDirEntries[analyzerSelected].deletable) {
                            showAnalyzerDeleteConfirm = 1;
                        } else {
                            showNotificationKind("Protected", "System/Whitelisted directory is locked", 2);
                        }
                    }
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                if (g_analyzerPathDepth > 0 && !analyzerScanning) {
                    g_analyzerPathDepth--;
                    safe_strncpy(g_bgTargetPath, analyzerPathStack[g_analyzerPathDepth], sizeof(g_bgTargetPath));
                    analyzerScanning = 1;
                    requestBgTask(BG_TASK_ANALYZE_DIR);
                } else {
                    showAnalyzer = 0;
                    showToolsMenu = 0;
                }
            }
        } else if (showLargeDeleteConfirm) {
            if (pressed & SCE_CTRL_CROSS) {
                showLargeDeleteConfirm = 0;
                largeDeleting = 1;
                resetDeletedFilesCount();
                resetQuarantinedFilesCount();
                resetScanProgress();
                requestBgTask(BG_TASK_LARGE_DELETE);
            } else if (pressed & SCE_CTRL_CIRCLE) {
                showLargeDeleteConfirm = 0;
            }
        } else if (showLargeActions) {
            if (navUp && largeActionIdx > 0) largeActionIdx--;
            if (navDown && largeActionIdx < 3) largeActionIdx++;
            if (tapX >= 260 && tapX <= 700 && tapY >= 206 && tapY < 382) {
                int tapped = (tapY - 206) / 44;
                if (tapped >= 0 && tapped < 4) {
                    largeActionIdx = tapped;
                    pressed |= SCE_CTRL_CROSS;
                }
            } else if (tapY >= 0 && (tapX < 240 || tapX > 720 || tapY < 140 || tapY > 400)) {
                showLargeActions = 0;
            }
            if (pressed & SCE_CTRL_CROSS) {
                showLargeActions = 0;
                if (largeActionIdx == 0) {
                    if (g_largeMinSizeMB == 10) g_largeMinSizeMB = 50;
                    else if (g_largeMinSizeMB == 50) g_largeMinSizeMB = 100;
                    else if (g_largeMinSizeMB == 100) g_largeMinSizeMB = 250;
                    else g_largeMinSizeMB = 10;
                    g_bgLargeMinMB = g_largeMinSizeMB;
                    largeScanning = 1;
                    requestBgTask(BG_TASK_LARGE_SCAN);
                } else if (largeActionIdx == 1) {
                    g_largeFilterMode = (LargeFilterMode)(((int)g_largeFilterMode + 1) % 3);
                    largeScanning = 1;
                    requestBgTask(BG_TASK_LARGE_SCAN);
                } else if (largeActionIdx == 2) {
                    largeFilesSelectAllPackages();
                    showNotification("Large File Finder", "All VPK/PKG selected");
                } else if (largeActionIdx == 3) {
                    if (g_largeItemCount > 0 && whitelistAdd(g_largeItems[largeSelectedItem].path)) {
                        showNotification("Whitelist", "File excluded permanently");
                        largeScanning = 1;
                        requestBgTask(BG_TASK_LARGE_SCAN);
                    }
                }
            } else if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE)) {
                showLargeActions = 0;
            }
        } else if (showLargeFiles) {
            if (!largeScanning) {
                if (navUp && largeSelectedItem > 0) {
                    largeSelectedItem--;
                    adjustScroll(largeSelectedItem, &largeScrollOffset, 13);
                }
                if (navDown && largeSelectedItem < g_largeItemCount - 1) {
                    largeSelectedItem++;
                    adjustScroll(largeSelectedItem, &largeScrollOffset, 13);
                }
                if (pressed & SCE_CTRL_LTRIGGER) pageMove(&largeSelectedItem, &largeScrollOffset, g_largeItemCount, 13, -13);
                if (pressed & SCE_CTRL_RTRIGGER) pageMove(&largeSelectedItem, &largeScrollOffset, g_largeItemCount, 13, 13);
                if (tapY >= 136 && tapY < 487 && g_largeItemCount > 0) {
                    int tapped = largeScrollOffset + (tapY - 136) / 27;
                    if (tapped >= 0 && tapped < g_largeItemCount) {
                        if (tapped == largeSelectedItem) g_largeItems[tapped].selected = !g_largeItems[tapped].selected;
                        largeSelectedItem = tapped;
                    }
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (g_largeItemCount > 0) g_largeItems[largeSelectedItem].selected = !g_largeItems[largeSelectedItem].selected;
                }
                if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_SELECT)) {
                    showLargeActions = 1;
                    largeActionIdx = 0;
                }
                if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_START)) {
                    int anySel = 0;
                    for (int i = 0; i < g_largeItemCount; i++) {
                        if (g_largeItems[i].selected) anySel = 1;
                    }
                    if (anySel) showLargeDeleteConfirm = 1;
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showLargeFiles = 0;
                showToolsMenu = 0;
            }
        } else if (showTaiDeleteConfirm) {
            if (pressed & SCE_CTRL_CROSS) {
                showTaiDeleteConfirm = 0;
                int del = taiDeleteUnusedSelected();
                if (del > 0) {
                    showNotification("TaiHEN Auditor", isDryRunEnabled() ? "Dry-Run simulated" : "Unused plugins/backups deleted");
                }
                taiSelectedItem = 0;
                taiScrollOffset = 0;
            } else if (pressed & SCE_CTRL_CIRCLE) {
                showTaiDeleteConfirm = 0;
            }
        } else if (showTaiActions) {
            if (navUp && taiActionIdx > 0) taiActionIdx--;
            if (navDown && taiActionIdx < 2) taiActionIdx++;
            if (tapX >= 260 && tapX <= 700 && tapY >= 222 && tapY < 354) {
                int tapped = (tapY - 222) / 44;
                if (tapped >= 0 && tapped < 3) {
                    taiActionIdx = tapped;
                    pressed |= SCE_CTRL_CROSS;
                }
            } else if (tapY >= 0 && (tapX < 240 || tapX > 720 || tapY < 155 || tapY > 380)) {
                showTaiActions = 0;
            }
            if (pressed & SCE_CTRL_CROSS) {
                showTaiActions = 0;
                if (taiActionIdx == 0) {
                    taiBusy = 1;
                    requestBgTask(BG_TASK_TAI_FIX_BROKEN);
                } else if (taiActionIdx == 1) {
                    char bPath[128];
                    if (taiBackupConfig(bPath, sizeof(bPath))) {
                        showNotification("Config Backup", bPath);
                        taiScanning = 1;
                        requestBgTask(BG_TASK_TAI_AUDIT);
                    } else {
                        showNotificationKind("Backup Error", "No config.txt found", 3);
                    }
                } else if (taiActionIdx == 2) {
                    taiScanning = 1;
                    requestBgTask(BG_TASK_TAI_AUDIT);
                }
            } else if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE)) {
                showTaiActions = 0;
            }
        } else if (showTaiAudit) {
            if (!taiScanning && !taiBusy) {
                if (navUp && taiSelectedItem > 0) {
                    taiSelectedItem--;
                    adjustScroll(taiSelectedItem, &taiScrollOffset, 10);
                }
                if (navDown && taiSelectedItem < g_taiAudit.entryCount - 1) {
                    taiSelectedItem++;
                    adjustScroll(taiSelectedItem, &taiScrollOffset, 10);
                }
                if (pressed & SCE_CTRL_LTRIGGER) pageMove(&taiSelectedItem, &taiScrollOffset, g_taiAudit.entryCount, 10, -10);
                if (pressed & SCE_CTRL_RTRIGGER) pageMove(&taiSelectedItem, &taiScrollOffset, g_taiAudit.entryCount, 10, 10);
                if (tapY >= 178 && tapY < 478 && g_taiAudit.entryCount > 0) {
                    int tapped = taiScrollOffset + (tapY - 178) / 30;
                    if (tapped >= 0 && tapped < g_taiAudit.entryCount) {
                        if (tapped == taiSelectedItem) {
                            TaiAuditEntry *e = &g_taiAudit.entries[tapped];
                            if ((e->status == TAI_UNUSED || e->status == TAI_BACKUP) && !e->isCritical) {
                                e->userSelected = !e->userSelected;
                            }
                        }
                        taiSelectedItem = tapped;
                    }
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (g_taiAudit.entryCount > 0) {
                        TaiAuditEntry *e = &g_taiAudit.entries[taiSelectedItem];
                        if ((e->status == TAI_UNUSED || e->status == TAI_BACKUP) && !e->isCritical) {
                            e->userSelected = !e->userSelected;
                        } else if (e->isCritical) {
                            showNotificationKind("Critical Plugin", "Core system/storage plugin is protected", 2);
                        }
                    }
                }
                if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_SELECT)) {
                    showTaiActions = 1;
                    taiActionIdx = 0;
                }
                if (pressed & SCE_CTRL_TRIANGLE) {
                    int anySel = 0;
                    for (int i = 0; i < g_taiAudit.entryCount; i++) {
                        if (g_taiAudit.entries[i].userSelected) anySel = 1;
                    }
                    if (anySel) showTaiDeleteConfirm = 1;
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showTaiAudit = 0;
                showToolsMenu = 0;
            }
        } else if (showQuarantineEmptyConfirm) {
            if (pressed & SCE_CTRL_CROSS) {
                showQuarantineEmptyConfirm = 0;
                quarantineBusy = 1;
                requestBgTask(BG_TASK_QUARANTINE_EMPTY);
            } else if (pressed & SCE_CTRL_CIRCLE) {
                showQuarantineEmptyConfirm = 0;
            }
        } else if (showQuarantine) {
            if (!quarantineBusy) {
                if (navUp && quarantineSelected > 0) {
                    quarantineSelected--;
                    adjustScroll(quarantineSelected, &quarantineScroll, 13);
                }
                if (navDown && quarantineSelected < g_quarantineCount - 1) {
                    quarantineSelected++;
                    adjustScroll(quarantineSelected, &quarantineScroll, 13);
                }
                if (pressed & SCE_CTRL_LTRIGGER) pageMove(&quarantineSelected, &quarantineScroll, g_quarantineCount, 13, -13);
                if (pressed & SCE_CTRL_RTRIGGER) pageMove(&quarantineSelected, &quarantineScroll, g_quarantineCount, 13, 13);
                if (tapY >= 136 && tapY < 487 && g_quarantineCount > 0) {
                    int tapped = quarantineScroll + (tapY - 136) / 27;
                    if (tapped >= 0 && tapped < g_quarantineCount) quarantineSelected = tapped;
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (g_quarantineCount > 0) {
                        g_bgTargetIndex = quarantineSelected;
                        quarantineBusy = 1;
                        requestBgTask(BG_TASK_QUARANTINE_RESTORE);
                    }
                }
                if (pressed & SCE_CTRL_TRIANGLE) {
                    if (g_quarantineCount > 0) {
                        g_bgTargetIndex = quarantineSelected;
                        quarantineBusy = 1;
                        requestBgTask(BG_TASK_QUARANTINE_DELETE);
                    }
                }
                if (pressed & SCE_CTRL_SQUARE) {
                    if (g_quarantineCount > 0) showQuarantineEmptyConfirm = 1;
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showQuarantine = 0;
                showToolsMenu = 0;
            }
        } else if (showSysDiag) {
            if (!sysDiagScanning) {
                if (pressed & SCE_CTRL_SQUARE) {
                    sysDiagScanning = 1;
                    requestBgTask(BG_TASK_SYSDIAG);
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showSysDiag = 0;
                showToolsMenu = 0;
            }
        } else if (showHistory) {
            int cnt = showSessionLog ? s_sessionLogCount : historyGetCount();
            int pageSz = 13;
            if (navUp && historyScroll > 0) historyScroll--;
            if (navDown && historyScroll + pageSz < cnt) historyScroll++;
            if (pressed & SCE_CTRL_LTRIGGER) {
                historyScroll -= pageSz;
                if (historyScroll < 0) historyScroll = 0;
            }
            if (pressed & SCE_CTRL_RTRIGGER) {
                historyScroll += pageSz;
                if (historyScroll + pageSz > cnt) historyScroll = cnt > pageSz ? cnt - pageSz : 0;
            }
            if (pressed & SCE_CTRL_TRIANGLE) {
                showSessionLog = !showSessionLog;
                historyScroll = 0;
                if (showSessionLog) {
                    s_sessionLogCount = sessionLogReadLines(s_sessionLogLines, SESSION_LOG_MAX_LINES);
                }
            }
            if (pressed & SCE_CTRL_SQUARE && !showSessionLog) {
                historyClear();
                historyScroll = 0;
                showNotification("History", "Cleanup log cleared");
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showHistory = 0;
                showSessionLog = 0;
                showToolsMenu = 0;
            }
        } else if (showWhitelist) {
            int cnt = whitelistGetCount();
            if (navUp && whitelistSelected > 0) {
                whitelistSelected--;
                adjustScroll(whitelistSelected, &whitelistScroll, 13);
            }
            if (navDown && whitelistSelected < cnt - 1) {
                whitelistSelected++;
                adjustScroll(whitelistSelected, &whitelistScroll, 13);
            }
            if (pressed & SCE_CTRL_LTRIGGER) pageMove(&whitelistSelected, &whitelistScroll, cnt, 13, -13);
            if (pressed & SCE_CTRL_RTRIGGER) pageMove(&whitelistSelected, &whitelistScroll, cnt, 13, 13);
            if (tapY >= 114 && tapY < 478 && cnt > 0) {
                int tapped = whitelistScroll + (tapY - 114) / 28;
                if (tapped >= 0 && tapped < cnt) whitelistSelected = tapped;
            }
            if (pressed & SCE_CTRL_CROSS) {
                if (cnt > 0 && whitelistRemove(whitelistSelected)) {
                    cnt = whitelistGetCount();
                    if (whitelistSelected >= cnt && cnt > 0) whitelistSelected = cnt - 1;
                    showNotification("Whitelist", "Entry removed");
                }
            }
            if (pressed & SCE_CTRL_SQUARE) {
                char entryBuf[128] = "";
                if (openImeKeyboard(font, "Add Path or Title ID", "ux0:data/", entryBuf, sizeof(entryBuf))) {
                    if (whitelistAdd(entryBuf)) showNotification("Whitelist", entryBuf);
                }
            }
            if (pressed & SCE_CTRL_TRIANGLE) {
                whitelistClear();
                whitelistSelected = 0;
                whitelistScroll = 0;
                showNotification("Whitelist", "Whitelist cleared");
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showWhitelist = 0;
                showToolsMenu = 0;
            }
        } else if (showAbout) {
            if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS)) {
                showAbout = 0;
                showToolsMenu = 0;
            }
        } else if (showToolsMenu) {
            if (navUp) {
                toolsMenuSelected = (toolsMenuSelected - 1 + TOOLS_MENU_COUNT) % TOOLS_MENU_COUNT;
                adjustScroll(toolsMenuSelected, &toolsMenuScroll, 5);
            }
            if (navDown) {
                toolsMenuSelected = (toolsMenuSelected + 1) % TOOLS_MENU_COUNT;
                adjustScroll(toolsMenuSelected, &toolsMenuScroll, 5);
            }
            if (pressed & SCE_CTRL_LTRIGGER) pageMove(&toolsMenuSelected, &toolsMenuScroll, TOOLS_MENU_COUNT, 5, -5);
            if (pressed & SCE_CTRL_RTRIGGER) pageMove(&toolsMenuSelected, &toolsMenuScroll, TOOLS_MENU_COUNT, 5, 5);
            if (tapY >= 108 && tapY < 488 && tapX >= 104 && tapX <= 856) {
                int idx = toolsMenuScroll + (tapY - 108) / 76;
                if (idx >= 0 && idx < TOOLS_MENU_COUNT) {
                    if (idx == toolsMenuSelected) pressed |= SCE_CTRL_CROSS;
                    else toolsMenuSelected = idx;
                }
            }
            if (pressed & SCE_CTRL_CROSS) {
                showToolsMenu = 0;
                if (toolsMenuSelected == 0) {
                    showAnalyzer = 1;
                    g_analyzerPathDepth = 0;
                    if (g_analyzerVolumeCount > 0 && g_analyzerActiveVolume >= 0 &&
                        g_analyzerVolumes[g_analyzerActiveVolume].scanned && g_analyzerDirEntryCount > 0) {
                        analyzerScanning = 0;
                    } else {
                        g_analyzerActiveVolume = 0;
                        analyzerScanning = 1;
                        requestBgTask(BG_TASK_ANALYZE_VOLUME);
                    }
                } else if (toolsMenuSelected == 1) {
                    showSmartClean = 1;
                    smartCleanPhase = 0;
                    requestBgTask(BG_TASK_SMART_SCAN);
                } else if (toolsMenuSelected == 2) {
                    showOrphanScan = 1;
                    orphanScanPhase = 0;
                    orphanSelectedItem = 0;
                    orphanScrollOffset = 0;
                    requestBgTask(BG_TASK_ORPHAN_SCAN);
                } else if (toolsMenuSelected == 3) {
                    showLargeFiles = 1;
                    largeScanning = 1;
                    g_bgLargeMinMB = g_largeMinSizeMB;
                    requestBgTask(BG_TASK_LARGE_SCAN);
                } else if (toolsMenuSelected == 4) {
                    showTaiAudit = 1;
                    taiScanning = 1;
                    requestBgTask(BG_TASK_TAI_AUDIT);
                } else if (toolsMenuSelected == 5) {
                    showQuarantine = 1;
                    quarantineBusy = 1;
                    quarantineSelected = 0;
                    quarantineScroll = 0;
                    requestBgTask(BG_TASK_QUARANTINE_LIST);
                } else if (toolsMenuSelected == 6) {
                    showSysDiag = 1;
                    sysDiagScanning = 1;
                    requestBgTask(BG_TASK_SYSDIAG);
                } else if (toolsMenuSelected == 7) {
                    showHistory = 1;
                    showSessionLog = 0;
                    historyScroll = 0;
                } else if (toolsMenuSelected == 8) {
                    showWhitelist = 1;
                    whitelistSelected = 0;
                    whitelistScroll = 0;
                } else if (toolsMenuSelected == 9) {
                    showUpdate = 1;
                    updateBusy = 1;
                    requestBgTask(BG_TASK_UPDATE_CHECK);
                } else if (toolsMenuSelected == 10) {
                    showAbout = 1;
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showToolsMenu = 0;
            }
        } else if (showProfileSelect) {
            if (navUp) {
                int p = (int)selectedProfile - 1;
                if (p < 0) p = 5;
                selectedProfile = (CleaningProfile)p;
            }
            if (navDown) {
                int p = (int)selectedProfile + 1;
                if (p > 5) p = 0;
                selectedProfile = (CleaningProfile)p;
            }
            if (tapY >= 110 && tapY < 482 && tapX >= 110 && tapX <= 850) {
                int p = (tapY - 110) / 62;
                if (p >= 0 && p < 6) {
                    if (p == (int)selectedProfile) pressed |= SCE_CTRL_CROSS;
                    else selectedProfile = (CleaningProfile)p;
                }
            }
            if (pressed & SCE_CTRL_CROSS) {
                showProfileSelect = 0;
                if (selectedProfile == PROFILE_QUICK || selectedProfile == PROFILE_COMPLETE) {
                    safe_strncpy(g_bgActiveModeLabel, selectedProfile == PROFILE_QUICK ? "Quick Clean" : "Complete Clean", sizeof(g_bgActiveModeLabel));
                    initMenuOptions(&menu, selectedProfile);
                    showPreview = 1;
                    startPreviewScan(&preview);
                    previewScanning = 1;
                } else if (selectedProfile == PROFILE_SELECTIVE) {
                    safe_strncpy(g_bgActiveModeLabel, "Selective Clean", sizeof(g_bgActiveModeLabel));
                    initMenuOptions(&menu, selectedProfile);
                    showMenu = 1;
                } else if (selectedProfile == PROFILE_SMART) {
                    showSmartClean = 1;
                    smartCleanPhase = 0;
                    requestBgTask(BG_TASK_SMART_SCAN);
                } else if (selectedProfile == PROFILE_ORPHAN) {
                    showOrphanScan = 1;
                    orphanScanPhase = 0;
                    orphanSelectedItem = 0;
                    orphanScrollOffset = 0;
                    requestBgTask(BG_TASK_ORPHAN_SCAN);
                } else if (selectedProfile == PROFILE_ANALYZER) {
                    showAnalyzer = 1;
                    g_analyzerPathDepth = 0;
                    if (g_analyzerVolumeCount > 0 && g_analyzerActiveVolume >= 0 &&
                        g_analyzerVolumes[g_analyzerActiveVolume].scanned && g_analyzerDirEntryCount > 0) {
                        analyzerScanning = 0;
                    } else {
                        g_analyzerActiveVolume = 0;
                        analyzerScanning = 1;
                        requestBgTask(BG_TASK_ANALYZE_VOLUME);
                    }
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showProfileSelect = 0;
            }
        } else if (showCleanAllConfirmation) {
            if (pressed & SCE_CTRL_CROSS) {
                if (preview.fileList && preview.fileList->count > 0) {
                    showCleanAllConfirmation = 0;
                    showPreview = 0;
                    cleaningInProgress = 1;

                    waitBgIdle();
                    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
                    resetScanProgress();
                    g_progressCallback = NULL;
                    startOperation();

                    if (cleanSubsetTarget == 1) {
                        g_bgPreviewList = preview.fileList;
                        g_bgCleanSubsetMode = 1;
                        requestBgTask(BG_TASK_CLEAN_PREVIEW_SUBSET);
                    } else if (cleanSubsetTarget == 2) {
                        g_bgPreviewList = preview.fileList;
                        g_bgCleanSubsetMode = 2;
                        safe_strncpy(g_bgFileFilter, preview.fileFilter, MAX_FILE_FILTER_LENGTH);
                        safe_strncpy(g_bgSearchQuery, preview.searchQuery, sizeof(g_bgSearchQuery));
                        requestBgTask(BG_TASK_CLEAN_PREVIEW_SUBSET);
                    } else {
                        requestBgTask(BG_TASK_CLEAN);
                    }
                }
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showCleanAllConfirmation = 0;
            }
        } else if (showDeleteConfirmation) {
            if (pressed & SCE_CTRL_CROSS) {
                if (preview.fileList && preview.selectedRow >= 0 && preview.selectedRow < preview.visibleCount) {
                    int idx = preview.visibleIndices[preview.selectedRow];
                    if (deleteSingleFileFromList(preview.fileList, idx)) {
                        rebuildPreviewView(&preview);
                        showNotification("Preview", isDryRunEnabled() ? "Dry-Run simulated" : "File processed");
                    }
                }
                showDeleteConfirmation = 0;
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showDeleteConfirmation = 0;
            }
        } else if (showPreviewActions) {
            if (navUp && previewActionIdx > 0) previewActionIdx--;
            if (navDown && previewActionIdx < 7) previewActionIdx++;
            if (tapX >= 250 && tapX <= 710 && tapY >= 144 && tapY < 432) {
                int tapped = (tapY - 144) / 36;
                if (tapped >= 0 && tapped < 8) {
                    previewActionIdx = tapped;
                    pressed |= SCE_CTRL_CROSS;
                }
            } else if (tapY >= 0 && (tapX < 230 || tapX > 730 || tapY < 86 || tapY > 458)) {
                showPreviewActions = 0;
            }
            if (pressed & SCE_CTRL_CROSS) {
                showPreviewActions = 0;
                if (previewActionIdx == 0) {
                    preview.sortMode = (preview.sortMode == SORT_BY_NAME) ? SORT_BY_SIZE : SORT_BY_NAME;
                    if (preview.fileList) {
                        sortFileList(preview.fileList, preview.sortMode);
                        rebuildPreviewView(&preview);
                    }
                } else if (previewActionIdx == 1) {
                    const char* filters[] = {"", "tmp", "log", "cache", "dmp", "vpk", "pkg"};
                    int cur = 0;
                    for (int i = 0; i < 7; i++) {
                        if (strcmp(preview.fileFilter, filters[i]) == 0) { cur = i; break; }
                    }
                    cur = (cur + 1) % 7;
                    strcpy(preview.fileFilter, filters[cur]);
                    safe_strncpy(g_bgFileFilter, preview.fileFilter, MAX_FILE_FILTER_LENGTH);
                    rebuildPreviewView(&preview);
                } else if (previewActionIdx == 2) {
                    char q[64] = "";
                    safe_strncpy(q, preview.searchQuery, sizeof(q));
                    if (openImeKeyboard(font, "Search in Preview", q, q, sizeof(q))) {
                        safe_strncpy(preview.searchQuery, q, sizeof(preview.searchQuery));
                        safe_strncpy(g_bgSearchQuery, preview.searchQuery, sizeof(g_bgSearchQuery));
                        rebuildPreviewView(&preview);
                    }
                } else if (previewActionIdx == 3) {
                    preview.searchQuery[0] = '\0';
                    preview.fileFilter[0] = '\0';
                    g_bgSearchQuery[0] = '\0';
                    g_bgFileFilter[0] = '\0';
                    rebuildPreviewView(&preview);
                } else if (previewActionIdx == 4) {
                    for (int i = 0; i < preview.visibleCount; i++) {
                        preview.fileList->files[preview.visibleIndices[i]].selected = 1;
                    }
                } else if (previewActionIdx == 5) {
                    for (int i = 0; i < preview.visibleCount; i++) {
                        preview.fileList->files[preview.visibleIndices[i]].selected = 0;
                    }
                } else if (previewActionIdx == 6) {
                    if (preview.visibleCount > 0) showDeleteConfirmation = 1;
                } else if (previewActionIdx == 7) {
                    if (preview.visibleCount > 0) {
                        int idx = preview.visibleIndices[preview.selectedRow];
                        if (whitelistAdd(preview.fileList->files[idx].path)) {
                            showNotification("Whitelist", "Path excluded");
                            startPreviewScan(&preview);
                            previewScanning = 1;
                        }
                    }
                }
            } else if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE)) {
                showPreviewActions = 0;
            }
        } else if (showAppActions) {
            if (navUp && appActionIdx > 0) appActionIdx--;
            if (navDown && appActionIdx < 3) appActionIdx++;
            if (tapX >= 260 && tapX <= 700 && tapY >= 206 && tapY < 382) {
                int tapped = (tapY - 206) / 44;
                if (tapped >= 0 && tapped < 4) {
                    appActionIdx = tapped;
                    pressed |= SCE_CTRL_CROSS;
                }
            } else if (tapY >= 0 && (tapX < 240 || tapX > 720 || tapY < 140 || tapY > 400)) {
                showAppActions = 0;
            }
            if (pressed & SCE_CTRL_CROSS) {
                showAppActions = 0;
                if (appActionIdx == 0) {
                    appState.sortMode = (appState.sortMode == SORT_BY_SIZE) ? SORT_BY_NAME : SORT_BY_SIZE;
                    sortAppList(appState.appList, appState.sortMode);
                    rebuildAppView(&appState);
                } else if (appActionIdx == 1) {
                    char q[64] = "";
                    safe_strncpy(q, appState.searchQuery, sizeof(q));
                    if (openImeKeyboard(font, "Search Apps / Ports", q, q, sizeof(q))) {
                        safe_strncpy(appState.searchQuery, q, sizeof(appState.searchQuery));
                        rebuildAppView(&appState);
                    }
                } else if (appActionIdx == 2) {
                    appState.searchQuery[0] = '\0';
                    rebuildAppView(&appState);
                } else if (appActionIdx == 3) {
                    if (appState.appList && appState.visibleCount > 0) {
                        int idx = appState.visibleIndices[appState.selectedRow];
                        if (whitelistAdd(appState.appList->apps[idx].titleId)) {
                            showNotification("Whitelist", appState.appList->apps[idx].titleId);
                        }
                    }
                }
            } else if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE)) {
                showAppActions = 0;
            }
        } else if (appState.showAppList) {
            if (!appScanning) {
                if (navUp && appState.selectedRow > 0) {
                    appState.selectedRow--;
                    adjustScroll(appState.selectedRow, &appState.scrollOffset, 13);
                }
                if (navDown && appState.selectedRow < appState.visibleCount - 1) {
                    appState.selectedRow++;
                    adjustScroll(appState.selectedRow, &appState.scrollOffset, 13);
                }
                if (pressed & SCE_CTRL_LTRIGGER) pageMove(&appState.selectedRow, &appState.scrollOffset, appState.visibleCount, 13, -13);
                if (pressed & SCE_CTRL_RTRIGGER) pageMove(&appState.selectedRow, &appState.scrollOffset, appState.visibleCount, 13, 13);
                if (tapY >= 136 && tapY < 474 && appState.visibleCount > 0) {
                    int tapped = appState.scrollOffset + (tapY - 136) / 26;
                    if (tapped >= 0 && tapped < appState.visibleCount) {
                        if (tapped == appState.selectedRow) pressed |= SCE_CTRL_CROSS;
                        else appState.selectedRow = tapped;
                    }
                }
                if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_SELECT)) {
                    showAppActions = 1;
                    appActionIdx = 0;
                }
                if (pressed & SCE_CTRL_TRIANGLE) {
                    appState.sortMode = (appState.sortMode == SORT_BY_SIZE) ? SORT_BY_NAME : SORT_BY_SIZE;
                    sortAppList(appState.appList, appState.sortMode);
                    rebuildAppView(&appState);
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (appState.appList && appState.visibleCount > 0) {
                        int idx = appState.visibleIndices[appState.selectedRow];
                        appCleaningInProgress = 1;
                        waitBgIdle();
                        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
                        resetDeletedFilesCount();
                        resetQuarantinedFilesCount();
                        g_progressCallback = NULL;
                        startOperation();
                        safe_strncpy(g_bgCleanAppTitleId, appState.appList->apps[idx].titleId, sizeof(g_bgCleanAppTitleId));
                        requestBgTask(BG_TASK_CLEAN_APP);
                    }
                }
                if (pressed & SCE_CTRL_CIRCLE) {
                    appState.showAppList = 0;
                    if (appState.appList) {
                        freeAppList(appState.appList);
                        appState.appList = NULL;
                    }
                    appState.visibleCount = 0;
                    appState.searchQuery[0] = '\0';
                }
            }
        } else if (showPreview) {
            if (!previewScanning) {
                if (navUp && preview.selectedRow > 0) {
                    preview.selectedRow--;
                    adjustScroll(preview.selectedRow, &preview.scrollOffset, 13);
                }
                if (navDown && preview.selectedRow < preview.visibleCount - 1) {
                    preview.selectedRow++;
                    adjustScroll(preview.selectedRow, &preview.scrollOffset, 13);
                }
                if (pressed & SCE_CTRL_LTRIGGER) pageMove(&preview.selectedRow, &preview.scrollOffset, preview.visibleCount, 13, -13);
                if (pressed & SCE_CTRL_RTRIGGER) pageMove(&preview.selectedRow, &preview.scrollOffset, preview.visibleCount, 13, 13);
                if (tapY >= 134 && tapY < 472 && preview.visibleCount > 0) {
                    int tapped = preview.scrollOffset + (tapY - 134) / 26;
                    if (tapped >= 0 && tapped < preview.visibleCount) {
                        if (tapped == preview.selectedRow) {
                            int idx = preview.visibleIndices[tapped];
                            preview.fileList->files[idx].selected = !preview.fileList->files[idx].selected;
                        }
                        preview.selectedRow = tapped;
                    }
                }
                if (pressed & SCE_CTRL_CROSS) {
                    if (preview.visibleCount > 0) {
                        int idx = preview.visibleIndices[preview.selectedRow];
                        preview.fileList->files[idx].selected = !preview.fileList->files[idx].selected;
                    }
                }
                if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_SELECT)) {
                    showPreviewActions = 1;
                    previewActionIdx = 0;
                }
                if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_START)) {
                    if (preview.fileList && preview.fileList->count > 0) {
                        int selCount = countPreviewSelected(&preview);
                        if (selCount > 0) {
                            cleanSubsetTarget = 1;
                            showCleanAllConfirmation = 1;
                        } else if ((preview.fileFilter[0] != '\0' || preview.searchQuery[0] != '\0') && preview.visibleCount > 0) {
                            cleanSubsetTarget = 2;
                            showCleanAllConfirmation = 1;
                        } else if (preview.visibleCount > 0) {
                            cleanSubsetTarget = 0;
                            showCleanAllConfirmation = 1;
                        }
                    }
                }
                if (pressed & SCE_CTRL_CIRCLE) {
                    showPreview = 0;
                    if (preview.fileList) {
                        freeFileList(preview.fileList);
                        preview.fileList = NULL;
                    }
                    preview.visibleCount = 0;
                }
            }
        } else if (showMenu) {
            if (navUp && menu.selected > 0) {
                menu.selected--;
                adjustScroll(menu.selected, &menu.scrollOffset, 7);
            }
            if (navDown && menu.selected < menu.total_options - 1) {
                menu.selected++;
                adjustScroll(menu.selected, &menu.scrollOffset, 7);
            }
            if (pressed & SCE_CTRL_LTRIGGER) pageMove(&menu.selected, &menu.scrollOffset, menu.total_options, 7, -7);
            if (pressed & SCE_CTRL_RTRIGGER) pageMove(&menu.selected, &menu.scrollOffset, menu.total_options, 7, 7);
            if (tapY >= 120 && tapY < 386 && tapX >= 82 && tapX <= 862) {
                int tapped = menu.scrollOffset + (tapY - 120) / 38;
                if (tapped >= 0 && tapped < menu.total_options) {
                    if (tapped == menu.selected) pressed |= SCE_CTRL_CROSS;
                    else menu.selected = tapped;
                }
            }
            if (pressed & SCE_CTRL_CROSS) {
                if (menu.selected == 8) {
                    int targetState = !menu.enabled[0];
                    for (int i = 0; i <= 7; i++) {
                        menu.enabled[i] = targetState;
                    }
                    syncMenuToGlobals(&menu);
                    saveSettings();
                } else if (menu.selected == 14) {
                    setTheme((AppTheme)(((int)currentTheme + 1) % MAX_THEMES));
                    applyThemeColors(&g_theme);
                    saveSettings();
                } else if (menu.selected == 15) {
                    int nextLang = languageMode + 1;
                    if (nextLang >= MAX_LANGUAGES) nextLang = LANGUAGE_AUTO;
                    setLanguageMode(nextLang);
                    saveSettings();
                } else if (menu.selected >= 0 && menu.selected < TOTAL_CATEGORIES) {
                    menu.enabled[menu.selected] = !menu.enabled[menu.selected];
                    syncMenuToGlobals(&menu);
                    saveSettings();
                }
            }
            if (pressed & SCE_CTRL_SQUARE) {
                showPreview = 1;
                startPreviewScan(&preview);
                previewScanning = 1;
                showMenu = 0;
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                showMenu = 0;
            }
        } else {
            if (navLeft) homeCursor = (homeCursor + 5) % 6;
            if (navRight) homeCursor = (homeCursor + 1) % 6;
            if (navUp || navDown) homeCursor = (homeCursor + 3) % 6;
            if (tapX >= 40 && tapX <= 920 && tapY >= 276 && tapY <= 474) {
                int tc = (tapX - 40) / 299;
                int rx = (tapX - 40) % 299;
                int tr = (tapY - 276) / 104;
                int ry = (tapY - 276) % 104;
                if (tc >= 0 && tc < 3 && tr >= 0 && tr < 2 && rx <= 282 && ry <= 94) {
                    homeCursor = tr * 3 + tc;
                    pressed |= SCE_CTRL_CROSS;
                }
            }
            if (pressed & SCE_CTRL_CROSS) {
                if (homeCursor == 0) {
                    showSmartClean = 1;
                    smartCleanPhase = 0;
                    requestBgTask(BG_TASK_SMART_SCAN);
                } else if (homeCursor == 1) {
                    showPreview = 1;
                    startPreviewScan(&preview);
                    previewScanning = 1;
                } else if (homeCursor == 2) {
                    appState.showAppList = 1;
                    appState.scrollOffset = 0;
                    appState.selectedRow = 0;
                    startAppScan(&appState);
                    appScanning = 1;
                } else if (homeCursor == 3) {
                    showProfileSelect = 1;
                } else if (homeCursor == 4) {
                    showToolsMenu = 1;
                    toolsMenuSelected = 0;
                    toolsMenuScroll = 0;
                } else if (homeCursor == 5) {
                    syncGlobalsToMenu(&menu);
                    showMenu = 1;
                }
            }
            if (pressed & SCE_CTRL_LTRIGGER) {
                showToolsMenu = 1;
                toolsMenuSelected = 0;
                toolsMenuScroll = 0;
            }
            if (pressed & SCE_CTRL_RTRIGGER) {
                showSmartClean = 1;
                smartCleanPhase = 0;
                requestBgTask(BG_TASK_SMART_SCAN);
            }
            if (pressed & SCE_CTRL_START) {
                showAbout = 1;
            }
            if (pressed & SCE_CTRL_CIRCLE) {
                running = 0;
            }
        }
    }

    stopBgWorker();

    if (preview.fileList) freeFileList(preview.fileList);
    if (preview.visibleIndices) free(preview.visibleIndices);
    if (appState.appList) freeAppList(appState.appList);
    if (appState.visibleIndices) free(appState.visibleIndices);

    sceAppUtilShutdown();
    vita2d_free_pgf(font);
    vita2d_fini();

    return 0;
}
