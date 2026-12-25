#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>
#include "psv_cleaner_core.h"
#include "psv_cleaner_tools.h"

SceRtcTick rtcTick;
int g_deletedFilesCount = 0;
int g_quarantinedFilesCount = 0;
int g_emergencyStop = 0;
int g_operationInProgress = 0;

ProgressCallback g_progressCallback = NULL;

static int g_lastProgressPercent = 0;

static void reportProgress(int pct) {
    __atomic_store_n(&g_lastProgressPercent, pct, __ATOMIC_RELEASE);
    if (g_progressCallback) {
        g_progressCallback(pct);
    }
}

unsigned long long g_cachedSpaceSize = 0;
int g_spaceCalculationNeeded = 1;
int g_lastCalculationFrame = 0;
#define CALCULATION_INTERVAL_FRAMES 60

int g_scanProgress = 0;
int g_totalScanItems = 0;
int g_currentScanItem = 0;

int excludePictureFolder = 1;
int excludeVpkFiles = 1;
int excludeVideoFolder = 1;

int cleanSystem = 1;
int cleanHomebrewCaches = 1;
int cleanAllAppsTempFiles = 1;
int cleanCrashDumps = 1;
int cleanEmptyDirs = 1;
int cleanOrphanedData = 0;
int cleanOrphanedDLC = 0;
int cleanEmptyLiveareaBubbles = 0;

int quarantineMode = 1;
int dryRunMode = 0;

#define CACHE_FILE_PATH "ux0:data/PSV_Cleaner/scan_cache.bin"
#define CACHE_VERSION 3
#define CACHE_EXPIRY_HOURS 24
#define MAX_CACHE_ENTRIES 320

typedef struct {
    char path[256];
    SceDateTime lastModified;
    unsigned long long totalSize;
    int fileCount;
    int isValid;
} CacheEntry;

typedef struct {
    int version;
    SceDateTime created;
    CacheEntry entries[MAX_CACHE_ENTRIES];
} ScanCache;

const char *TEMP_PATHS[] = {
    "ux0:temp/",
    "ux0:data/temp/",
    "ux0:cache/",
    "ux0:log/",
    "ux0:ptmp/",
    "ur0:temp/",
    "uma0:temp/",
    "uma0:ptmp/",
    "imc0:temp/",
    "imc0:cache/",
    "imc0:log/",
    "imc0:ptmp/",
    "imc0:data/temp/",
    "imc0:data/cache/",

    "ux0:VitaShell/cache/",
    "ux0:VitaShell/temp/",
    "ux0:VitaShell/log/",
    "ux0:VitaShell/recent/",
    "ux0:VitaShell/backup/temp/",
    "ux0:VitaShell/trash/",

    "ux0:pkgi/tmp/",
    "ux0:pkgi/cache/",
    "ux0:pkgi/log.txt",
    "ux0:pkgi/downloads/temp/",
    "ux0:pkgi/backup/temp/",
    "ux0:pkgi/*.vpk",

    "ux0:pkgj/tmp/",
    "ux0:pkgj/cache/",
    "ux0:pkgj/log.txt",
    "ux0:pkgj/downloads/temp/",
    "ux0:pkgj/*.pkg",
    "ux0:pkgj/*.tmp",
    "uma0:pkgj/tmp/",
    "uma0:pkgj/cache/",

    "ux0:*.vpk",
    "ux0:*.pkg",
    "uma0:*.vpk",
    "uma0:*.pkg",
    "imc0:*.vpk",
    "imc0:*.pkg",

    "ux0:data/retroarch/cache/",
    "ux0:data/retroarch/logs/",
    "ux0:data/retroarch/temp/",
    "ux0:data/retroarch/thumbnails/cache/",
    "ux0:data/retroarch/shaders/cache/",
    "ux0:data/retroarch/database/rdb/temp/",
    "ux0:data/EMU4VITA/cache/",
    "ux0:data/EMU4VITA/logs/",
    "ux0:data/EMU4VITA/temp/",
    "ux0:data/EMU4VITAPLUS/cache/",
    "ux0:data/EMU4VITAPLUS/logs/",
    "ux0:data/EMU4VITAPLUS/temp/",
    "ux0:data/DaedalusX64/logs/",
    "ux0:data/melonDS/logs/",
    "ux0:data/scummvm/cache/",
    "ux0:data/VitaDeploy/temp/",

    "ux0:pspemu/temp/",
    "ux0:pspemu/cache/",

    "ux0:data/Adrenaline/cache/",
    "ux0:data/Adrenaline/logs/",
    "ux0:data/Adrenaline/temp/",
    "ux0:data/Adrenaline/crash/",
    "ux0:data/Adrenaline/dumps/",

    "ux0:data/moonlight/cache/",
    "ux0:data/moonlight/logs/",

    "ux0:data/AutoPlugin/cache/",
    "ux0:data/AutoPlugin/logs/",
    "ux0:data/AUTOPLUGIN2/cache/",
    "ux0:data/AUTOPLUGIN2/logs/",

    "ux0:data/RetroFlow/CACHE/",

    "ux0:data/henkaku/cache/",
    "ux0:data/henkaku/logs/",

    "ux0:data/PSVshell/logs/",
    "ux0:data/PSVshell/cache/",

    "ux0:data/savemgr/log/",
    "ux0:data/vitacheat/logs/",
    "ux0:data/rinCheat/logs/",

    "ux0:data/VitaDB/*.log",
    "ux0:data/VitaDB/*.tmp",
    "ux0:data/VitaDB/cache/",
    "ux0:vdb_data/",
    "ux0:data/vdb_vpk/",

    "ux0:data/browser/cache/",
    "ux0:data/browser/temp/",
    "ux0:data/browser/logs/",
    "ux0:data/webkit/cache/",
    "ux0:data/webkit/localstorage/temp/",

    "ux0:data/net/temp/",

    "ux0:download/temp/",
    "ux0:download/*.tmp",
    "ux0:download/*.part",
    "ux0:downloads/temp/",
    "ux0:downloads/*.tmp",
    "ux0:downloads/*.part",
    "ux0:bgdl/t/",
    "ux0:bgdl/w/",
    "uma0:bgdl/w/",
    "imc0:bgdl/w/",

    "ux0:data/pkg/temp/",
    "ux0:package/temp/",
    "ux0:appmeta/temp/",
    "ur0:appmeta/temp/",
    "ux0:license/temp/",
    "ux0:patch_temp/",
    "ux0:update_temp/",
    "ux0:mms/temp/",
    "ux0:SceShell/temp/",
    "ur0:shell/temp/",
    "ux0:registry/temp/",

    "ux0:picture/.thumbnails/",
    "ux0:picture/SCREENSHOT/",
    "ux0:video/.thumbnails/",
    "ux0:music/.cache/",
    "ux0:photo/cache/",

    "ux0:shaderlog/",

    "ux0:data/logs/temp/",
    "ux0:data/cache/",

    "uma0:cache/",
    "uma0:log/",
    "uma0:data/temp/",
    "uma0:data/cache/",
    "uma0:VitaShell/cache/",
    "uma0:VitaShell/temp/",
    "uma0:VitaShell/log/",
    "uma0:pkgi/cache/",
    "uma0:pkgi/log/",
    "uma0:data/retroarch/cache/",
    "uma0:data/retroarch/logs/",
    "uma0:data/retroarch/temp/",
    "uma0:data/EMU4VITA/cache/",
    "uma0:data/EMU4VITA/logs/",
    "uma0:data/EMU4VITA/temp/",
    "uma0:data/EMU4VITAPLUS/cache/",
    "uma0:data/EMU4VITAPLUS/logs/",
    "uma0:data/EMU4VITAPLUS/temp/",
    "uma0:data/Adrenaline/cache/",
    "uma0:data/Adrenaline/logs/",
    "uma0:data/Adrenaline/temp/",
    "uma0:data/moonlight/cache/",
    "uma0:data/moonlight/logs/",
    "uma0:data/AutoPlugin/cache/",
    "uma0:data/AutoPlugin/logs/",
    "uma0:data/AUTOPLUGIN2/cache/",
    "uma0:data/AUTOPLUGIN2/logs/",
    "uma0:data/RetroFlow/CACHE/",
    "uma0:data/henkaku/cache/",
    "uma0:data/henkaku/logs/",
    "uma0:data/PSVshell/logs/",
    "uma0:data/PSVshell/cache/",
    "uma0:data/savemgr/log/",
    "uma0:data/vitacheat/logs/",
    "uma0:data/rinCheat/logs/",
    "uma0:data/browser/cache/",
    "uma0:data/browser/temp/",
    "uma0:data/browser/logs/",
    "uma0:data/webkit/cache/",
    "uma0:data/webkit/localstorage/temp/",
    "uma0:data/net/temp/",
    "uma0:download/temp/",
    "uma0:download/*.tmp",
    "uma0:downloads/temp/",
    "uma0:downloads/*.tmp",
    "uma0:bgdl/t/",
    "uma0:data/pkg/temp/",
    "uma0:package/temp/",
    "uma0:appmeta/temp/",
    "uma0:data/logs/temp/",

    "ux0:data/psp2core*",
    "ux0:data/*.psp2core",
    "ux0:data/psp2dmp*",
    "ux0:data/*.psp2dmp",
    "ux0:data/crash_dumps/",
    "ux0:data/dumps/",
    "ur0:data/psp2core*",
    "ur0:data/*.psp2dmp",

    "ux0:data/mgba/logs/",
    "uma0:data/mgba/cache/",
    "uma0:data/mgba/logs/",

    "ux0:data/pcsx_rearmed/logs/",
    "uma0:data/pcsx_rearmed/cache/",
    "uma0:data/pcsx_rearmed/logs/",

    "ux0:data/flycast/logs/",
    "ux0:data/flycast/temp/",
    "uma0:data/flycast/cache/",
    "uma0:data/flycast/logs/",
    "uma0:data/flycast/temp/",

    "ux0:data/vitaquake/logs/",
    "uma0:data/vitaquake/cache/",
    "uma0:data/vitaquake/logs/",

    "ux0:data/EasyVPK/cache/",
    "ux0:data/EasyVPK/temp/",

    "ux0:data/DAEMON/logs/",
    "uma0:data/DAEMON/cache/",
    "uma0:data/DAEMON/logs/",

    "uma0:data/iTLS/cache/",

    "uma0:data/DE/cache/",
    "ux0:data/ONEMenu/cache/",
    "uma0:data/ONEMenu/cache/",

    "uma0:data/shellbat/cache/",

    "uma0:data/switchuser/cache/",

    "uma0:data/PSVitaDB/cache/",

    "uma0:data/VitaGrafix/cache/",

    "ux0:VHBB/temp/",
    "uma0:VHBB/cache/",
    "uma0:VHBB/temp/",

    "ur0:shell/theme/cache/",
    "ux0:data/theme/temp/",

    "ur0:license/cache/",

    "ur0:config/np/",

    "ux0:data/font/cache/",
    "ux0:data/activity/cache/",
    "ux0:notification/"
};

const size_t TEMP_PATHS_COUNT = sizeof(TEMP_PATHS) / sizeof(TEMP_PATHS[0]);

ThemeColors themes[MAX_THEMES] = {
    {
        .bg_primary = RGBA(15, 23, 42, 255),
        .bg_secondary = RGBA(2, 6, 23, 255),
        .bg_glow1 = RGBA(56, 189, 248, 35),
        .bg_glow2 = RGBA(99, 102, 241, 26),
        .card = RGBA(30, 41, 59, 235),
        .card_solid = RGBA(30, 41, 59, 255),
        .card_dark = RGBA(15, 23, 42, 240),
        .text_primary = RGBA(241, 245, 249, 255),
        .text_secondary = RGBA(148, 163, 184, 255),
        .text_faint = RGBA(100, 116, 139, 255),
        .accent = RGBA(56, 189, 248, 255),
        .accent_dim = RGBA(56, 189, 248, 120),
        .accent_soft = RGBA(56, 189, 248, 35),
        .success = RGBA(52, 211, 153, 255),
        .danger = RGBA(248, 113, 113, 255),
        .warning = RGBA(250, 204, 21, 255),
        .border = RGBA(51, 65, 85, 255),
        .row_alt = RGBA(51, 65, 85, 60),
        .selected = RGBA(56, 189, 248, 40)
    },
    {
        .bg_primary = RGBA(241, 245, 249, 255),
        .bg_secondary = RGBA(226, 232, 240, 255),
        .bg_glow1 = RGBA(14, 165, 233, 25),
        .bg_glow2 = RGBA(59, 130, 246, 22),
        .card = RGBA(255, 255, 255, 245),
        .card_solid = RGBA(255, 255, 255, 255),
        .card_dark = RGBA(226, 232, 240, 250),
        .text_primary = RGBA(15, 23, 42, 255),
        .text_secondary = RGBA(51, 65, 85, 255),
        .text_faint = RGBA(100, 116, 139, 255),
        .accent = RGBA(2, 132, 199, 255),
        .accent_dim = RGBA(2, 132, 199, 160),
        .accent_soft = RGBA(2, 132, 199, 30),
        .success = RGBA(5, 150, 105, 255),
        .danger = RGBA(220, 38, 38, 255),
        .warning = RGBA(202, 138, 4, 255),
        .border = RGBA(203, 213, 225, 255),
        .row_alt = RGBA(226, 232, 240, 120),
        .selected = RGBA(2, 132, 199, 35)
    },
    {
        .bg_primary = RGBA(0, 0, 0, 255),
        .bg_secondary = RGBA(0, 0, 0, 255),
        .bg_glow1 = RGBA(0, 229, 255, 18),
        .bg_glow2 = RGBA(0, 255, 170, 14),
        .card = RGBA(12, 12, 16, 245),
        .card_solid = RGBA(18, 18, 24, 255),
        .card_dark = RGBA(4, 4, 6, 255),
        .text_primary = RGBA(255, 255, 255, 255),
        .text_secondary = RGBA(180, 190, 205, 255),
        .text_faint = RGBA(110, 120, 135, 255),
        .accent = RGBA(0, 229, 255, 255),
        .accent_dim = RGBA(0, 229, 255, 140),
        .accent_soft = RGBA(0, 229, 255, 32),
        .success = RGBA(0, 230, 118, 255),
        .danger = RGBA(255, 82, 82, 255),
        .warning = RGBA(255, 215, 64, 255),
        .border = RGBA(38, 42, 52, 255),
        .row_alt = RGBA(24, 26, 34, 90),
        .selected = RGBA(0, 229, 255, 42)
    },
    {
        .bg_primary = RGBA(10, 32, 82, 255),
        .bg_secondary = RGBA(5, 15, 42, 255),
        .bg_glow1 = RGBA(66, 153, 225, 40),
        .bg_glow2 = RGBA(99, 179, 237, 30),
        .card = RGBA(16, 46, 108, 235),
        .card_solid = RGBA(20, 56, 128, 255),
        .card_dark = RGBA(8, 24, 62, 245),
        .text_primary = RGBA(245, 250, 255, 255),
        .text_secondary = RGBA(186, 212, 245, 255),
        .text_faint = RGBA(124, 158, 204, 255),
        .accent = RGBA(96, 210, 255, 255),
        .accent_dim = RGBA(96, 210, 255, 135),
        .accent_soft = RGBA(96, 210, 255, 40),
        .success = RGBA(72, 235, 168, 255),
        .danger = RGBA(255, 118, 118, 255),
        .warning = RGBA(255, 214, 70, 255),
        .border = RGBA(46, 94, 172, 255),
        .row_alt = RGBA(32, 72, 148, 70),
        .selected = RGBA(96, 210, 255, 48)
    }
};

int currentLanguage = LANGUAGE_EN;
int languageMode = LANGUAGE_AUTO;
AppTheme currentTheme = THEME_DARK;

static int mapSystemLang(int sysLang) {
    switch (sysLang) {
        case SCE_SYSTEM_PARAM_LANG_ITALIAN: return LANGUAGE_IT;
        case SCE_SYSTEM_PARAM_LANG_SPANISH: return LANGUAGE_ES;
        case SCE_SYSTEM_PARAM_LANG_FRENCH: return LANGUAGE_FR;
        case SCE_SYSTEM_PARAM_LANG_GERMAN: return LANGUAGE_DE;
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT:
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR: return LANGUAGE_PT;
        case SCE_SYSTEM_PARAM_LANG_JAPANESE: return LANGUAGE_JP;
        default: return LANGUAGE_EN;
    }
}

void detectSystemLanguage() {
    if (languageMode >= 0 && languageMode < MAX_LANGUAGES) {
        currentLanguage = languageMode;
        return;
    }
    int sysLang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sysLang) >= 0) {
        currentLanguage = mapSystemLang(sysLang);
    } else {
        currentLanguage = LANGUAGE_EN;
    }
}

void setLanguageMode(int mode) {
    if (mode < LANGUAGE_AUTO || mode >= MAX_LANGUAGES) mode = LANGUAGE_AUTO;
    languageMode = mode;
    detectSystemLanguage();
}

const char* getLanguageName(int lang) {
    switch (lang) {
        case LANGUAGE_AUTO: return "Auto (System)";
        case LANGUAGE_EN: return "English";
        case LANGUAGE_IT: return "Italiano";
        case LANGUAGE_ES: return "Espanol";
        case LANGUAGE_FR: return "Francais";
        case LANGUAGE_DE: return "Deutsch";
        case LANGUAGE_PT: return "Portugues";
        case LANGUAGE_JP: return "Japanese";
        default: return "English";
    }
}

void setTheme(AppTheme theme) {
    if ((unsigned int)theme >= (unsigned int)MAX_THEMES) theme = THEME_DARK;
    currentTheme = theme;
}

const char* getThemeName(AppTheme theme) {
    switch (theme) {
        case THEME_DARK: return "Dark Slate";
        case THEME_LIGHT: return "Light";
        case THEME_OLED: return "OLED Black";
        case THEME_VITA: return "Vita Blue";
        default: return "Dark Slate";
    }
}

void applyThemeColors(ThemeColors* colors) {
    if (!colors) return;
    int idx = (int)currentTheme;
    if (idx < 0 || idx >= MAX_THEMES) idx = 0;
    *colors = themes[idx];
}

void normalizeVitaPath(const char *src, char *dst, size_t dstSize) {
    if (!dst || dstSize == 0) return;
    dst[0] = '\0';
    if (!src) return;

    const char *colon = strchr(src, ':');
    if (colon && colon[1] == '/') {
        size_t pLen = (size_t)(colon - src) + 1;
        if (pLen < dstSize) {
            memcpy(dst, src, pLen);
            snprintf(dst + pLen, dstSize - pLen, "%s", colon + 2);
            return;
        }
    }
    safe_strncpy(dst, src, dstSize);
}

int isDryRunEnabled() {
    return __atomic_load_n(&dryRunMode, __ATOMIC_ACQUIRE) != 0;
}

int isQuarantineEnabled() {
    return __atomic_load_n(&quarantineMode, __ATOMIC_ACQUIRE) != 0;
}

int getDeletedFilesCount() {
    return __atomic_load_n(&g_deletedFilesCount, __ATOMIC_ACQUIRE);
}

void resetDeletedFilesCount() {
    __atomic_store_n(&g_deletedFilesCount, 0, __ATOMIC_RELEASE);
}

void incrementDeletedFilesCount() {
    __atomic_add_fetch(&g_deletedFilesCount, 1, __ATOMIC_ACQ_REL);
}

int getQuarantinedFilesCount() {
    return __atomic_load_n(&g_quarantinedFilesCount, __ATOMIC_ACQUIRE);
}

void resetQuarantinedFilesCount() {
    __atomic_store_n(&g_quarantinedFilesCount, 0, __ATOMIC_RELEASE);
}

void incrementQuarantinedFilesCount() {
    __atomic_add_fetch(&g_quarantinedFilesCount, 1, __ATOMIC_ACQ_REL);
}

int loadCleanupCounter() {
    int count = 0;
    SceUID fd = sceIoOpen("ux0:data/PSV_Cleaner/counter.txt", SCE_O_RDONLY, 0777);
    if (fd >= 0) {
        sceIoRead(fd, &count, sizeof(int));
        sceIoClose(fd);
    }
    return count;
}

void saveCleanupCounter(int count) {
    sceIoMkdir("ux0:data/PSV_Cleaner", 0777);
    SceUID fd = sceIoOpen("ux0:data/PSV_Cleaner/counter.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, &count, sizeof(int));
        sceIoClose(fd);
    }
}

void initEmergencyStop() {
    __atomic_store_n(&g_emergencyStop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_operationInProgress, 0, __ATOMIC_RELEASE);
}

void startOperation() {
    __atomic_store_n(&g_operationInProgress, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g_emergencyStop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_lastProgressPercent, 0, __ATOMIC_RELEASE);
    resetDeletedFilesCount();
    resetQuarantinedFilesCount();
    resetScanProgress();
    safetySetUserConfirmed(1);
}

void endOperation() {
    __atomic_store_n(&g_operationInProgress, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_emergencyStop, 0, __ATOMIC_RELEASE);
    safetySetUserConfirmed(0);
}

void requestEmergencyStop() {
    __atomic_store_n(&g_emergencyStop, 1, __ATOMIC_RELEASE);
}

int isEmergencyStopRequested() {
    return __atomic_load_n(&g_emergencyStop, __ATOMIC_ACQUIRE);
}

int isOperationInProgress() {
    return __atomic_load_n(&g_operationInProgress, __ATOMIC_ACQUIRE);
}

void cleanupAfterEmergencyStop() {
    __atomic_store_n(&g_emergencyStop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_operationInProgress, 0, __ATOMIC_RELEASE);
    invalidateSpaceCache();
    clearScanCache();
    resetDeletedFilesCount();
    resetQuarantinedFilesCount();
    resetScanProgress();
    sceKernelDelayThread(200 * 1000);
}

void initScanProgress(int totalItems) {
    __atomic_store_n(&g_totalScanItems, totalItems, __ATOMIC_RELEASE);
    __atomic_store_n(&g_currentScanItem, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_scanProgress, 0, __ATOMIC_RELEASE);
}

void updateScanProgress(int currentItem) {
    __atomic_store_n(&g_currentScanItem, currentItem, __ATOMIC_RELEASE);
    int total = __atomic_load_n(&g_totalScanItems, __ATOMIC_ACQUIRE);
    int pct = 0;
    if (total > 0) {
        pct = (currentItem * 100) / total;
        if (pct > 100) pct = 100;
    }
    __atomic_store_n(&g_scanProgress, pct, __ATOMIC_RELEASE);
    reportProgress(pct);
}

int getScanProgress() {
    return __atomic_load_n(&g_scanProgress, __ATOMIC_ACQUIRE);
}

int getLastProgressPercent() {
    return __atomic_load_n(&g_lastProgressPercent, __ATOMIC_ACQUIRE);
}

void resetScanProgress() {
    __atomic_store_n(&g_scanProgress, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_currentScanItem, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_totalScanItems, 0, __ATOMIC_RELEASE);
}

void getCurrentTime(SceDateTime* dt) {
    SceRtcTick tick;
    sceRtcGetCurrentTick(&tick);
    sceRtcSetTick(dt, &tick);
}

int isCacheExpired(SceDateTime* cacheTime) {
    SceDateTime now;
    getCurrentTime(&now);

    SceRtcTick cacheTicks, nowTicks, expiryTicks;
    sceRtcGetTick(cacheTime, &cacheTicks);
    sceRtcGetTick(&now, &nowTicks);

    sceRtcTickAddHours(&expiryTicks, &cacheTicks, CACHE_EXPIRY_HOURS);

    return sceRtcCompareTick(&nowTicks, &expiryTicks) >= 0;
}

ScanCache* loadScanCache() {
    ScanCache* cache = (ScanCache*)malloc(sizeof(ScanCache));
    if (!cache) return NULL;

    SceUID fd = sceIoOpen(CACHE_FILE_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) {
        free(cache);
        return NULL;
    }

    int readSize = sceIoRead(fd, cache, sizeof(ScanCache));
    sceIoClose(fd);

    if (readSize != (int)sizeof(ScanCache) || cache->version != CACHE_VERSION || isCacheExpired(&cache->created)) {
        free(cache);
        return NULL;
    }

    return cache;
}

void saveScanCache(ScanCache* cache) {
    if (!cache) return;

    sceIoMkdir("ux0:data/PSV_Cleaner", 0777);

    SceUID fd = sceIoOpen(CACHE_FILE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, cache, sizeof(ScanCache));
        sceIoClose(fd);
    }
}

static void updateMaxModTime(SceDateTime *best, const SceDateTime *candidate) {
    SceRtcTick bestTick, candTick;
    sceRtcGetTick(best, &bestTick);
    sceRtcGetTick(candidate, &candTick);
    if (sceRtcCompareTick(&candTick, &bestTick) > 0) {
        *best = *candidate;
    }
}

static int getDirectoryTreeModTime(const char* path, SceDateTime* modTime, int depth) {
    SceIoStat stat;
    if (sceIoGetstat(path, &stat) < 0) return 0;

    *modTime = stat.st_mtime;
    if (!SCE_S_ISDIR(stat.st_mode) || depth >= 2) return 1;

    SceUID dfd = sceIoDopen(path);
    if (dfd < 0) return 1;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));
    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
        updateMaxModTime(modTime, &dir.d_stat.st_mtime);
        if (SCE_S_ISDIR(dir.d_stat.st_mode) && depth + 1 < 2) {
            char sub[MAX_PATH_LENGTH];
            safe_snprintf(sub, sizeof(sub), "%s%s%s", path,
                          (path[strlen(path) - 1] == '/') ? "" : "/", dir.d_name);
            SceDateTime subTime;
            if (getDirectoryTreeModTime(sub, &subTime, depth + 1)) {
                updateMaxModTime(modTime, &subTime);
            }
        }
    }
    sceIoDclose(dfd);
    return 1;
}

int hasDirectoryChanged(const char* path, SceDateTime* cachedTime) {
    SceDateTime currentTime;
    if (!getDirectoryTreeModTime(path, &currentTime, 0)) {
        return 1;
    }

    SceRtcTick cachedTicks, currentTicks;
    sceRtcGetTick(cachedTime, &cachedTicks);
    sceRtcGetTick(&currentTime, &currentTicks);

    return sceRtcCompareTick(&currentTicks, &cachedTicks) > 0;
}

static int splitPatternDirFile(const char *pattern, char *dirOut, size_t dirSize, char *globOut, size_t globSize) {
    if (!pattern || strchr(pattern, '*') == NULL) return 0;

    const char *slash = strrchr(pattern, '/');
    const char *colon = strrchr(pattern, ':');
    const char *split = slash ? slash : colon;
    if (!split) return 0;

    size_t dirLen = (size_t)(split - pattern) + 1;
    if (dirLen >= dirSize) return 0;
    memcpy(dirOut, pattern, dirLen);
    dirOut[dirLen] = '\0';

    if (split == colon) {
        safe_strncat(dirOut, "/", dirSize);
    }

    safe_strncpy(globOut, split + 1, globSize);
    return globOut[0] != '\0';
}

static int s_volMounted[4] = {1, 1, 0, 0};
static int s_volCacheInit = 0;

void refreshMountedVolumesCache() {
    const char *vols[4] = {"ux0:", "ur0:", "uma0:", "imc0:"};
    for (int i = 0; i < 4; i++) {
        SceIoStat st;
        s_volMounted[i] = (sceIoGetstat(vols[i], &st) >= 0) ? 1 : 0;
    }
    s_volCacheInit = 1;
}

int isPathVolumeMounted(const char *path) {
    if (!path || !path[0]) return 0;
    if (!s_volCacheInit) refreshMountedVolumesCache();
    if (strncasecmp(path, "ux0:", 4) == 0) return s_volMounted[0];
    if (strncasecmp(path, "ur0:", 4) == 0) return s_volMounted[1];
    if (strncasecmp(path, "uma0:", 5) == 0) return s_volMounted[2];
    if (strncasecmp(path, "imc0:", 5) == 0) return s_volMounted[3];
    return 1;
}

int safeRemoveOrQuarantineFile(const char *path, unsigned long long size, const char *titleId, int orphanApproved, int allowQuarantine, int *outQuarantined) {
    if (outQuarantined) *outQuarantined = 0;
    if (!path || whitelistCheck(path, titleId)) return 0;

    SafetyItem item;
    char reason[SAFETY_MAX_REASON];
    safetyItemInitWithTitle(&item, path, size,
                            orphanApproved ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_NONE,
                            titleId);
    item.user_selected = 1;
    safetyRecompute(&item);

    if (!safetyVerifyDelete(&item, reason, sizeof(reason))) {
        sessionLogEntry("SKIP", path, size, reason);
        return 0;
    }

    if (isDryRunEnabled()) {
        incrementDeletedFilesCount();
        sessionLogEntry("DRY-RUN", path, size, item.reason);
        return 1;
    }

    if (allowQuarantine && isQuarantineEnabled() && size <= QUARANTINE_MAX_ITEM_BYTES &&
        strncasecmp(path, "ux0:", 4) == 0 &&
        strncasecmp(path, "ux0:data/PSV_Cleaner/", 21) != 0) {
        if (quarantineMoveItem(path, size, 0)) {
            if (outQuarantined) *outQuarantined = 1;
            incrementQuarantinedFilesCount();
            incrementDeletedFilesCount();
            sessionLogEntry("QUARANTINE", path, size, item.reason);
            return 1;
        }
    }

    if (sceIoRemove(path) >= 0) {
        incrementDeletedFilesCount();
        sessionLogEntry("DELETE", path, size, item.reason);
        return 1;
    }

    sessionLogEntry("FAIL", path, size, "io remove failed");
    return 0;
}

int safeRemoveOrQuarantineDir(const char *path, unsigned long long size, const char *titleId, int orphanApproved, int *outQuarantined) {
    if (outQuarantined) *outQuarantined = 0;
    if (!path || isDryRunEnabled() || !isQuarantineEnabled()) return 0;
    if (!safetyCanRemoveDir(path)) return 0;
    if (size == 0 || size > QUARANTINE_MAX_ITEM_BYTES) return 0;
    if (strncasecmp(path, "ux0:", 4) != 0 || strncasecmp(path, "ux0:data/PSV_Cleaner/", 21) == 0) return 0;
    if (whitelistCheck(path, titleId)) return 0;

    SafetyItem item;
    char reason[SAFETY_MAX_REASON];
    safetyItemInitWithTitle(&item, path, size,
                            orphanApproved ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_NONE,
                            titleId);
    item.user_selected = 1;
    safetyRecompute(&item);

    if (!safetyVerifyDelete(&item, reason, sizeof(reason))) return 0;

    if (quarantineMoveItem(path, size, 1)) {
        if (outQuarantined) *outQuarantined = 1;
        incrementQuarantinedFilesCount();
        incrementDeletedFilesCount();
        sessionLogEntry("QUARANTINE_DIR", path, size, item.reason);
        return 1;
    }

    return 0;
}

static unsigned long long calculatePatternSize(const char *pattern) {
    char dirPath[MAX_PATH_LENGTH];
    char fileGlob[MAX_FILENAME_LENGTH];
    if (!splitPatternDirFile(pattern, dirPath, sizeof(dirPath), fileGlob, sizeof(fileGlob))) return 0;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return 0;

    unsigned long long total = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        if (!safetyMatchWildcard(fileGlob, dir.d_name)) continue;

        char fullPath[MAX_PATH_LENGTH];
        safe_snprintf(fullPath, sizeof(fullPath), "%s%s", dirPath, dir.d_name);
        if (whitelistCheck(fullPath, NULL)) continue;
        if (excludeVpkFiles && (safetyMatchWildcard("*.vpk", dir.d_name) || safetyMatchWildcard("*.pkg", dir.d_name))) continue;

        total += (unsigned long long)dir.d_stat.st_size;
    }

    sceIoDclose(dfd);
    return total;
}

static unsigned long long deletePatternFiles(const char *pattern) {
    char dirPath[MAX_PATH_LENGTH];
    char fileGlob[MAX_FILENAME_LENGTH];
    if (!splitPatternDirFile(pattern, dirPath, sizeof(dirPath), fileGlob, sizeof(fileGlob))) return 0;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return 0;

    char **matches = NULL;
    unsigned long long *sizes = NULL;
    int count = 0, cap = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        if (!safetyMatchWildcard(fileGlob, dir.d_name)) continue;

        if (count >= cap) {
            int nc = cap ? cap * 2 : 16;
            char **nm = (char **)realloc(matches, sizeof(char *) * nc);
            unsigned long long *ns = (unsigned long long *)realloc(sizes, sizeof(unsigned long long) * nc);
            if (!nm || !ns) {
                if (nm) matches = nm;
                if (ns) sizes = ns;
                break;
            }
            matches = nm;
            sizes = ns;
            cap = nc;
        }
        matches[count] = strdup(dir.d_name);
        sizes[count] = (unsigned long long)dir.d_stat.st_size;
        if (matches[count]) count++;
    }
    sceIoDclose(dfd);

    unsigned long long freed = 0;
    for (int i = 0; i < count; i++) {
        if (!isEmergencyStopRequested()) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "%s%s", dirPath, matches[i]);

            if (!whitelistCheck(fullPath, NULL) &&
                !(excludeVpkFiles && (safetyMatchWildcard("*.vpk", matches[i]) || safetyMatchWildcard("*.pkg", matches[i])))) {
                int q = 0;
                if (safeRemoveOrQuarantineFile(fullPath, sizes[i], NULL, 0, 0, &q)) {
                    freed += sizes[i];
                }
            }
        }
        free(matches[i]);
    }
    if (matches) free(matches);
    if (sizes) free(sizes);
    return freed;
}

static void scanPatternForPreview(FileList *list, const char *pattern) {
    char dirPath[MAX_PATH_LENGTH];
    char fileGlob[MAX_FILENAME_LENGTH];
    if (!splitPatternDirFile(pattern, dirPath, sizeof(dirPath), fileGlob, sizeof(fileGlob))) return;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        if (!safetyMatchWildcard(fileGlob, dir.d_name)) continue;

        char fullPath[MAX_PATH_LENGTH];
        safe_snprintf(fullPath, sizeof(fullPath), "%s%s", dirPath, dir.d_name);
        if (whitelistCheck(fullPath, NULL)) continue;
        if (excludeVpkFiles && (safetyMatchWildcard("*.vpk", dir.d_name) || safetyMatchWildcard("*.pkg", dir.d_name))) continue;

        addFileToList(list, fullPath, (unsigned long long)dir.d_stat.st_size);
    }

    sceIoDclose(dfd);
}

CacheEntry createCacheEntry(const char* path) {
    CacheEntry entry;
    memset(&entry, 0, sizeof(CacheEntry));
    safe_strncpy(entry.path, path, sizeof(entry.path));

    if (strchr(path, '*') != NULL) {
        char dirPath[MAX_PATH_LENGTH], fileGlob[MAX_FILENAME_LENGTH];
        if (splitPatternDirFile(path, dirPath, sizeof(dirPath), fileGlob, sizeof(fileGlob)) &&
            getDirectoryTreeModTime(dirPath, &entry.lastModified, 0)) {
            entry.totalSize = calculatePatternSize(path);
            entry.isValid = 1;
        }
        return entry;
    }

    if (getDirectoryTreeModTime(path, &entry.lastModified, 0)) {
        entry.totalSize = calculateTempSizeRecursive(path);
        entry.isValid = 1;
    } else {
        entry.isValid = 0;
    }

    return entry;
}

void clearScanCache() {
    sceIoRemove(CACHE_FILE_PATH);
}

static unsigned long long deleteRecursiveInternal(const char *path, int orphanApproved, const char *titleId, int allowQuarantine);

unsigned long long forceDeleteDumpFiles() {
    unsigned long long freed = 0;
    const char* dumpPatterns[] = {
        "ux0:data/psp2core*",
        "ux0:data/psp2dmp*",
        "ux0:data/*.psp2core",
        "ux0:data/*.psp2dmp",
        "ur0:data/psp2core*",
        "ur0:data/*.psp2dmp",
        "ur0:temp/*.psp2dmp"
    };

    for (size_t i = 0; i < sizeof(dumpPatterns) / sizeof(dumpPatterns[0]); i++) {
        if (isEmergencyStopRequested()) break;
        if (!isPathVolumeMounted(dumpPatterns[i])) continue;
        freed += deletePatternFiles(dumpPatterns[i]);
    }

    const char* dumpDirs[] = {
        "ux0:data/crash_dumps/",
        "ux0:data/dumps/",
        "ux0:data/Adrenaline/dumps/",
        "ux0:data/Adrenaline/crash/"
    };

    for (size_t i = 0; i < sizeof(dumpDirs) / sizeof(dumpDirs[0]); i++) {
        if (isEmergencyStopRequested()) break;
        if (!isPathVolumeMounted(dumpDirs[i])) continue;
        if (!whitelistCheck(dumpDirs[i], NULL)) {
            freed += deleteRecursiveInternal(dumpDirs[i], 0, NULL, 0);
        }
    }
    return freed;
}

unsigned long long aggressiveDumpCleanup() {
    unsigned long long freed = 0;
    const char* searchPaths[] = {
        "ux0:data/",
        "ux0:temp/",
        "ux0:cache/",
        "ux0:log/",
        "ur0:data/",
        "ur0:temp/",
        "uma0:data/",
        "uma0:temp/",
        "imc0:data/",
        "imc0:temp/"
    };

    for (size_t path = 0; path < sizeof(searchPaths) / sizeof(searchPaths[0]); path++) {
        if (isEmergencyStopRequested()) break;
        if (!isPathVolumeMounted(searchPaths[path])) continue;
        SceUID dfd = sceIoDopen(searchPaths[path]);
        if (dfd >= 0) {
            char **matches = NULL;
            unsigned long long *sizes = NULL;
            int count = 0, cap = 0;
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (!safetyIsDumpFileName(dir.d_name)) continue;

                if (count >= cap) {
                    int nc = cap ? cap * 2 : 16;
                    char **nm = (char **)realloc(matches, sizeof(char *) * nc);
                    unsigned long long *ns = (unsigned long long *)realloc(sizes, sizeof(unsigned long long) * nc);
                    if (!nm || !ns) {
                        if (nm) matches = nm;
                        if (ns) sizes = ns;
                        break;
                    }
                    matches = nm;
                    sizes = ns;
                    cap = nc;
                }
                matches[count] = strdup(dir.d_name);
                sizes[count] = (unsigned long long)dir.d_stat.st_size;
                if (matches[count]) count++;
            }
            sceIoDclose(dfd);

            for (int i = 0; i < count; i++) {
                if (!isEmergencyStopRequested()) {
                    char fullPath[MAX_PATH_LENGTH];
                    safe_snprintf(fullPath, sizeof(fullPath), "%s%s", searchPaths[path], matches[i]);
                    int q = 0;
                    if (safeRemoveOrQuarantineFile(fullPath, sizes[i], NULL, 0, 0, &q)) {
                        freed += sizes[i];
                    }
                }
                free(matches[i]);
            }
            if (matches) free(matches);
            if (sizes) free(sizes);
        }
    }
    return freed;
}

static unsigned long long cleanupVpkFiles() {
    unsigned long long freed = 0;
    const char *roots[] = {"ux0:/", "uma0:/", "imc0:/"};

    quarantineBeginBatch();
    for (size_t r = 0; r < sizeof(roots) / sizeof(roots[0]); r++) {
        if (isEmergencyStopRequested()) break;
        if (!isPathVolumeMounted(roots[r])) continue;
        SceUID dfd = sceIoDopen(roots[r]);
        if (dfd >= 0) {
            char **matches = NULL;
            unsigned long long *sizes = NULL;
            int count = 0, cap = 0;
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                char* filename = dir.d_name;
                int len = (int)strlen(filename);
                if (len > 4 && (strcasecmp(filename + len - 4, ".vpk") == 0 || strcasecmp(filename + len - 4, ".pkg") == 0)) {
                    if (count >= cap) {
                        int nc = cap ? cap * 2 : 16;
                        char **nm = (char **)realloc(matches, sizeof(char *) * nc);
                        unsigned long long *ns = (unsigned long long *)realloc(sizes, sizeof(unsigned long long) * nc);
                        if (!nm || !ns) {
                            if (nm) matches = nm;
                            if (ns) sizes = ns;
                            break;
                        }
                        matches = nm;
                        sizes = ns;
                        cap = nc;
                    }
                    matches[count] = strdup(filename);
                    sizes[count] = (unsigned long long)dir.d_stat.st_size;
                    if (matches[count]) count++;
                }
            }
            sceIoDclose(dfd);

            for (int i = 0; i < count; i++) {
                if (!isEmergencyStopRequested()) {
                    char fullPath[512];
                    snprintf(fullPath, sizeof(fullPath), "%s%s", roots[r], matches[i]);
                    int q = 0;
                    if (safeRemoveOrQuarantineFile(fullPath, sizes[i], NULL, 0, 1, &q)) {
                        freed += sizes[i];
                    }
                }
                free(matches[i]);
            }
            if (matches) free(matches);
            if (sizes) free(sizes);
        }
    }
    quarantineEndBatch();
    return freed;
}

typedef struct {
    char *name;
    int isDir;
    unsigned long long size;
} DirEntryItem;

typedef struct {
    DirEntryItem *items;
    int count;
    int capacity;
} DirEntries;

static int collectDirEntries(const char *path, DirEntries *entries) {
    SceUID dfd = sceIoDopen(path);
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0)
            continue;

        if (entries->count >= entries->capacity) {
            int newCap = entries->capacity ? entries->capacity * 2 : 64;
            DirEntryItem *newItems = (DirEntryItem *)realloc(entries->items, sizeof(DirEntryItem) * newCap);
            if (!newItems) break;
            entries->items = newItems;
            entries->capacity = newCap;
        }

        entries->items[entries->count].name = strdup(dir.d_name);
        if (entries->items[entries->count].name) {
            entries->items[entries->count].isDir = SCE_S_ISDIR(dir.d_stat.st_mode);
            entries->items[entries->count].size = (unsigned long long)dir.d_stat.st_size;
            entries->count++;
        }
    }
    sceIoDclose(dfd);
    return 1;
}

void deleteRecursive(const char *path) {
    deleteRecursiveInternal(path, 0, NULL, 0);
}

static unsigned long long deleteRecursiveInternal(const char *path, int orphanApproved, const char *titleId, int allowQuarantine) {
    if (isEmergencyStopRequested()) return 0;
    if (!isPathVolumeMounted(path) || whitelistCheck(path, titleId)) return 0;

    DirEntries entries;
    memset(&entries, 0, sizeof(entries));

    if (!collectDirEntries(path, &entries)) {
        SceIoStat st;
        unsigned long long sz = 0;
        if (sceIoGetstat(path, &st) >= 0 && !SCE_S_ISDIR(st.st_mode)) {
            sz = (unsigned long long)st.st_size;
        } else {
            return 0;
        }
        int q = 0;
        if (safeRemoveOrQuarantineFile(path, sz, titleId, orphanApproved, allowQuarantine, &q)) {
            return sz;
        }
        return 0;
    }

    unsigned long long freed = 0;
    int allChildrenHandled = 1;
    char newPath[MAX_PATH_LENGTH];
    size_t pathLen = strlen(path);
    const char *sep = (pathLen > 0 && path[pathLen - 1] == '/') ? "" : "/";

    for (int i = 0; i < entries.count; i++) {
        if (isEmergencyStopRequested()) {
            allChildrenHandled = 0;
            free(entries.items[i].name);
            continue;
        }

        snprintf(newPath, sizeof(newPath), "%s%s%s", path, sep, entries.items[i].name);

        if (whitelistCheck(newPath, titleId)) {
            allChildrenHandled = 0;
        } else if (entries.items[i].isDir) {
            int qDir = 0;
            if (allowQuarantine && isQuarantineEnabled() && !isDryRunEnabled() && safetyCanRemoveDir(newPath) &&
                strncasecmp(newPath, "ux0:", 4) == 0 &&
                strncasecmp(newPath, "ux0:data/PSV_Cleaner/", 21) != 0) {
                unsigned long long dirSize = calculateTempSizeRecursive(newPath);
                if (safeRemoveOrQuarantineDir(newPath, dirSize, titleId, orphanApproved, &qDir)) {
                    freed += dirSize;
                }
            }
            if (!qDir) {
                freed += deleteRecursiveInternal(newPath, orphanApproved, titleId, allowQuarantine);
            }
        } else {
            int q = 0;
            if (safeRemoveOrQuarantineFile(newPath, entries.items[i].size, titleId, orphanApproved, allowQuarantine, &q)) {
                freed += entries.items[i].size;
            } else {
                allChildrenHandled = 0;
            }
        }

        free(entries.items[i].name);

        if ((i & 255) == 255) {
            sceKernelDelayThread(500);
        }
    }

    if (entries.items) free(entries.items);

    if (allChildrenHandled && !isDryRunEnabled() && safetyCanRemoveDir(path) && !whitelistCheck(path, titleId)) {
        sceIoRmdir(path);
    }

    return freed;
}

unsigned long long calculateTempSizeRecursive(const char *path) {
    if (!path || !isPathVolumeMounted(path) || whitelistCheck(path, NULL)) return 0;

    typedef struct {
        char path[MAX_PATH_LENGTH];
    } SizeSlot;

    int cap = 256;
    int top = 0;
    SizeSlot *stack = (SizeSlot *)malloc(sizeof(SizeSlot) * cap);
    if (!stack) return 0;

    safe_strncpy(stack[top++].path, path, MAX_PATH_LENGTH);

    unsigned long long total = 0;
    SceIoDirent dir;
    char child[MAX_PATH_LENGTH];

    while (top > 0) {
        if (isEmergencyStopRequested()) break;
        top--;
        char cur[MAX_PATH_LENGTH];
        safe_strncpy(cur, stack[top].path, sizeof(cur));

        if (whitelistCheck(cur, NULL)) continue;

        SceUID dfd = sceIoDopen(cur);
        if (dfd < 0) {
            SceIoStat stat;
            if (sceIoGetstat(cur, &stat) >= 0 && SCE_S_ISREG(stat.st_mode)) {
                total += (unsigned long long)stat.st_size;
            }
            continue;
        }

        size_t curLen = strlen(cur);
        const char *sep = (curLen > 0 && (cur[curLen - 1] == '/' || cur[curLen - 1] == ':')) ? "" : "/";
        memset(&dir, 0, sizeof(dir));

        while (sceIoDread(dfd, &dir) > 0) {
            if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
            safe_snprintf(child, sizeof(child), "%s%s%s", cur, sep, dir.d_name);
            if (whitelistCheck(child, NULL)) continue;

            if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
                if (top >= cap) {
                    if (cap < 8192) {
                        int nc = cap * 2;
                        SizeSlot *ns = (SizeSlot *)realloc(stack, sizeof(SizeSlot) * nc);
                        if (ns) {
                            stack = ns;
                            cap = nc;
                        }
                    }
                }
                if (top < cap) {
                    safe_strncpy(stack[top++].path, child, MAX_PATH_LENGTH);
                }
            } else {
                total += (unsigned long long)dir.d_stat.st_size;
            }
        }
        sceIoDclose(dfd);
    }

    free(stack);
    return total;
}

unsigned long long calculateTempSizeOptimized() {
    if (g_spaceCalculationNeeded) {
        g_cachedSpaceSize = calculateTempSize();
        g_spaceCalculationNeeded = 0;
    }
    return g_cachedSpaceSize;
}

void invalidateSpaceCache() {
    g_spaceCalculationNeeded = 1;
}

void updateSpaceCacheIfNeeded(int currentFrame) {
    if (g_spaceCalculationNeeded ||
        (currentFrame - g_lastCalculationFrame) > CALCULATION_INTERVAL_FRAMES) {
        g_cachedSpaceSize = calculateTempSize();
        g_spaceCalculationNeeded = 0;
        g_lastCalculationFrame = currentFrame;
    }
}

int shouldCleanPath(const char *path) {
    if (!path || !isPathVolumeMounted(path) || whitelistCheck(path, NULL)) return 0;

    if (excludePictureFolder && (strncasecmp(path, "ux0:picture/", 12) == 0 || strncasecmp(path, "ux0:photo/", 10) == 0)) return 0;
    if (excludeVideoFolder && strncasecmp(path, "ux0:video/", 10) == 0) return 0;
    if (excludeVpkFiles && (strstr(path, ".vpk") != NULL || strstr(path, ".pkg") != NULL)) return 0;

    if (strstr(path, "psp2core") || strstr(path, "psp2dmp") ||
        strstr(path, "crash_dumps/") || strstr(path, "dumps/")) {
        return cleanCrashDumps;
    }

    static const char *HOMEBREW_CACHE_MARKERS[] = {
        "VitaShell/", "pkgi/", "pkgj/", "VitaDB/", "vdb_data/", "vdb_vpk/", "PSVitaDB/",
        "retroarch/", "emu4vita/", "emu4vitaplus/", "EMU4VITA/", "EMU4VITAPLUS/",
        "DaedalusX64/", "melonDS/", "scummvm/", "Adrenaline/", "pspemu/",
        "EasyVPK/", "DAEMON/", "VitaGrafix/", "ONEMenu/", "pcsx_rearmed/",
        "mgba/", "flycast/", "shellbat/", "switchuser/", "iTLS/", "DE/",
        "VHBB/", "moonlight/", "RetroFlow/", "henkaku/", "tai/", "PSVshell/",
        "AutoPlugin/", "AUTOPLUGIN2/", "vitacheat/", "rinCheat/", "savemgr/"
    };
    for (size_t i = 0; i < sizeof(HOMEBREW_CACHE_MARKERS) / sizeof(HOMEBREW_CACHE_MARKERS[0]); i++) {
        if (strstr(path, HOMEBREW_CACHE_MARKERS[i])) return cleanHomebrewCaches;
    }

    static const char *SYSTEM_CACHE_MARKERS[] = {
        "browser/", "webkit/", "theme/", "font/", "notification/", "activity/",
        "SceShell/", "shell/temp/", "registry/temp/", "picture/", "photo/",
        "music/", "video/", "net/", "license/cache/", "license/temp/",
        "temp/", "cache/", "log/", "bgdl/", "ptmp/", "package/temp/",
        "appmeta/temp/", "patch_temp/", "update_temp/", "shaderlog/",
        "mms/temp/", "VitaDeploy/temp/", "np/", "download"
    };
    for (size_t i = 0; i < sizeof(SYSTEM_CACHE_MARKERS) / sizeof(SYSTEM_CACHE_MARKERS[0]); i++) {
        if (strstr(path, SYSTEM_CACHE_MARKERS[i])) return cleanSystem;
    }

    return 1;
}

unsigned long long calculateTempSize() {
    unsigned long long total = 0;
    ScanCache* cache = loadScanCache();
    int cacheDirty = 0;

    if (!cache) {
        cache = (ScanCache*)malloc(sizeof(ScanCache));
        if (cache) {
            memset(cache, 0, sizeof(ScanCache));
            cache->version = CACHE_VERSION;
            getCurrentTime(&cache->created);
            cacheDirty = 1;
        }
    }

    initScanProgress((int)TEMP_PATHS_COUNT);

    for (size_t i = 0; i < TEMP_PATHS_COUNT; i++) {
        if (isEmergencyStopRequested()) break;

        if (!shouldCleanPath(TEMP_PATHS[i])) {
            updateScanProgress((int)(i + 1));
            continue;
        }

        unsigned long long pathSize = 0;
        int isPattern = (strchr(TEMP_PATHS[i], '*') != NULL);

        if (!isPattern && cache && i < MAX_CACHE_ENTRIES && cache->entries[i].isValid &&
            strcmp(cache->entries[i].path, TEMP_PATHS[i]) == 0 &&
            !hasDirectoryChanged(TEMP_PATHS[i], &cache->entries[i].lastModified)) {
            pathSize = cache->entries[i].totalSize;
        } else {
            if (isPattern) {
                pathSize = calculatePatternSize(TEMP_PATHS[i]);
            } else {
                pathSize = calculateTempSizeRecursive(TEMP_PATHS[i]);
            }

            if (cache && i < MAX_CACHE_ENTRIES) {
                cache->entries[i] = createCacheEntry(TEMP_PATHS[i]);
                cacheDirty = 1;
            }
        }

        total += pathSize;
        updateScanProgress((int)(i + 1));
    }

    if (cache) {
        if (cacheDirty && !isEmergencyStopRequested()) {
            saveScanCache(cache);
        }
        free(cache);
    }

    total += calculateOrphanedDataSize();
    total += calculateAllAppsTempFilesSize();
    total += calculateOrphanedDLCDataSize();
    total += calculateOrphanedAddcontSize();
    total += calculateOrphanedLicenseFilesSize();
    total += calculateOrphanedLicenseDirsSize();
    total += calculateOrphanedPatchDirsSize();
    total += calculateEmptyLiveareaBubblesSize();

    return total;
}

unsigned long long cleanTemporaryFiles() {
    resetDeletedFilesCount();
    resetQuarantinedFilesCount();
    unsigned long long bytesFreed = 0;

    sessionLogBegin(g_bgActiveModeLabel, isDryRunEnabled());

    reportProgress(5);
    if (cleanCrashDumps) {
        bytesFreed += forceDeleteDumpFiles();
    }
    reportProgress(7);
    if (cleanCrashDumps) {
        bytesFreed += aggressiveDumpCleanup();
    }
    reportProgress(10);

    if (!excludeVpkFiles) {
        bytesFreed += cleanupVpkFiles();
    }
    reportProgress(12);

    for (size_t i = 0; i < TEMP_PATHS_COUNT; i++) {
        if (isEmergencyStopRequested()) break;

        if (!shouldCleanPath(TEMP_PATHS[i])) {
            reportProgress((int)(15 + (i * 70) / TEMP_PATHS_COUNT));
            continue;
        }

        if (strchr(TEMP_PATHS[i], '*') != NULL) {
            bytesFreed += deletePatternFiles(TEMP_PATHS[i]);
        } else {
            bytesFreed += deleteRecursiveInternal(TEMP_PATHS[i], 0, NULL, 0);
        }

        reportProgress((int)(15 + (i * 70) / TEMP_PATHS_COUNT));
    }

    reportProgress(87);

    quarantineBeginBatch();
    if (cleanOrphanedData) {
        bytesFreed += findOrphanedDataDirectories();
    }
    reportProgress(90);

    if (cleanAllAppsTempFiles) {
        bytesFreed += cleanAllAppsTempFilesData();
    }
    reportProgress(93);

    if (cleanOrphanedDLC) {
        bytesFreed += findOrphanedDLCData();
    }
    reportProgress(95);
    if (cleanOrphanedDLC) {
        bytesFreed += findOrphanedAddcont();
    }
    reportProgress(96);
    if (cleanOrphanedDLC) {
        bytesFreed += findOrphanedLicenseFiles();
    }
    reportProgress(97);
    if (cleanEmptyLiveareaBubbles) {
        bytesFreed += removeEmptyLiveareaBubbles();
    }
    reportProgress(98);
    if (cleanOrphanedData) {
        bytesFreed += findOrphanedLicenseDirectories();
        bytesFreed += findOrphanedPatchDirectories();
    }
    quarantineEndBatch();
    if (cleanEmptyDirs) {
        bytesFreed += cleanEmptyTempAndDataDirs();
    }
    reportProgress(99);

    if (!isDryRunEnabled()) {
        sceIoRemove(CACHE_FILE_PATH);
    }
    reportProgress(100);

    sessionLogEnd(getDeletedFilesCount(), getQuarantinedFilesCount(), 0, 0, bytesFreed);
    g_bgQuarantinedCount = getQuarantinedFilesCount();
    g_bgDryRunWasActive = isDryRunEnabled();
    g_bgSpaceFreed = bytesFreed;
    return bytesFreed;
}

unsigned long long cleanSelectedPreviewFiles(FileList *list) {
    if (!list || list->count <= 0) return 0;
    resetDeletedFilesCount();
    resetQuarantinedFilesCount();
    unsigned long long freed = 0;

    sessionLogBegin("Preview Selected", isDryRunEnabled());

    int selTotal = 0;
    for (int i = 0; i < list->count; i++) {
        if (list->files[i].selected) selTotal++;
    }
    initScanProgress(selTotal > 0 ? selTotal : 1);

    quarantineBeginBatch();
    int done = 0;
    for (int i = 0; i < list->count; i++) {
        if (isEmergencyStopRequested()) break;
        if (!list->files[i].selected) continue;

        int q = 0;
        if (safeRemoveOrQuarantineFile(list->files[i].path, list->files[i].size, NULL, 0, 1, &q)) {
            freed += list->files[i].size;
            if (!isDryRunEnabled()) list->files[i].selected = 0;
        }
        done++;
        updateScanProgress(done);
    }
    quarantineEndBatch();

    if (!isDryRunEnabled()) {
        sceIoRemove(CACHE_FILE_PATH);
        invalidateSpaceCache();
    }
    sessionLogEnd(getDeletedFilesCount(), getQuarantinedFilesCount(), 0, 0, freed);
    g_bgQuarantinedCount = getQuarantinedFilesCount();
    g_bgDryRunWasActive = isDryRunEnabled();
    g_bgSpaceFreed = freed;
    return freed;
}

unsigned long long cleanFilteredPreviewFiles(FileList *list, const char *fileFilter, const char *searchQuery) {
    if (!list || list->count <= 0) return 0;
    resetDeletedFilesCount();
    resetQuarantinedFilesCount();
    unsigned long long freed = 0;

    sessionLogBegin("Preview Filtered", isDryRunEnabled());

    int matchTotal = 0;
    for (int i = 0; i < list->count; i++) {
        const char *fn = strrchr(list->files[i].path, '/');
        fn = fn ? fn + 1 : list->files[i].path;
        if (matchesFileFilter(fn, fileFilter) && matchesFileSearch(list->files[i].path, searchQuery)) {
            matchTotal++;
        }
    }
    initScanProgress(matchTotal > 0 ? matchTotal : 1);

    quarantineBeginBatch();
    int done = 0;
    for (int i = 0; i < list->count; i++) {
        if (isEmergencyStopRequested()) break;
        const char *fn = strrchr(list->files[i].path, '/');
        fn = fn ? fn + 1 : list->files[i].path;
        if (!matchesFileFilter(fn, fileFilter) || !matchesFileSearch(list->files[i].path, searchQuery)) continue;

        int q = 0;
        if (safeRemoveOrQuarantineFile(list->files[i].path, list->files[i].size, NULL, 0, 1, &q)) {
            freed += list->files[i].size;
        }
        done++;
        updateScanProgress(done);
    }
    quarantineEndBatch();

    if (!isDryRunEnabled()) {
        sceIoRemove(CACHE_FILE_PATH);
        invalidateSpaceCache();
    }
    sessionLogEnd(getDeletedFilesCount(), getQuarantinedFilesCount(), 0, 0, freed);
    g_bgQuarantinedCount = getQuarantinedFilesCount();
    g_bgDryRunWasActive = isDryRunEnabled();
    g_bgSpaceFreed = freed;
    return freed;
}

static unsigned long long hashNormalizedPath(const char *path) {
    char norm[MAX_PATH_LENGTH];
    normalizeVitaPath(path, norm, sizeof(norm));
    unsigned long long h = 14695981039346656037ULL;
    for (size_t i = 0; norm[i] != '\0'; i++) {
        unsigned char c = (unsigned char)tolower((unsigned char)norm[i]);
        h ^= (unsigned long long)c;
        h *= 1099511628211ULL;
    }
    return h ? h : 1ULL;
}

static int fileListEnsureHashTable(FileList *list, int neededSlots) {
    if (list->hashCapacity >= neededSlots) return 1;
    int newCap = list->hashCapacity ? list->hashCapacity * 2 : 512;
    while (newCap < neededSlots) newCap *= 2;

    unsigned long long *nh = (unsigned long long *)calloc((size_t)newCap, sizeof(unsigned long long));
    if (!nh) return 0;

    for (int i = 0; i < list->count; i++) {
        unsigned long long h = hashNormalizedPath(list->files[i].path);
        int mask = newCap - 1;
        int idx = (int)(h & (unsigned long long)mask);
        while (nh[idx] != 0) idx = (idx + 1) & mask;
        nh[idx] = h;
    }

    if (list->hashes) free(list->hashes);
    list->hashes = nh;
    list->hashCapacity = newCap;
    return 1;
}

static int fileListContainsHash(FileList *list, unsigned long long h) {
    if (!list->hashes || list->hashCapacity <= 0) return 0;
    int mask = list->hashCapacity - 1;
    int idx = (int)(h & (unsigned long long)mask);
    while (list->hashes[idx] != 0) {
        if (list->hashes[idx] == h) return 1;
        idx = (idx + 1) & mask;
    }
    return 0;
}

static void fileListInsertHash(FileList *list, unsigned long long h) {
    if (!list->hashes || list->hashCapacity <= 0) return;
    int mask = list->hashCapacity - 1;
    int idx = (int)(h & (unsigned long long)mask);
    while (list->hashes[idx] != 0) idx = (idx + 1) & mask;
    list->hashes[idx] = h;
}

FileList* createFileList() {
    FileList *list = (FileList*)malloc(sizeof(FileList));
    if (!list) return NULL;

    list->capacity = 128;
    list->count = 0;
    list->totalSize = 0;
    list->files = (FileInfo*)malloc(sizeof(FileInfo) * list->capacity);
    list->hashes = (unsigned long long *)calloc(512, sizeof(unsigned long long));
    list->hashCapacity = list->hashes ? 512 : 0;

    if (!list->files) {
        if (list->hashes) free(list->hashes);
        free(list);
        return NULL;
    }

    return list;
}

void freeFileList(FileList *list) {
    if (list) {
        if (list->files) free(list->files);
        if (list->hashes) free(list->hashes);
        free(list);
    }
}

void addFileToList(FileList *list, const char *path, unsigned long long size) {
    if (!list || !path) return;
    if (whitelistCheck(path, NULL)) return;

    unsigned long long h = hashNormalizedPath(path);
    if (fileListEnsureHashTable(list, (list->count + 1) * 2)) {
        if (fileListContainsHash(list, h)) return;
    }

    if (list->count >= list->capacity) {
        int newCap = list->capacity * 2;
        FileInfo *newFiles = (FileInfo*)realloc(list->files, sizeof(FileInfo) * newCap);
        if (!newFiles) return;
        list->files = newFiles;
        list->capacity = newCap;
    }

    safe_strncpy(list->files[list->count].path, path, sizeof(list->files[list->count].path));
    list->files[list->count].size = size;
    list->files[list->count].selected = 0;
    list->totalSize += size;
    list->count++;
    fileListInsertHash(list, h);
}

void scanPathForPreview(FileList *list, const char *path) {
    if (strchr(path, '*') != NULL) {
        scanPatternForPreview(list, path);
        return;
    }

    SceUID dfd;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    dfd = sceIoDopen(path);
    if (dfd >= 0) {
        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0)
                continue;

            char newPath[1024];
            snprintf(newPath, sizeof(newPath), "%s%s%s", path,
                     (path[strlen(path)-1] == '/') ? "" : "/",
                     dir.d_name);

            if (whitelistCheck(newPath, NULL)) continue;

            if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
                scanPathForPreview(list, newPath);
            } else {
                addFileToList(list, newPath, (unsigned long long)dir.d_stat.st_size);
            }
        }
        sceIoDclose(dfd);
    } else {
        SceIoStat stat;
        if (sceIoGetstat(path, &stat) >= 0) {
            if (!SCE_S_ISDIR(stat.st_mode) && !whitelistCheck(path, NULL)) {
                addFileToList(list, path, (unsigned long long)stat.st_size);
            }
        }
    }
}

int compareFilesByName(const void *a, const void *b) {
    const FileInfo *fileA = (const FileInfo *)a;
    const FileInfo *fileB = (const FileInfo *)b;
    return strcmp(fileA->path, fileB->path);
}

int compareFilesBySize(const void *a, const void *b) {
    const FileInfo *fileA = (const FileInfo *)a;
    const FileInfo *fileB = (const FileInfo *)b;
    if (fileA->size > fileB->size) return -1;
    if (fileA->size < fileB->size) return 1;
    return 0;
}

void sortFileList(FileList *list, SortMode sortMode) {
    if (!list || list->count <= 1) return;

    switch (sortMode) {
        case SORT_BY_NAME:
            qsort(list->files, list->count, sizeof(FileInfo), compareFilesByName);
            break;
        case SORT_BY_SIZE:
            qsort(list->files, list->count, sizeof(FileInfo), compareFilesBySize);
            break;
    }
}

int matchesFileFilter(const char *filename, const char *filter) {
    if (!filter || strlen(filter) == 0) return 1;
    if (!filename) return 0;

    if (strcasecmp(filter, "dmp") == 0) {
        if (safetyIsDumpFileName(filename)) return 1;
    }

    const char *ext = strrchr(filename, '.');
    if (!ext) return 0;

    return strcasecmp(ext + 1, filter) == 0;
}

int matchesFileSearch(const char *path, const char *searchQuery) {
    if (!searchQuery || searchQuery[0] == '\0') return 1;
    if (!path) return 0;

    size_t qLen = strlen(searchQuery);
    size_t pLen = strlen(path);
    if (qLen > pLen) return 0;

    for (size_t i = 0; i <= pLen - qLen; i++) {
        size_t j = 0;
        while (j < qLen && tolower((unsigned char)path[i + j]) == tolower((unsigned char)searchQuery[j])) {
            j++;
        }
        if (j == qLen) return 1;
    }
    return 0;
}

void filterAndSortFileList(FileList *list, SortMode sortMode, const char *fileFilter, unsigned long long *totalVisibleSize) {
    if (!list) return;

    sortFileList(list, sortMode);

    if (totalVisibleSize) {
        *totalVisibleSize = 0;
        for (int i = 0; i < list->count; i++) {
            const char *filename = strrchr(list->files[i].path, '/');
            if (filename) filename++;
            else filename = list->files[i].path;

            if (matchesFileFilter(filename, fileFilter) && matchesFileSearch(list->files[i].path, g_bgSearchQuery)) {
                *totalVisibleSize += list->files[i].size;
            }
        }
    }
}

int deleteSingleFileFromList(FileList *list, int index) {
    if (!list || index < 0 || index >= list->count) {
        return 0;
    }

    sessionLogBegin("Single File Delete", isDryRunEnabled());
    safetySetUserConfirmed(1);
    int q = 0;
    unsigned long long removedSize = list->files[index].size;
    int ok = safeRemoveOrQuarantineFile(list->files[index].path, removedSize, NULL, 0, 1, &q);
    safetySetUserConfirmed(0);
    sessionLogEnd(ok ? 1 : 0, q ? 1 : 0, ok ? 0 : 1, 0, ok ? removedSize : 0);

    if (ok) {
        if (!isDryRunEnabled()) {
            for (int i = index; i < list->count - 1; i++) {
                list->files[i] = list->files[i + 1];
            }
            list->count--;
            list->totalSize -= removedSize;
            invalidateSpaceCache();
            historyAppend(q ? "Quarantine File" : "Single File Delete", 1, 0, 0, removedSize);
        }
        return 1;
    }

    return 0;
}

static int appListContains(char **apps, int count, const char *id) {
    for (int i = 0; i < count; i++) {
        if (strcasecmp(apps[i], id) == 0) return 1;
    }
    return 0;
}

void getInstalledAppsList(char ***apps, int *count) {
    *count = 0;
    *apps = NULL;

    const char *appRoots[] = {"ux0:app/", "uma0:app/", "imc0:app/", "ur0:app/"};

    for (size_t r = 0; r < sizeof(appRoots) / sizeof(appRoots[0]); r++) {
        SceUID dfd = sceIoDopen(appRoots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));

        while (sceIoDread(dfd, &dir) > 0) {
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyIsValidTitleId(dir.d_name)) continue;
            if (appListContains(*apps, *count, dir.d_name)) continue;

            (*count)++;
            char **next = (char **)realloc(*apps, *count * sizeof(char *));
            if (!next) {
                (*count)--;
                break;
            }
            *apps = next;
            (*apps)[*count - 1] = strdup(dir.d_name);
            if (!(*apps)[*count - 1]) (*count)--;
        }

        sceIoDclose(dfd);
    }
}

int isAppBinaryInstalled(const char *titleId) {
    char path[MAX_PATH_LENGTH];
    SceIoStat stat;

    if (!safetyIsValidTitleId(titleId)) return 0;

    const char *checkTemplates[] = {
        "ux0:app/%s",
        "ur0:app/%s",
        "uma0:app/%s",
        "imc0:app/%s",
        "vs0:app/%s",
        "pd0:app/%s",
        "gro0:app/%s",
        "grw0:app/%s"
    };

    for (size_t i = 0; i < sizeof(checkTemplates) / sizeof(checkTemplates[0]); i++) {
        safe_snprintf(path, sizeof(path), checkTemplates[i], titleId);
        if (sceIoGetstat(path, &stat) >= 0) return 1;
    }

    return 0;
}

int hasAppMetaBubble(const char *titleId) {
    char path[MAX_PATH_LENGTH];
    SceIoStat stat;

    if (!safetyIsValidTitleId(titleId)) return 0;

    const char *metaTemplates[] = {
        "ux0:appmeta/%s",
        "ur0:appmeta/%s",
        "uma0:appmeta/%s",
        "imc0:appmeta/%s"
    };

    for (size_t i = 0; i < sizeof(metaTemplates) / sizeof(metaTemplates[0]); i++) {
        safe_snprintf(path, sizeof(path), metaTemplates[i], titleId);
        if (sceIoGetstat(path, &stat) >= 0) return 1;
    }

    return 0;
}

int isAppInstalled(const char *title_id) {
    return isTitleIdInstalled(title_id);
}

int isTitleIdInstalled(const char *titleId) {
    if (isAppBinaryInstalled(titleId)) return 1;
    if (hasAppMetaBubble(titleId)) return 1;
    return 0;
}

int isOlderThanDays(const SceDateTime *mtime, int days) {
    SceDateTime now;
    getCurrentTime(&now);

    SceRtcTick nowTicks, modTicks;
    sceRtcGetTick(&now, &nowTicks);
    sceRtcGetTick(mtime, &modTicks);

    SceRtcTick thresholdTicks;
    sceRtcTickAddDays(&thresholdTicks, &modTicks, days);

    return sceRtcCompareTick(&nowTicks, &thresholdTicks) >= 0;
}

unsigned long long findOrphanedDataDirectories() {
    unsigned long long freed = 0;
    const char *dataRoots[] = {"ux0:data/", "uma0:data/", "imc0:data/"};

    for (size_t root = 0; root < sizeof(dataRoots) / sizeof(dataRoots[0]); root++) {
        if (!isPathVolumeMounted(dataRoots[root])) continue;
        SceUID dfd = sceIoDopen(dataRoots[root]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

            char dirName[MAX_FILENAME_LENGTH];
            safe_strncpy(dirName, dir.d_name, sizeof(dirName));

            if (isSystemDataDirName(dirName)) continue;
            if (whitelistCheck(NULL, dirName)) continue;

            if (safetyIsValidTitleId(dirName) && !isTitleIdInstalled(dirName)) {
                char fullPath[512];
                snprintf(fullPath, sizeof(fullPath), "%s%s", dataRoots[root], dirName);
                if (whitelistCheck(fullPath, dirName)) continue;

                SceIoStat stat;
                if (sceIoGetstat(fullPath, &stat) >= 0 && isOlderThanDays(&stat.st_mtime, 30)) {
                    int qDir = 0;
                    unsigned long long dirSize = calculateTempSizeRecursive(fullPath);
                    if (safeRemoveOrQuarantineDir(fullPath, dirSize, dirName, 1, &qDir)) {
                        freed += dirSize;
                    } else {
                        freed += deleteRecursiveInternal(fullPath, 1, dirName, 1);
                    }
                }
            }
        }
        sceIoDclose(dfd);
    }

    if (cleanOrphanedData) {
        const char *reRoots[] = {"ux0:rePatch/", "ux0:reAddcont/"};
        for (size_t root = 0; root < sizeof(reRoots) / sizeof(reRoots[0]); root++) {
            SceUID dfd = sceIoDopen(reRoots[root]);
            if (dfd < 0) continue;
            SceIoDirent dir;
            memset(&dir, 0, sizeof(dir));
            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (safetyIsValidTitleId(dir.d_name) && !isTitleIdInstalled(dir.d_name) && isOlderThanDays(&dir.d_stat.st_mtime, 30)) {
                    char fullPath[MAX_PATH_LENGTH];
                    safe_snprintf(fullPath, sizeof(fullPath), "%s%s", reRoots[root], dir.d_name);
                    if (!whitelistCheck(fullPath, dir.d_name)) {
                        int qDir = 0;
                        unsigned long long dirSize = calculateTempSizeRecursive(fullPath);
                        if (safeRemoveOrQuarantineDir(fullPath, dirSize, dir.d_name, 1, &qDir)) {
                            freed += dirSize;
                        } else {
                            freed += deleteRecursiveInternal(fullPath, 1, dir.d_name, 1);
                        }
                    }
                }
            }
            sceIoDclose(dfd);
        }
    }
    return freed;
}

unsigned long long calculateOrphanedDataSize() {
    unsigned long long total = 0;
    if (!cleanOrphanedData) return 0;

    const char *dataRoots[] = {"ux0:data/", "uma0:data/", "imc0:data/"};

    for (size_t root = 0; root < sizeof(dataRoots) / sizeof(dataRoots[0]); root++) {
        if (!isPathVolumeMounted(dataRoots[root])) continue;
        SceUID dfd = sceIoDopen(dataRoots[root]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));

        while (sceIoDread(dfd, &dir) > 0) {
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

            char dirName[MAX_FILENAME_LENGTH];
            safe_strncpy(dirName, dir.d_name, sizeof(dirName));

            if (isSystemDataDirName(dirName)) continue;
            if (whitelistCheck(NULL, dirName)) continue;

            if (safetyIsValidTitleId(dirName) && !isTitleIdInstalled(dirName)) {
                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "%s%s", dataRoots[root], dirName);
                if (whitelistCheck(fullPath, dirName)) continue;

                SceIoStat stat;
                if (sceIoGetstat(fullPath, &stat) < 0) continue;
                if (!isOlderThanDays(&stat.st_mtime, 30)) continue;

                total += calculateTempSizeRecursive(fullPath);
            }
        }
        sceIoDclose(dfd);
    }

    if (cleanOrphanedData) {
        const char *reRoots[] = {"ux0:rePatch/", "ux0:reAddcont/"};
        for (size_t root = 0; root < sizeof(reRoots) / sizeof(reRoots[0]); root++) {
            SceUID dfd = sceIoDopen(reRoots[root]);
            if (dfd < 0) continue;
            SceIoDirent dir;
            memset(&dir, 0, sizeof(dir));
            while (sceIoDread(dfd, &dir) > 0) {
                if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (safetyIsValidTitleId(dir.d_name) && !isTitleIdInstalled(dir.d_name) && isOlderThanDays(&dir.d_stat.st_mtime, 30)) {
                    char fullPath[MAX_PATH_LENGTH];
                    safe_snprintf(fullPath, sizeof(fullPath), "%s%s", reRoots[root], dir.d_name);
                    if (!whitelistCheck(fullPath, dir.d_name)) {
                        total += calculateTempSizeRecursive(fullPath);
                    }
                }
            }
            sceIoDclose(dfd);
        }
    }

    return total;
}

unsigned long long calculateOrphanedLicenseDirsSize() {
    unsigned long long total = 0;
    if (!cleanOrphanedData) return 0;

    SceUID dfd = sceIoDopen("ux0:license/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        if (strlen(dir.d_name) != 16 || isTitleIdInstalled(dir.d_name + 7)) continue;
        if (!isOlderThanDays(&dir.d_stat.st_mtime, 30)) continue;

        char fullPath[MAX_PATH_LENGTH];
        safe_snprintf(fullPath, sizeof(fullPath), "ux0:license/%s", dir.d_name);
        if (!whitelistCheck(fullPath, dir.d_name + 7)) {
            total += calculateTempSizeRecursive(fullPath);
        }
    }
    sceIoDclose(dfd);

    return total;
}

unsigned long long calculateOrphanedPatchDirsSize() {
    unsigned long long total = 0;
    if (!cleanOrphanedData) return 0;

    SceUID dfd = sceIoDopen("ux0:patch/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        if (!safetyIsValidTitleId(dir.d_name) || isTitleIdInstalled(dir.d_name)) continue;
        if (!isOlderThanDays(&dir.d_stat.st_mtime, 30)) continue;

        char fullPath[MAX_PATH_LENGTH];
        safe_snprintf(fullPath, sizeof(fullPath), "ux0:patch/%s", dir.d_name);
        if (!whitelistCheck(fullPath, dir.d_name)) {
            total += calculateTempSizeRecursive(fullPath);
        }
    }
    sceIoDclose(dfd);

    return total;
}

unsigned long long findOrphanedLicenseDirectories() {
    unsigned long long freed = 0;
    SceUID dfd = sceIoDopen("ux0:license/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

        char dirName[MAX_FILENAME_LENGTH];
        safe_strncpy(dirName, dir.d_name, sizeof(dirName));

        if (strlen(dirName) == 16 && !isTitleIdInstalled(dirName + 7)) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "ux0:license/%s", dirName);
            if (whitelistCheck(fullPath, dirName + 7)) continue;

            SceIoStat stat;
            if (sceIoGetstat(fullPath, &stat) >= 0 && isOlderThanDays(&stat.st_mtime, 30)) {
                freed += deleteRecursiveInternal(fullPath, 1, dirName + 7, 1);
            }
        }
    }
    sceIoDclose(dfd);
    return freed;
}

unsigned long long findOrphanedPatchDirectories() {
    unsigned long long freed = 0;
    SceUID dfd = sceIoDopen("ux0:patch/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

        char dirName[MAX_FILENAME_LENGTH];
        safe_strncpy(dirName, dir.d_name, sizeof(dirName));

        if (safetyIsValidTitleId(dirName) && !isTitleIdInstalled(dirName)) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "ux0:patch/%s", dirName);
            if (whitelistCheck(fullPath, dirName)) continue;

            SceIoStat stat;
            if (sceIoGetstat(fullPath, &stat) >= 0 && isOlderThanDays(&stat.st_mtime, 30)) {
                freed += deleteRecursiveInternal(fullPath, 1, dirName, 1);
            }
        }
    }
    sceIoDclose(dfd);
    return freed;
}

int isSystemDataDirName(const char *dirName) {
    if (!dirName || dirName[0] == '\0') return 0;
    static const char *KNOWN_DIRS[] = {
        "Adrenaline", "AutoPlugin", "AUTOPLUGIN2", "browser", "RetroFlow",
        "VitaDB", "PSVitaDB", "henkaku", "moonlight", "PSP2SHELL", "PSVshell",
        "RetroArch", "VitaShell", "savemgr", "vitacheat", "rinCheat",
        "webkit", "net", "pkg", "PSV_Cleaner", "logs", "cache", "temp",
        "EasyVPK", "DAEMON", "VitaGrafix", "ONEMenu", "pcsx_rearmed",
        "mgba", "flycast", "vitaquake", "DaedalusX64", "melonDS", "PPSSPP",
        "scummvm", "iTLS", "DE", "VHBB", "EMU4VITA", "EMU4VITAPLUS",
        "shellbat", "switchuser", "custom_themes", "VitaBackup", "VitaDeploy",
        "NoNpDrm", "reF00D", "0syscall6", "kubridge", "fd_fix", "gtasa",
        "gtavc", "gta3", "maxpayne", "bully", "devilutionx", "openmw",
        "chocolate-doom", "vdb_vpk", "pkgi", "pkgj", "theme", "font", "activity"
    };
    for (size_t i = 0; i < sizeof(KNOWN_DIRS) / sizeof(KNOWN_DIRS[0]); i++) {
        if (strcasecmp(dirName, KNOWN_DIRS[i]) == 0) return 1;
    }
    return 0;
}

void scanFilesForPreview(FileList *list) {
    if (!list) return;

    for (size_t i = 0; i < TEMP_PATHS_COUNT; i++) {
        if (isEmergencyStopRequested()) break;

        if (!shouldCleanPath(TEMP_PATHS[i])) {
            continue;
        }

        scanPathForPreview(list, TEMP_PATHS[i]);
    }

    const char* dumpSearchPaths[] = {
        "ux0:data/",
        "ux0:temp/",
        "ux0:cache/",
        "ux0:log/",
        "ur0:data/",
        "ur0:temp/",
        "uma0:data/",
        "uma0:temp/",
        "imc0:data/",
        "imc0:temp/"
    };

    for (size_t path = 0; path < sizeof(dumpSearchPaths) / sizeof(dumpSearchPaths[0]) && cleanCrashDumps; path++) {
        if (isEmergencyStopRequested()) break;
        if (!isPathVolumeMounted(dumpSearchPaths[path])) continue;
        SceUID dfd = sceIoDopen(dumpSearchPaths[path]);
        if (dfd >= 0) {
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (!safetyIsDumpFileName(dir.d_name)) continue;

                char fullPath[512];
                snprintf(fullPath, sizeof(fullPath), "%s%s", dumpSearchPaths[path], dir.d_name);
                addFileToList(list, fullPath, (unsigned long long)dir.d_stat.st_size);
            }
            sceIoDclose(dfd);
        }
    }

    if (!excludeVpkFiles) {
        const char *vpkRoots[] = {"ux0:/", "uma0:/", "imc0:/"};
        for (size_t r = 0; r < sizeof(vpkRoots) / sizeof(vpkRoots[0]); r++) {
            if (!isPathVolumeMounted(vpkRoots[r])) continue;
            SceUID vpkDfd = sceIoDopen(vpkRoots[r]);
            if (vpkDfd >= 0) {
                SceIoDirent vpkDir;
                memset(&vpkDir, 0, sizeof(SceIoDirent));

                while (sceIoDread(vpkDfd, &vpkDir) > 0) {
                    if (SCE_S_ISDIR(vpkDir.d_stat.st_mode)) continue;

                    char* filename = vpkDir.d_name;
                    int len = (int)strlen(filename);
                    if (len > 4 && (strcasecmp(filename + len - 4, ".vpk") == 0 || strcasecmp(filename + len - 4, ".pkg") == 0)) {
                        char fullPath[512];
                        snprintf(fullPath, sizeof(fullPath), "%s%s", vpkRoots[r], filename);
                        addFileToList(list, fullPath, (unsigned long long)vpkDir.d_stat.st_size);
                    }
                }
                sceIoDclose(vpkDfd);
            }
        }
    }

    if (cleanAllAppsTempFiles) {
        char **apps = NULL;
        int appCount = 0;
        getAllCleanableAppTargets(&apps, &appCount);

        if (apps) {
            for (int i = 0; i < appCount; i++) {
                if (!isEmergencyStopRequested()) {
                    scanAppTempFilesForPreview(list, apps[i]);
                }
                free(apps[i]);
            }
            free(apps);
        }
    }

    if (cleanOrphanedData) {
        const char *dataRoots[] = {"ux0:data/", "uma0:data/", "imc0:data/"};
        for (size_t r = 0; r < sizeof(dataRoots) / sizeof(dataRoots[0]); r++) {
            if (!isPathVolumeMounted(dataRoots[r])) continue;
            SceUID dfd = sceIoDopen(dataRoots[r]);
            if (dfd < 0) continue;

            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (isSystemDataDirName(dir.d_name)) continue;
                if (!safetyIsValidTitleId(dir.d_name) || isTitleIdInstalled(dir.d_name)) continue;

                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "%s%s", dataRoots[r], dir.d_name);
                if (whitelistCheck(fullPath, dir.d_name)) continue;

                SceIoStat stat;
                if (sceIoGetstat(fullPath, &stat) < 0) continue;
                if (!isOlderThanDays(&stat.st_mtime, 30)) continue;

                scanPathForPreview(list, fullPath);
            }
            sceIoDclose(dfd);
        }
    }

    if (cleanOrphanedDLC) {
        SceUID dfd = sceIoDopen("ux0:addcont/");
        if (dfd >= 0) {
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (!safetyIsValidTitleId(dir.d_name) || isTitleIdInstalled(dir.d_name)) continue;
                if (!isOlderThanDays(&dir.d_stat.st_mtime, 30)) continue;

                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "ux0:addcont/%s", dir.d_name);
                if (!whitelistCheck(fullPath, dir.d_name)) {
                    scanPathForPreview(list, fullPath);
                }
            }
            sceIoDclose(dfd);
        }
    }

    if (cleanOrphanedDLC) {
        SceUID dfd = sceIoDopen("ux0:license/");
        if (dfd >= 0) {
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

                char *filename = dir.d_name;
                int len = (int)strlen(filename);
                if (len <= 4 || strcasecmp(filename + len - 4, ".rif") != 0) continue;

                int isOrphaned = 0;
                if (len == 20) {
                    char titleId[10] = {0};
                    memcpy(titleId, filename, 9);
                    titleId[9] = '\0';
                    if (!isTitleIdInstalled(titleId)) isOrphaned = 1;
                } else if (len == 16 && isOlderThanDays(&dir.d_stat.st_mtime, 60)) {
                    isOrphaned = 1;
                }

                if (isOrphaned) {
                    char fullPath[MAX_PATH_LENGTH];
                    safe_snprintf(fullPath, sizeof(fullPath), "ux0:license/%s", filename);
                    addFileToList(list, fullPath, (unsigned long long)dir.d_stat.st_size);
                }
            }
            sceIoDclose(dfd);
        }
    }

    if (cleanOrphanedData) {
        SceUID dfd = sceIoDopen("ux0:license/");
        if (dfd >= 0) {
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (strlen(dir.d_name) != 16 || isTitleIdInstalled(dir.d_name + 7)) continue;
                if (!isOlderThanDays(&dir.d_stat.st_mtime, 30)) continue;

                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "ux0:license/%s", dir.d_name);
                scanPathForPreview(list, fullPath);
            }
            sceIoDclose(dfd);
        }

        dfd = sceIoDopen("ux0:patch/");
        if (dfd >= 0) {
            SceIoDirent dir;
            memset(&dir, 0, sizeof(SceIoDirent));

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
                if (!safetyIsValidTitleId(dir.d_name) || isTitleIdInstalled(dir.d_name)) continue;
                if (!isOlderThanDays(&dir.d_stat.st_mtime, 30)) continue;

                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "ux0:patch/%s", dir.d_name);
                scanPathForPreview(list, fullPath);
            }
            sceIoDclose(dfd);
        }
    }
}

int isTempFileExtension(const char *filename) {
    if (!filename || filename[0] == '\0') return 0;

    if (safetyIsDumpFileName(filename)) return 1;

    static const char *EXACT_TEMP_NAMES[] = {
        "temp", "tmp", "cache.db", "log.txt", "debug.log", "error.log", "thumbs.db"
    };
    for (size_t i = 0; i < sizeof(EXACT_TEMP_NAMES) / sizeof(EXACT_TEMP_NAMES[0]); i++) {
        if (strcasecmp(filename, EXACT_TEMP_NAMES[i]) == 0) return 1;
    }

    const char *dot = strrchr(filename, '.');
    if (!dot || dot == filename) return 0;

    static const char *TEMP_EXTS[] = {
        ".tmp", ".temp", ".log", ".cache", ".bak", ".old", ".swp", ".dmp", ".part"
    };
    for (size_t i = 0; i < sizeof(TEMP_EXTS) / sizeof(TEMP_EXTS[0]); i++) {
        if (strcasecmp(dot, TEMP_EXTS[i]) == 0) return 1;
    }

    return 0;
}

static const char *UNIVERSAL_TEMP_SUBDIRS[] = {
    "cache", "caches", "temp", "tmp", "logs", "log",
    "shader_cache", "shadercache", "shaderlog",
    "crash", "dumps", "crash_dumps", ".cache", ".thumbnails"
};

static int isUniversalTempDirName(const char *name) {
    if (!name || name[0] == '\0') return 0;
    for (size_t i = 0; i < sizeof(UNIVERSAL_TEMP_SUBDIRS) / sizeof(UNIVERSAL_TEMP_SUBDIRS[0]); i++) {
        if (strcasecmp(name, UNIVERSAL_TEMP_SUBDIRS[i]) == 0) return 1;
    }
    return 0;
}

static int isProtectedAppSubdir(const char *name) {
    if (!name || name[0] == '\0') return 1;
    static const char *SKIP_SUBS[] = {
        "save", "saves", "savedata", "savegame", "savegames",
        "backup", "backups", "sce_sys", "sce_pfs", "quarantine"
    };
    for (size_t i = 0; i < sizeof(SKIP_SUBS) / sizeof(SKIP_SUBS[0]); i++) {
        if (strcasecmp(name, SKIP_SUBS[i]) == 0) return 1;
    }
    return 0;
}

static int isValidTargetName(const char *name) {
    if (!name || name[0] == '\0') return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;
    if (strlen(name) >= 48) return 0;
    if (strcasecmp(name, "PSV_Cleaner") == 0) return 0;
    return 1;
}

void getAllCleanableAppTargets(char ***targets, int *count) {
    getInstalledAppsList(targets, count);

    const char *dataRoots[] = {"ux0:data/", "uma0:data/", "imc0:data/"};
    static const char *SYSTEM_ONLY_DATA[] = {
        "temp", "cache", "logs", "dumps", "crash_dumps", "pkg", "net",
        "webkit", "browser", "theme", "font", "activity", "vdb_vpk", "PSV_Cleaner"
    };

    for (size_t r = 0; r < sizeof(dataRoots) / sizeof(dataRoots[0]); r++) {
        SceUID dfd = sceIoDopen(dataRoots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));
        while (sceIoDread(dfd, &dir) > 0) {
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!isValidTargetName(dir.d_name)) continue;

            int skipSys = 0;
            for (size_t s = 0; s < sizeof(SYSTEM_ONLY_DATA) / sizeof(SYSTEM_ONLY_DATA[0]); s++) {
                if (strcasecmp(dir.d_name, SYSTEM_ONLY_DATA[s]) == 0) {
                    skipSys = 1;
                    break;
                }
            }
            if (skipSys) continue;
            if (safetyIsValidTitleId(dir.d_name) && !isTitleIdInstalled(dir.d_name)) continue;
            if (appListContains(*targets, *count, dir.d_name)) continue;

            (*count)++;
            char **next = (char **)realloc(*targets, *count * sizeof(char *));
            if (!next) {
                (*count)--;
                break;
            }
            *targets = next;
            (*targets)[*count - 1] = strdup(dir.d_name);
            if (!(*targets)[*count - 1]) (*count)--;
        }
        sceIoDclose(dfd);
    }
}

static const char *APP_SCAN_DIRS[] = {
    "ux0:data/%s",
    "uma0:data/%s",
    "imc0:data/%s"
};

static void scanUniversalDirForPreview(FileList *list, const char *dirPath, int depth) {
    if (isEmergencyStopRequested() || depth > 2) return;
    if (whitelistCheck(dirPath, NULL)) return;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));
    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        char child[MAX_PATH_LENGTH];
        safe_snprintf(child, sizeof(child), "%s/%s", dirPath, dir.d_name);
        if (whitelistCheck(child, NULL)) continue;

        if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
            if (isProtectedAppSubdir(dir.d_name)) continue;
            if (isUniversalTempDirName(dir.d_name)) {
                scanPathForPreview(list, child);
            } else if (depth < 2) {
                scanUniversalDirForPreview(list, child, depth + 1);
            }
        } else if (isTempFileExtension(dir.d_name)) {
            addFileToList(list, child, (unsigned long long)dir.d_stat.st_size);
        }
    }
    sceIoDclose(dfd);
}

void scanAppTempFilesForPreview(FileList *list, const char *titleId) {
    if (!list || !isValidTargetName(titleId)) return;
    if (whitelistCheck(NULL, titleId)) return;

    int appDirCount = sizeof(APP_SCAN_DIRS) / sizeof(APP_SCAN_DIRS[0]);
    for (int dirIdx = 0; dirIdx < appDirCount; dirIdx++) {
        char appPath[MAX_PATH_LENGTH];
        safe_snprintf(appPath, sizeof(appPath), APP_SCAN_DIRS[dirIdx], titleId);

        SceIoStat stat;
        if (sceIoGetstat(appPath, &stat) < 0) continue;
        if (!SCE_S_ISDIR(stat.st_mode)) continue;

        scanUniversalDirForPreview(list, appPath, 0);
    }
}

unsigned long long calculateAllAppsTempFilesSize() {
    if (!cleanAllAppsTempFiles) return 0;

    unsigned long long total = 0;
    char **apps = NULL;
    int appCount = 0;
    getAllCleanableAppTargets(&apps, &appCount);

    if (!apps) return 0;

    for (int i = 0; i < appCount; i++) {
        if (!isEmergencyStopRequested()) {
            total += calculateSingleAppTempFilesSize(apps[i]);
        }
        free(apps[i]);
    }
    free(apps);

    return total;
}

unsigned long long cleanAllAppsTempFilesData() {
    if (!cleanAllAppsTempFiles) return 0;

    unsigned long long totalCleaned = 0;
    char **apps = NULL;
    int appCount = 0;
    getAllCleanableAppTargets(&apps, &appCount);

    if (!apps) return 0;

    for (int i = 0; i < appCount; i++) {
        if (!isEmergencyStopRequested()) {
            totalCleaned += cleanSingleAppTempFiles(apps[i]);
        }
        free(apps[i]);
    }
    free(apps);

    return totalCleaned;
}

AppList* createAppList() {
    AppList *list = (AppList*)malloc(sizeof(AppList));
    if (!list) return NULL;

    list->capacity = 50;
    list->count = 0;
    list->apps = (AppInfo*)malloc(sizeof(AppInfo) * list->capacity);

    if (!list->apps) {
        free(list);
        return NULL;
    }

    return list;
}

void freeAppList(AppList *list) {
    if (list) {
        if (list->apps) {
            free(list->apps);
        }
        free(list);
    }
}

static unsigned long long calcUniversalDirTempSize(const char *dirPath, int depth) {
    if (isEmergencyStopRequested() || depth > 2) return 0;
    if (whitelistCheck(dirPath, NULL)) return 0;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return 0;

    unsigned long long total = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));
    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        char child[MAX_PATH_LENGTH];
        safe_snprintf(child, sizeof(child), "%s/%s", dirPath, dir.d_name);
        if (whitelistCheck(child, NULL)) continue;

        if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
            if (isProtectedAppSubdir(dir.d_name)) continue;
            if (isUniversalTempDirName(dir.d_name)) {
                total += calculateTempSizeRecursive(child);
            } else if (depth < 2) {
                total += calcUniversalDirTempSize(child, depth + 1);
            }
        } else if (isTempFileExtension(dir.d_name)) {
            total += (unsigned long long)dir.d_stat.st_size;
        }
    }
    sceIoDclose(dfd);
    return total;
}

unsigned long long calculateSingleAppTempFilesSize(const char *titleId) {
    if (!isValidTargetName(titleId)) return 0;
    if (whitelistCheck(NULL, titleId)) return 0;

    unsigned long long total = 0;
    int appDirCount = sizeof(APP_SCAN_DIRS) / sizeof(APP_SCAN_DIRS[0]);

    for (int dirIdx = 0; dirIdx < appDirCount; dirIdx++) {
        char appPath[MAX_PATH_LENGTH];
        safe_snprintf(appPath, sizeof(appPath), APP_SCAN_DIRS[dirIdx], titleId);

        SceIoStat stat;
        if (sceIoGetstat(appPath, &stat) < 0) continue;
        if (!SCE_S_ISDIR(stat.st_mode)) continue;

        total += calcUniversalDirTempSize(appPath, 0);
    }

    return total;
}

static int compareAppsByName(const void *a, const void *b) {
    const AppInfo *aa = (const AppInfo *)a;
    const AppInfo *ab = (const AppInfo *)b;
    const char *na = aa->appName[0] ? aa->appName : aa->titleId;
    const char *nb = ab->appName[0] ? ab->appName : ab->titleId;
    return strcasecmp(na, nb);
}

static int compareAppsBySize(const void *a, const void *b) {
    const AppInfo *aa = (const AppInfo *)a;
    const AppInfo *ab = (const AppInfo *)b;
    if (aa->tempSize > ab->tempSize) return -1;
    if (aa->tempSize < ab->tempSize) return 1;
    return compareAppsByName(a, b);
}

void sortAppList(AppList *list, SortMode sortMode) {
    if (!list || list->count <= 1) return;
    if (sortMode == SORT_BY_SIZE) {
        qsort(list->apps, (size_t)list->count, sizeof(AppInfo), compareAppsBySize);
    } else {
        qsort(list->apps, (size_t)list->count, sizeof(AppInfo), compareAppsByName);
    }
}

void populateAppListWithSizes(AppList *list) {
    if (!list) return;

    char **apps = NULL;
    int appCount = 0;
    getAllCleanableAppTargets(&apps, &appCount);

    if (!apps) return;

    list->count = 0;

    for (int i = 0; i < appCount; i++) {
        if (list->count >= list->capacity) {
            int newCap = list->capacity * 2;
            AppInfo *newApps = (AppInfo*)realloc(list->apps, sizeof(AppInfo) * newCap);
            if (!newApps) {
                free(apps[i]);
                continue;
            }
            list->apps = newApps;
            list->capacity = newCap;
        }

        AppInfo *dst = &list->apps[list->count];
        memset(dst, 0, sizeof(*dst));
        safe_strncpy(dst->titleId, apps[i], sizeof(dst->titleId));
        if (safetyIsValidTitleId(apps[i])) {
            resolveTitleName(apps[i], dst->appName, sizeof(dst->appName));
            dst->isDataPort = 0;
        } else {
            safe_strncpy(dst->appName, apps[i], sizeof(dst->appName));
            dst->isDataPort = 1;
        }
        dst->tempSize = calculateSingleAppTempFilesSize(apps[i]);
        list->count++;

        free(apps[i]);
    }
    free(apps);

    sortAppList(list, SORT_BY_SIZE);
}

static unsigned long long cleanUniversalDirTemps(const char *dirPath, const char *titleId, int depth) {
    if (isEmergencyStopRequested() || depth > 2) return 0;
    if (whitelistCheck(dirPath, titleId)) return 0;

    DirEntries entries;
    memset(&entries, 0, sizeof(entries));
    if (!collectDirEntries(dirPath, &entries)) return 0;

    unsigned long long freed = 0;
    for (int i = 0; i < entries.count; i++) {
        if (isEmergencyStopRequested()) {
            free(entries.items[i].name);
            continue;
        }

        char child[MAX_PATH_LENGTH];
        safe_snprintf(child, sizeof(child), "%s/%s", dirPath, entries.items[i].name);

        if (!whitelistCheck(child, titleId)) {
            if (entries.items[i].isDir) {
                if (!isProtectedAppSubdir(entries.items[i].name)) {
                    if (isUniversalTempDirName(entries.items[i].name)) {
                        freed += deleteRecursiveInternal(child, 0, titleId, 0);
                    } else if (depth < 2) {
                        freed += cleanUniversalDirTemps(child, titleId, depth + 1);
                    }
                }
            } else if (isTempFileExtension(entries.items[i].name)) {
                int q = 0;
                if (safeRemoveOrQuarantineFile(child, entries.items[i].size, titleId, 0, 0, &q)) {
                    freed += entries.items[i].size;
                }
            }
        }
        free(entries.items[i].name);
    }
    if (entries.items) free(entries.items);
    return freed;
}

unsigned long long cleanSingleAppTempFiles(const char *titleId) {
    if (!isValidTargetName(titleId)) return 0;
    if (whitelistCheck(NULL, titleId)) return 0;

    unsigned long long totalCleaned = 0;
    int appDirCount = sizeof(APP_SCAN_DIRS) / sizeof(APP_SCAN_DIRS[0]);

    sessionLogBegin("Per-App Clean", isDryRunEnabled());

    for (int dirIdx = 0; dirIdx < appDirCount; dirIdx++) {
        if (isEmergencyStopRequested()) break;

        char appPath[MAX_PATH_LENGTH];
        safe_snprintf(appPath, sizeof(appPath), APP_SCAN_DIRS[dirIdx], titleId);

        SceIoStat stat;
        if (sceIoGetstat(appPath, &stat) < 0) continue;
        if (!SCE_S_ISDIR(stat.st_mode)) continue;

        totalCleaned += cleanUniversalDirTemps(appPath, titleId, 0);
    }

    sessionLogEnd(getDeletedFilesCount(), getQuarantinedFilesCount(), 0, 0, totalCleaned);
    g_bgQuarantinedCount = getQuarantinedFilesCount();
    g_bgDryRunWasActive = isDryRunEnabled();
    return totalCleaned;
}

unsigned long long calculateOrphanedDLCDataSize() {
    unsigned long long total = 0;
    if (!cleanOrphanedDLC) return 0;

    SceUID dfd = sceIoDopen("ux0:addcont/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

        char dirName[MAX_FILENAME_LENGTH];
        safe_strncpy(dirName, dir.d_name, sizeof(dirName));

        if (safetyIsValidTitleId(dirName) && !isTitleIdInstalled(dirName) && isOlderThanDays(&dir.d_stat.st_mtime, 30)) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "ux0:addcont/%s", dirName);
            if (!whitelistCheck(fullPath, dirName)) {
                total += calculateTempSizeRecursive(fullPath);
            }
        }
    }
    sceIoDclose(dfd);

    return total;
}

unsigned long long findOrphanedDLCData() {
    unsigned long long freed = 0;
    if (!cleanOrphanedDLC) return 0;

    SceUID dfd = sceIoDopen("ux0:addcont/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

        char dirName[MAX_FILENAME_LENGTH];
        safe_strncpy(dirName, dir.d_name, sizeof(dirName));

        if (safetyIsValidTitleId(dirName) && !isTitleIdInstalled(dirName) && isOlderThanDays(&dir.d_stat.st_mtime, 30)) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "ux0:addcont/%s", dirName);
            if (!whitelistCheck(fullPath, dirName)) {
                freed += deleteRecursiveInternal(fullPath, 1, dirName, 1);
            }
        }
    }
    sceIoDclose(dfd);
    return freed;
}

unsigned long long calculateOrphanedAddcontSize() {
    unsigned long long total = 0;
    if (!cleanOrphanedDLC) return 0;

    const char *roots[] = {"uma0:addcont/", "imc0:addcont/"};
    for (size_t r = 0; r < sizeof(roots) / sizeof(roots[0]); r++) {
        if (!isPathVolumeMounted(roots[r])) continue;
        SceUID dfd = sceIoDopen(roots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));

        while (sceIoDread(dfd, &dir) > 0) {
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (safetyIsValidTitleId(dir.d_name) && !isTitleIdInstalled(dir.d_name) && isOlderThanDays(&dir.d_stat.st_mtime, 30)) {
                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "%s%s", roots[r], dir.d_name);
                if (!whitelistCheck(fullPath, dir.d_name)) {
                    total += calculateTempSizeRecursive(fullPath);
                }
            }
        }
        sceIoDclose(dfd);
    }

    return total;
}

unsigned long long findOrphanedAddcont() {
    unsigned long long freed = 0;
    if (!cleanOrphanedDLC) return 0;

    const char *roots[] = {"uma0:addcont/", "imc0:addcont/"};
    for (size_t r = 0; r < sizeof(roots) / sizeof(roots[0]); r++) {
        if (!isPathVolumeMounted(roots[r])) continue;
        SceUID dfd = sceIoDopen(roots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

            if (safetyIsValidTitleId(dir.d_name) && !isTitleIdInstalled(dir.d_name) && isOlderThanDays(&dir.d_stat.st_mtime, 30)) {
                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "%s%s", roots[r], dir.d_name);
                if (!whitelistCheck(fullPath, dir.d_name)) {
                    freed += deleteRecursiveInternal(fullPath, 1, dir.d_name, 1);
                }
            }
        }
        sceIoDclose(dfd);
    }
    return freed;
}

unsigned long long calculateOrphanedLicenseFilesSize() {
    unsigned long long total = 0;
    if (!cleanOrphanedDLC) return 0;

    SceUID dfd = sceIoDopen("ux0:license/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

        char* filename = dir.d_name;
        int len = (int)strlen(filename);

        if (len > 4 && strcasecmp(filename + len - 4, ".rif") == 0) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "ux0:license/%s", filename);
            if (whitelistCheck(fullPath, NULL)) continue;

            int isOrphaned = 0;

            if (len == 20) {
                char titleId[10] = {0};
                memcpy(titleId, filename, 9);
                titleId[9] = '\0';
                if (!isTitleIdInstalled(titleId)) {
                    isOrphaned = 1;
                }
            } else if (len == 16 && isOlderThanDays(&dir.d_stat.st_mtime, 60)) {
                isOrphaned = 1;
            }

            if (isOrphaned) {
                total += (unsigned long long)dir.d_stat.st_size;
            }
        }
    }
    sceIoDclose(dfd);

    return total;
}

unsigned long long findOrphanedLicenseFiles() {
    unsigned long long freed = 0;
    SceUID dfd = sceIoDopen("ux0:license/");
    if (dfd < 0) return 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(SceIoDirent));

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        char* filename = dir.d_name;
        int len = (int)strlen(filename);

        if (len > 4 && strcasecmp(filename + len - 4, ".rif") == 0) {
            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "ux0:license/%s", filename);
            if (whitelistCheck(fullPath, NULL)) continue;

            int isOrphaned = 0;
            char titleId[10] = {0};

            if (len == 20) {
                memcpy(titleId, filename, 9);
                titleId[9] = '\0';
                if (!isTitleIdInstalled(titleId)) {
                    isOrphaned = 1;
                }
            } else if (len == 16 && isOlderThanDays(&dir.d_stat.st_mtime, 60)) {
                isOrphaned = 1;
            }

            if (isOrphaned) {
                int q = 0;
                if (safeRemoveOrQuarantineFile(fullPath, (unsigned long long)dir.d_stat.st_size,
                                               titleId[0] ? titleId : NULL, 1, 1, &q)) {
                    freed += (unsigned long long)dir.d_stat.st_size;
                }
            }
        }
    }
    sceIoDclose(dfd);
    return freed;
}

unsigned long long calculateEmptyLiveareaBubblesSize() {
    return 0;
}

unsigned long long removeEmptyLiveareaBubbles() {
    if (!cleanEmptyLiveareaBubbles) return 0;

    const char* bubbleDirs[] = {
        "ux0:app/",
        "ux0:patch/",
        "ux0:addcont/"
    };
    int bubbleDirCount = sizeof(bubbleDirs) / sizeof(bubbleDirs[0]);

    for (int d = 0; d < bubbleDirCount; d++) {
        if (isEmergencyStopRequested()) break;
        SceUID dfd = sceIoDopen(bubbleDirs[d]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;

            char dirName[MAX_FILENAME_LENGTH];
            safe_strncpy(dirName, dir.d_name, sizeof(dirName));

            if (safetyIsValidTitleId(dirName) && !isTitleIdInstalled(dirName)) {
                char fullPath[MAX_PATH_LENGTH];
                safe_snprintf(fullPath, sizeof(fullPath), "%s%s", bubbleDirs[d], dirName);
                if (whitelistCheck(fullPath, dirName) || !safetyCanRemoveDir(fullPath)) continue;

                SceUID subDfd = sceIoDopen(fullPath);
                if (subDfd >= 0) {
                    int hasContent = 0;
                    SceIoDirent subDir;
                    memset(&subDir, 0, sizeof(SceIoDirent));

                    while (sceIoDread(subDfd, &subDir) > 0) {
                        if (strcmp(subDir.d_name, ".") != 0 && strcmp(subDir.d_name, "..") != 0) {
                            hasContent = 1;
                            break;
                        }
                    }
                    sceIoDclose(subDfd);

                    if (!hasContent) {
                        if (isDryRunEnabled()) {
                            incrementDeletedFilesCount();
                            sessionLogEntry("DRY-RUN_DIR", fullPath, 0, "empty bubble dir");
                        } else if (sceIoRmdir(fullPath) >= 0) {
                            incrementDeletedFilesCount();
                            sessionLogEntry("RMDIR", fullPath, 0, "empty bubble dir");
                        }
                    }
                }
            }
        }
        sceIoDclose(dfd);
    }
    return 0;
}

unsigned long long cleanEmptyTempAndDataDirs() {
    if (!cleanEmptyDirs) return 0;

    const char *scanRoots[] = {
        "ux0:temp/", "ux0:cache/", "ux0:data/temp/",
        "uma0:temp/", "uma0:cache/", "imc0:temp/", "imc0:cache/"
    };

    for (size_t r = 0; r < sizeof(scanRoots) / sizeof(scanRoots[0]); r++) {
        if (isEmergencyStopRequested()) break;
        SceUID dfd = sceIoDopen(scanRoots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(SceIoDirent));
        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

            char fullPath[MAX_PATH_LENGTH];
            safe_snprintf(fullPath, sizeof(fullPath), "%s%s", scanRoots[r], dir.d_name);
            if (!safetyCanRemoveDir(fullPath) || whitelistCheck(fullPath, NULL)) continue;

            SceUID subDfd = sceIoDopen(fullPath);
            if (subDfd >= 0) {
                int empty = 1;
                SceIoDirent sub;
                memset(&sub, 0, sizeof(sub));
                while (sceIoDread(subDfd, &sub) > 0) {
                    if (strcmp(sub.d_name, ".") != 0 && strcmp(sub.d_name, "..") != 0) {
                        empty = 0;
                        break;
                    }
                }
                sceIoDclose(subDfd);

                if (empty) {
                    if (isDryRunEnabled()) {
                        incrementDeletedFilesCount();
                        sessionLogEntry("DRY-RUN_DIR", fullPath, 0, "empty temp dir");
                    } else if (sceIoRmdir(fullPath) >= 0) {
                        incrementDeletedFilesCount();
                        sessionLogEntry("RMDIR", fullPath, 0, "empty temp dir");
                    }
                }
            }
        }
        sceIoDclose(dfd);
    }
    return 0;
}

#define SETTINGS_FILE_PATH "ux0:data/PSV_Cleaner/settings.bin"
#define SETTINGS_VERSION_V1 1
#define SETTINGS_VERSION_V2 2
#define SETTINGS_VERSION_V3 3
#define SETTINGS_VERSION 4

typedef struct {
    int version;
    int excludePictureFolder;
    int excludeVpkFiles;
    int excludeVitaDBCache;
    int excludeVideoFolder;
    int cleanVitaShell;
    int cleanRetroArch;
    int cleanAdrenaline;
    int cleanBrowser;
    int cleanSystem;
    int cleanOrphanedData;
    int cleanAllAppsTempFiles;
    int cleanPkgi;
    int cleanAutoplugin;
    int cleanCrashDumps;
    int cleanEasyVpK;
    int cleanDaemon;
    int cleanVitaGrafix;
    int cleanOnemenu;
    int cleanPCSX;
    int cleanMGBA;
    int cleanFlycast;
    int cleanShellbat;
    int cleanSwitchUser;
    int cleanITLS;
    int cleanVHBB;
    int cleanPSVitaDB;
    int cleanDownloadEnabler;
    int cleanMoonlight;
    int cleanRetroFlow;
    int cleanHenkaku;
    int cleanPSVshell;
    int cleanCheatTools;
    int cleanThemeCache;
    int cleanNotificationCache;
    int cleanActivityLog;
    int cleanPhotoMusicCache;
    int cleanSceShellCache;
    int cleanFontCache;
    int cleanRegistryTemp;
    int cleanNetworkCache;
    int cleanLicenseCache;
    int cleanOrphanedLicenseFiles;
    int cleanOrphanedDLC;
    int cleanOrphanedAddcont;
    int cleanEmptyLiveareaBubbles;
} PersistentSettingsV1;

typedef struct {
    PersistentSettingsV1 base;
    int cleanRePatchOrphans;
    int currentTheme;
    int languageMode;
} PersistentSettingsV2;

typedef struct {
    PersistentSettingsV2 v2;
    int cleanEmptyDirs;
    int quarantineMode;
    int dryRunMode;
} PersistentSettingsV3;

typedef struct {
    int version;
    int cleanSystem;
    int cleanHomebrewCaches;
    int cleanAllAppsTempFiles;
    int cleanCrashDumps;
    int cleanEmptyDirs;
    int cleanOrphanedData;
    int cleanOrphanedDLC;
    int cleanEmptyLiveareaBubbles;
    int excludePictureFolder;
    int excludeVideoFolder;
    int excludeVpkFiles;
    int quarantineMode;
    int dryRunMode;
    int currentTheme;
    int languageMode;
} PersistentSettings;

static void applySettingsV1(const PersistentSettingsV1 *s) {
    excludePictureFolder = s->excludePictureFolder ? 1 : 0;
    excludeVpkFiles = s->excludeVpkFiles ? 1 : 0;
    excludeVideoFolder = s->excludeVideoFolder ? 1 : 0;
    cleanSystem = (s->cleanSystem || s->cleanBrowser) ? 1 : 0;
    cleanHomebrewCaches = (s->cleanVitaShell || s->cleanRetroArch || s->cleanAdrenaline || s->cleanPkgi || s->cleanAutoplugin) ? 1 : 0;
    cleanOrphanedData = s->cleanOrphanedData ? 1 : 0;
    cleanAllAppsTempFiles = s->cleanAllAppsTempFiles ? 1 : 0;
    cleanCrashDumps = s->cleanCrashDumps ? 1 : 0;
    cleanOrphanedDLC = (s->cleanOrphanedDLC || s->cleanOrphanedAddcont || s->cleanOrphanedLicenseFiles) ? 1 : 0;
    cleanEmptyLiveareaBubbles = s->cleanEmptyLiveareaBubbles ? 1 : 0;
}

void loadSettings() {
    unsigned char raw[sizeof(PersistentSettingsV3)];
    memset(raw, 0, sizeof(raw));
    SceUID fd = sceIoOpen(SETTINGS_FILE_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) return;

    int readSize = sceIoRead(fd, raw, sizeof(raw));
    sceIoClose(fd);

    if (readSize == (int)sizeof(PersistentSettings)) {
        const PersistentSettings *p = (const PersistentSettings *)raw;
        if (p->version == SETTINGS_VERSION) {
            cleanSystem = p->cleanSystem ? 1 : 0;
            cleanHomebrewCaches = p->cleanHomebrewCaches ? 1 : 0;
            cleanAllAppsTempFiles = p->cleanAllAppsTempFiles ? 1 : 0;
            cleanCrashDumps = p->cleanCrashDumps ? 1 : 0;
            cleanEmptyDirs = p->cleanEmptyDirs ? 1 : 0;
            cleanOrphanedData = p->cleanOrphanedData ? 1 : 0;
            cleanOrphanedDLC = p->cleanOrphanedDLC ? 1 : 0;
            cleanEmptyLiveareaBubbles = p->cleanEmptyLiveareaBubbles ? 1 : 0;
            excludePictureFolder = p->excludePictureFolder ? 1 : 0;
            excludeVideoFolder = p->excludeVideoFolder ? 1 : 0;
            excludeVpkFiles = p->excludeVpkFiles ? 1 : 0;
            quarantineMode = p->quarantineMode ? 1 : 0;
            dryRunMode = p->dryRunMode ? 1 : 0;
            setTheme((AppTheme)p->currentTheme);
            setLanguageMode(p->languageMode);
            return;
        }
    }

    if (readSize == (int)sizeof(PersistentSettingsV1)) {
        const PersistentSettingsV1 *v1 = (const PersistentSettingsV1 *)raw;
        if (v1->version == SETTINGS_VERSION_V1) {
            applySettingsV1(v1);
            return;
        }
    }

    if (readSize == (int)sizeof(PersistentSettingsV2)) {
        const PersistentSettingsV2 *v2 = (const PersistentSettingsV2 *)raw;
        if (v2->base.version == SETTINGS_VERSION_V2) {
            applySettingsV1(&v2->base);
            setTheme((AppTheme)v2->currentTheme);
            setLanguageMode(v2->languageMode);
            return;
        }
    }

    if (readSize == (int)sizeof(PersistentSettingsV3)) {
        const PersistentSettingsV3 *v3 = (const PersistentSettingsV3 *)raw;
        if (v3->v2.base.version == SETTINGS_VERSION_V3) {
            applySettingsV1(&v3->v2.base);
            setTheme((AppTheme)v3->v2.currentTheme);
            setLanguageMode(v3->v2.languageMode);
            cleanEmptyDirs = v3->cleanEmptyDirs ? 1 : 0;
            quarantineMode = v3->quarantineMode ? 1 : 0;
            dryRunMode = v3->dryRunMode ? 1 : 0;
        }
    }
}

void saveSettings() {
    PersistentSettings s;
    memset(&s, 0, sizeof(s));

    s.version = SETTINGS_VERSION;
    s.cleanSystem = cleanSystem;
    s.cleanHomebrewCaches = cleanHomebrewCaches;
    s.cleanAllAppsTempFiles = cleanAllAppsTempFiles;
    s.cleanCrashDumps = cleanCrashDumps;
    s.cleanEmptyDirs = cleanEmptyDirs;
    s.cleanOrphanedData = cleanOrphanedData;
    s.cleanOrphanedDLC = cleanOrphanedDLC;
    s.cleanEmptyLiveareaBubbles = cleanEmptyLiveareaBubbles;
    s.excludePictureFolder = excludePictureFolder;
    s.excludeVideoFolder = excludeVideoFolder;
    s.excludeVpkFiles = excludeVpkFiles;
    s.quarantineMode = quarantineMode;
    s.dryRunMode = dryRunMode;
    s.currentTheme = (int)currentTheme;
    s.languageMode = languageMode;

    sceIoMkdir("ux0:data/PSV_Cleaner", 0777);
    SceUID fd = sceIoOpen(SETTINGS_FILE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, &s, sizeof(PersistentSettings));
        sceIoClose(fd);
    }
}

volatile int g_bgTask = BG_TASK_IDLE;
volatile int g_bgTaskDone = 1;
FileList *g_bgPreviewList = NULL;
AppList *g_bgAppList = NULL;
char g_bgCleanAppTitleId[64] = "";
volatile unsigned long long g_bgSpaceFreed = 0;
SortMode g_bgSortMode = SORT_BY_NAME;
char g_bgFileFilter[MAX_FILE_FILTER_LENGTH] = "";
char g_bgSearchQuery[64] = "";
int g_bgCleanSubsetMode = 0;
unsigned long long g_bgVisibleSize = 0;
char g_bgTargetPath[MAX_PATH_LENGTH] = "";
char g_bgTargetTitleId[16] = "";
int g_bgTargetIndex = -1;
int g_bgLargeMinMB = 50;
int g_bgLastActionOk = 0;
char g_bgLastActionMsg[128] = "";
char g_bgActiveModeLabel[32] = "Clean";
volatile int g_bgQuarantinedCount = 0;
volatile int g_bgDryRunWasActive = 0;

static volatile int g_bgRunning = 0;
static SceUID g_bgThreadId = -1;

static void finishBgTask() {
    __atomic_store_n(&g_bgTask, BG_TASK_IDLE, __ATOMIC_RELEASE);
    __atomic_store_n(&g_bgTaskDone, 1, __ATOMIC_RELEASE);
}

static int bgWorkerThread(SceSize argc, void *argp) {
    (void)argc;
    (void)argp;
    while (__atomic_load_n(&g_bgRunning, __ATOMIC_ACQUIRE)) {
        int task = __atomic_load_n(&g_bgTask, __ATOMIC_ACQUIRE);
        if (task == BG_TASK_CALC_SIZE) {
            g_cachedSpaceSize = calculateTempSize();
            g_spaceCalculationNeeded = 0;
            finishBgTask();
        } else if (task == BG_TASK_SCAN_PREVIEW) {
            if (g_bgPreviewList) {
                scanFilesForPreview(g_bgPreviewList);
                filterAndSortFileList(g_bgPreviewList, g_bgSortMode, g_bgFileFilter, &g_bgVisibleSize);
            }
            finishBgTask();
        } else if (task == BG_TASK_SCAN_APPS) {
            if (g_bgAppList) {
                populateAppListWithSizes(g_bgAppList);
            }
            finishBgTask();
        } else if (task == BG_TASK_CLEAN) {
            unsigned long long freed = cleanTemporaryFiles();
            if (!isDryRunEnabled()) {
                historyAppend(g_bgActiveModeLabel, getDeletedFilesCount(), 0, isEmergencyStopRequested(), freed);
                analyzerInvalidateCache();
            } else {
                historyAppend("Dry Run (Sim)", getDeletedFilesCount(), 0, isEmergencyStopRequested(), 0);
            }
            finishBgTask();
        } else if (task == BG_TASK_CLEAN_PREVIEW_SUBSET) {
            unsigned long long freed = 0;
            if (g_bgCleanSubsetMode == 1) {
                freed = cleanSelectedPreviewFiles(g_bgPreviewList);
            } else {
                freed = cleanFilteredPreviewFiles(g_bgPreviewList, g_bgFileFilter, g_bgSearchQuery);
            }
            if (!isDryRunEnabled()) {
                historyAppend(g_bgActiveModeLabel, getDeletedFilesCount(), 0, isEmergencyStopRequested(), freed);
                analyzerInvalidateCache();
            } else {
                historyAppend("Dry Run Preview", getDeletedFilesCount(), 0, isEmergencyStopRequested(), 0);
            }
            finishBgTask();
        } else if (task == BG_TASK_CLEAN_APP) {
            g_bgSpaceFreed = cleanSingleAppTempFiles(g_bgCleanAppTitleId);
            if (!isDryRunEnabled()) {
                historyAppend("Per-App Clean", getDeletedFilesCount(), 0, isEmergencyStopRequested(), g_bgSpaceFreed);
                analyzerInvalidateCache();
            }
            finishBgTask();
        } else if (task == BG_TASK_ANALYZE_VOLUME) {
            analyzerScanVolume(g_analyzerActiveVolume);
            finishBgTask();
        } else if (task == BG_TASK_ANALYZE_VOLUME_FORCE) {
            if (g_analyzerActiveVolume >= 0 && g_analyzerActiveVolume < ANALYZER_MAX_VOLUMES) {
                g_analyzerVolumes[g_analyzerActiveVolume].scanned = 0;
            }
            analyzerScanVolume(g_analyzerActiveVolume);
            finishBgTask();
        } else if (task == BG_TASK_ANALYZE_DIR) {
            analyzerBrowseDir(g_bgTargetPath);
            finishBgTask();
        } else if (task == BG_TASK_SMART_SCAN) {
            smartCleanScan();
            finishBgTask();
        } else if (task == BG_TASK_SMART_CLEAN) {
            startOperation();
            smartCleanRun();
            if (!g_cleanReport.dryRun) {
                historyAppend("Smart Clean", (int)g_cleanReport.filesDeleted, (int)g_cleanReport.filesFailed,
                              isEmergencyStopRequested(), g_cleanReport.bytesRecovered);
                analyzerInvalidateCache();
            } else {
                historyAppend("Dry Run Smart", (int)g_cleanReport.filesDeleted, 0, isEmergencyStopRequested(), 0);
            }
            endOperation();
            finishBgTask();
        } else if (task == BG_TASK_ORPHAN_SCAN) {
            orphanScanRun();
            finishBgTask();
        } else if (task == BG_TASK_ORPHAN_DELETE) {
            startOperation();
            orphanDeleteSelected();
            if (!g_cleanReport.dryRun) {
                historyAppend("Orphan Clean", (int)g_cleanReport.filesDeleted, (int)g_cleanReport.filesFailed,
                              isEmergencyStopRequested(), g_cleanReport.bytesRecovered);
                analyzerInvalidateCache();
            }
            endOperation();
            finishBgTask();
        } else if (task == BG_TASK_LARGE_SCAN) {
            largeFilesScanRun(g_bgLargeMinMB);
            finishBgTask();
        } else if (task == BG_TASK_LARGE_DELETE) {
            startOperation();
            largeFilesDeleteSelected();
            if (!g_cleanReport.dryRun) analyzerInvalidateCache();
            endOperation();
            finishBgTask();
        } else if (task == BG_TASK_TAI_AUDIT) {
            taiAuditRun();
            finishBgTask();
        } else if (task == BG_TASK_TAI_FIX_BROKEN) {
            g_bgLastActionOk = taiDisableBrokenAndDuplicates(g_bgLastActionMsg, sizeof(g_bgLastActionMsg));
            taiAuditRun();
            finishBgTask();
        } else if (task == BG_TASK_BACKUP_SAVE || task == BG_TASK_BACKUP_DELETE_SAVE) {
            int del = (task == BG_TASK_BACKUP_DELETE_SAVE) ? 1 : 0;
            g_bgLastActionOk = backupOrphanSaveZip(g_bgTargetTitleId, g_bgTargetPath, del, g_bgLastActionMsg, sizeof(g_bgLastActionMsg));
            if (g_bgLastActionOk && del) {
                orphanScanRun();
                invalidateSpaceCache();
                analyzerInvalidateCache();
            }
            finishBgTask();
        } else if (task == BG_TASK_BACKUP_ALL_SAVES) {
            int cnt = 0;
            g_bgLastActionOk = backupAllOrphanSavesZip(&cnt, g_bgLastActionMsg, sizeof(g_bgLastActionMsg));
            finishBgTask();
        } else if (task == BG_TASK_QUARANTINE_LIST) {
            quarantineLoad();
            finishBgTask();
        } else if (task == BG_TASK_QUARANTINE_RESTORE) {
            g_bgLastActionOk = quarantineRestoreItem(g_bgTargetIndex);
            safe_strncpy(g_bgLastActionMsg, g_bgLastActionOk ? "Item restored" : "Restore failed", sizeof(g_bgLastActionMsg));
            invalidateSpaceCache();
            analyzerInvalidateCache();
            finishBgTask();
        } else if (task == BG_TASK_QUARANTINE_DELETE) {
            g_bgLastActionOk = quarantineDeleteItem(g_bgTargetIndex);
            safe_strncpy(g_bgLastActionMsg, g_bgLastActionOk ? "Item purged" : "Purge failed", sizeof(g_bgLastActionMsg));
            finishBgTask();
        } else if (task == BG_TASK_QUARANTINE_EMPTY) {
            quarantineClearAll();
            g_bgLastActionOk = 1;
            safe_strncpy(g_bgLastActionMsg, "Quarantine emptied", sizeof(g_bgLastActionMsg));
            finishBgTask();
        } else if (task == BG_TASK_SYSDIAG) {
            sysDiagGather();
            finishBgTask();
        } else if (task == BG_TASK_UPDATE_CHECK) {
            updateCheckRun();
            finishBgTask();
        } else if (task == BG_TASK_UPDATE_INSTALL) {
            startOperation();
            updateDownloadAndInstall();
            endOperation();
            finishBgTask();
        }
        sceKernelDelayThread(8 * 1000);
    }
    sceKernelExitThread(0);
    return 0;
}

void startBgWorker() {
    if (g_bgThreadId >= 0) return;
    maintenanceInit();
    __atomic_store_n(&g_bgRunning, 1, __ATOMIC_RELEASE);
    g_bgThreadId = sceKernelCreateThread("psv_cleaner_bg", bgWorkerThread, 0x10000101, 0x40000, 0, 0, NULL);
    if (g_bgThreadId >= 0) {
        sceKernelStartThread(g_bgThreadId, 0, NULL);
    } else {
        __atomic_store_n(&g_bgRunning, 0, __ATOMIC_RELEASE);
    }
}

void stopBgWorker() {
    if (g_bgThreadId < 0) return;
    __atomic_store_n(&g_bgRunning, 0, __ATOMIC_RELEASE);
    requestEmergencyStop();
    sceKernelWaitThreadEnd(g_bgThreadId, NULL, NULL);
    sceKernelDeleteThread(g_bgThreadId);
    g_bgThreadId = -1;
    __atomic_store_n(&g_emergencyStop, 0, __ATOMIC_RELEASE);
}

void requestBgTask(BgTask task) {
    if (!__atomic_load_n(&g_bgRunning, __ATOMIC_ACQUIRE) || !__atomic_load_n(&g_bgTaskDone, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&g_bgTaskDone, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_bgTask, (int)task, __ATOMIC_RELEASE);
}

int isBgBusy() {
    return __atomic_load_n(&g_bgRunning, __ATOMIC_ACQUIRE) && !__atomic_load_n(&g_bgTaskDone, __ATOMIC_ACQUIRE);
}

void waitBgIdle() {
    while (__atomic_load_n(&g_bgRunning, __ATOMIC_ACQUIRE) && !__atomic_load_n(&g_bgTaskDone, __ATOMIC_ACQUIRE)) {
        sceKernelDelayThread(10 * 1000);
    }
}
