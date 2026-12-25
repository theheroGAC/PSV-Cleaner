#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/devctl.h>
#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/net/http.h>
#include <psp2/libssl.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "psv_cleaner_tools.h"

#define APP_CURRENT_VERSION "1.19"
#define UPDATE_RELEASE_URL "https://api.github.com/repos/theheroGAC/PSV-Cleaner/releases/latest"
#define UPDATE_DIR "ux0:data/PSV_Cleaner/update"
#define UPDATE_VPK_PATH "ux0:data/PSV_Cleaner/update/PSV_Cleaner_update.vpk"
#define UPDATE_FALLBACK_VPK "ux0:data/PSV_Cleaner/PSV_Cleaner_update.vpk"
#define APP_SELF_INSTALL_DIR "ux0:app/CLEAN0000"
#define SESSION_LOG_BUF_SIZE 4096

#define WHITELIST_FILE_PATH "ux0:data/PSV_Cleaner/whitelist.txt"
#define HISTORY_FILE_PATH "ux0:data/PSV_Cleaner/history.log"
#define STATS_FILE_PATH "ux0:data/PSV_Cleaner/stats.bin"
#define SESSION_LOG_PATH "ux0:data/PSV_Cleaner/last_session.log"
#define QUARANTINE_DIR "ux0:data/PSV_Cleaner/quarantine"
#define QUARANTINE_IDX_PATH "ux0:data/PSV_Cleaner/quarantine.idx"
#define STATS_VERSION 1
#define TITLE_CACHE_MAX 256
#define LARGE_SCAN_SLOTS 1024

typedef struct {
    char titleId[12];
    char appName[64];
} TitleCacheEntry;

static TitleCacheEntry s_titleCache[TITLE_CACHE_MAX];
static int s_titleCacheCount = 0;

static char s_whitelist[WHITELIST_MAX_ITEMS][MAX_PATH_LENGTH];
static int s_whitelistCount = 0;
static int s_whitelistLoaded = 0;

static HistoryEntry s_history[HISTORY_MAX_ENTRIES];
static int s_historyCount = 0;
static int s_historyLoaded = 0;
static LifetimeStats s_lifetimeStats = {0, 0, 0};

static SceKernelLwMutexWork s_wlMutex;
static SceKernelLwMutexWork s_histMutex;
static SceKernelLwMutexWork s_titleMutex;
static SceKernelLwMutexWork s_qMutex;
static SceKernelLwMutexWork s_logMutex;
static int s_mutexReady = 0;

static SceUID s_sessionLogFd = -1;
static int s_sessionLogLines = 0;
static char s_sessionLogBuf[SESSION_LOG_BUF_SIZE];
static int s_sessionLogBufPos = 0;

TaiAuditState g_taiAudit;
LargeFileItem g_largeItems[LARGE_MAX_ITEMS];
volatile int g_largeItemCount = 0;
volatile int g_largeTruncated = 0;
int g_largeMinSizeMB = 50;
LargeFilterMode g_largeFilterMode = LARGE_FILTER_ALL;
QuarantineItem g_quarantineItems[QUARANTINE_MAX_ITEMS];
volatile int g_quarantineCount = 0;
static int s_quarantineLoaded = 0;
static unsigned int s_quarantineSeq = 1;
static int s_qBatchDepth = 0;
static int s_qDirty = 0;
SystemDiagInfo g_sysDiag;
UpdateState g_updateState;

static void lockMutex(SceKernelLwMutexWork *m) {
    if (s_mutexReady) sceKernelLockLwMutex(m, 1, NULL);
}

static void unlockMutex(SceKernelLwMutexWork *m) {
    if (s_mutexReady) sceKernelUnlockLwMutex(m, 1);
}

void toolsInit() {
    if (s_mutexReady) return;
    sceKernelCreateLwMutex(&s_wlMutex, "psvc_wl", 0, 0, NULL);
    sceKernelCreateLwMutex(&s_histMutex, "psvc_hist", 0, 0, NULL);
    sceKernelCreateLwMutex(&s_titleMutex, "psvc_title", 0, 0, NULL);
    sceKernelCreateLwMutex(&s_qMutex, "psvc_quar", 0, 0, NULL);
    sceKernelCreateLwMutex(&s_logMutex, "psvc_log", 0, 0, NULL);
    s_mutexReady = 1;
}

static void trimString(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    char *start = s;
    while (*start == ' ' || *start == '\t') start++;
    if (start != s) {
        memmove(s, start, strlen(start) + 1);
    }
}

static unsigned short readLE16(const unsigned char *p) {
    return (unsigned short)(p[0] | ((unsigned short)p[1] << 8));
}

static unsigned int readLE32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void writeLE16(unsigned char *p, unsigned short v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void writeLE32(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void ensureDirRecursive(const char *dirPath) {
    char tmp[MAX_PATH_LENGTH];
    safe_strncpy(tmp, dirPath, sizeof(tmp));
    size_t len = strlen(tmp);
    if (len > 0 && tmp[len - 1] == '/') tmp[len - 1] = '\0';

    const char *colon = strchr(tmp, ':');
    char *p = colon ? (char *)(colon + 1) : tmp;
    if (*p == '/') p++;

    while (*p) {
        if (*p == '/') {
            *p = '\0';
            sceIoMkdir(tmp, 0777);
            *p = '/';
        }
        p++;
    }
    sceIoMkdir(tmp, 0777);
}

int sfoReadTitle(const char *sfoPath, char *outTitle, size_t outSize) {
    if (!sfoPath || !outTitle || outSize == 0) return 0;
    outTitle[0] = '\0';

    SceIoStat stat;
    if (sceIoGetstat(sfoPath, &stat) < 0) return 0;
    if (stat.st_size < 20 || stat.st_size > 65536) return 0;

    SceUID fd = sceIoOpen(sfoPath, SCE_O_RDONLY, 0777);
    if (fd < 0) return 0;

    unsigned int fileSize = (unsigned int)stat.st_size;
    unsigned char *buf = (unsigned char *)malloc(fileSize + 1);
    if (!buf) {
        sceIoClose(fd);
        return 0;
    }

    int rd = sceIoRead(fd, buf, fileSize);
    sceIoClose(fd);
    if (rd != (int)fileSize) {
        free(buf);
        return 0;
    }
    buf[fileSize] = '\0';

    if (readLE32(buf) != 0x46535000U) {
        free(buf);
        return 0;
    }

    unsigned int keyTableStart = readLE32(buf + 8);
    unsigned int dataTableStart = readLE32(buf + 12);
    unsigned int numEntries = readLE32(buf + 16);

    if (keyTableStart >= fileSize || dataTableStart >= fileSize || numEntries > 256) {
        free(buf);
        return 0;
    }
    if (20 + numEntries * 16 > fileSize) {
        free(buf);
        return 0;
    }

    char fallback[64] = {0};
    int found = 0;

    for (unsigned int i = 0; i < numEntries; i++) {
        const unsigned char *entry = buf + 20 + i * 16;
        unsigned int keyOff = readLE16(entry);
        unsigned int dataFmt = readLE16(entry + 2);
        unsigned int dataLen = readLE32(entry + 4);
        unsigned int dataOff = readLE32(entry + 12);

        if (keyTableStart + keyOff >= fileSize) continue;
        if (dataTableStart + dataOff >= fileSize) continue;
        if (dataFmt != 0x0204 && dataFmt != 0x0004) continue;

        const char *key = (const char *)(buf + keyTableStart + keyOff);
        size_t maxKey = fileSize - (keyTableStart + keyOff);
        size_t keyLen = strnlen(key, maxKey);
        if (keyLen == maxKey) continue;

        int isTitle = (strcmp(key, "TITLE") == 0);
        int isStitle = (strcmp(key, "STITLE") == 0);
        if (!isTitle && !isStitle) continue;

        unsigned int avail = fileSize - (dataTableStart + dataOff);
        unsigned int copyLen = dataLen < avail ? dataLen : avail;
        if (copyLen >= outSize) copyLen = (unsigned int)(outSize - 1);

        char tmp[128];
        if (copyLen >= sizeof(tmp)) copyLen = sizeof(tmp) - 1;
        memcpy(tmp, buf + dataTableStart + dataOff, copyLen);
        tmp[copyLen] = '\0';

        for (size_t k = 0; tmp[k]; k++) {
            if (tmp[k] == '\n' || tmp[k] == '\r' || tmp[k] == '\t') tmp[k] = ' ';
        }
        trimString(tmp);

        if (isTitle && tmp[0] != '\0') {
            safe_strncpy(outTitle, tmp, outSize);
            found = 1;
            break;
        } else if (isStitle && tmp[0] != '\0' && fallback[0] == '\0') {
            safe_strncpy(fallback, tmp, sizeof(fallback));
        }
    }

    if (!found && fallback[0] != '\0') {
        safe_strncpy(outTitle, fallback, outSize);
        found = 1;
    }

    free(buf);
    return found;
}

void clearTitleNameCache() {
    lockMutex(&s_titleMutex);
    s_titleCacheCount = 0;
    unlockMutex(&s_titleMutex);
}

void resolveTitleName(const char *titleId, char *outName, size_t outSize) {
    if (!outName || outSize == 0) return;
    outName[0] = '\0';
    if (!titleId || !safetyIsValidTitleId(titleId)) return;

    lockMutex(&s_titleMutex);
    for (int i = 0; i < s_titleCacheCount; i++) {
        if (strcasecmp(s_titleCache[i].titleId, titleId) == 0) {
            safe_strncpy(outName, s_titleCache[i].appName, outSize);
            unlockMutex(&s_titleMutex);
            return;
        }
    }
    unlockMutex(&s_titleMutex);

    const char *sfoTemplates[] = {
        "ux0:app/%s/sce_sys/param.sfo",
        "ux0:appmeta/%s/param.sfo",
        "ur0:app/%s/sce_sys/param.sfo",
        "ur0:appmeta/%s/param.sfo",
        "uma0:app/%s/sce_sys/param.sfo",
        "uma0:appmeta/%s/param.sfo",
        "imc0:app/%s/sce_sys/param.sfo",
        "imc0:appmeta/%s/param.sfo",
        "vs0:app/%s/sce_sys/param.sfo",
        "gro0:app/%s/sce_sys/param.sfo"
    };

    char path[MAX_PATH_LENGTH];
    for (size_t i = 0; i < sizeof(sfoTemplates) / sizeof(sfoTemplates[0]); i++) {
        safe_snprintf(path, sizeof(path), sfoTemplates[i], titleId);
        if (sfoReadTitle(path, outName, outSize)) break;
    }

    lockMutex(&s_titleMutex);
    if (s_titleCacheCount < TITLE_CACHE_MAX) {
        safe_strncpy(s_titleCache[s_titleCacheCount].titleId, titleId, sizeof(s_titleCache[s_titleCacheCount].titleId));
        safe_strncpy(s_titleCache[s_titleCacheCount].appName, outName, sizeof(s_titleCache[s_titleCacheCount].appName));
        s_titleCacheCount++;
    }
    unlockMutex(&s_titleMutex);
}

static void whitelistLoadUnlocked() {
    __atomic_store_n(&s_whitelistCount, 0, __ATOMIC_RELEASE);

    SceUID fd = sceIoOpen(WHITELIST_FILE_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) {
        __atomic_store_n(&s_whitelistLoaded, 1, __ATOMIC_RELEASE);
        return;
    }

    char *buf = (char *)malloc(16384);
    if (!buf) {
        sceIoClose(fd);
        __atomic_store_n(&s_whitelistLoaded, 1, __ATOMIC_RELEASE);
        return;
    }
    int rd = sceIoRead(fd, buf, 16383);
    sceIoClose(fd);
    if (rd <= 0) {
        free(buf);
        __atomic_store_n(&s_whitelistLoaded, 1, __ATOMIC_RELEASE);
        return;
    }
    buf[rd] = '\0';

    int cnt = 0;
    char *line = buf;
    while (line && *line && cnt < WHITELIST_MAX_ITEMS) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        trimString(line);
        if (line[0] != '\0') {
            safe_strncpy(s_whitelist[cnt], line, MAX_PATH_LENGTH);
            cnt++;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
    __atomic_store_n(&s_whitelistCount, cnt, __ATOMIC_RELEASE);
    __atomic_store_n(&s_whitelistLoaded, 1, __ATOMIC_RELEASE);
}

void whitelistLoad() {
    lockMutex(&s_wlMutex);
    whitelistLoadUnlocked();
    unlockMutex(&s_wlMutex);
}

static void whitelistSaveUnlocked() {
    ensureDirRecursive("ux0:data/PSV_Cleaner");
    SceUID fd = sceIoOpen(WHITELIST_FILE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return;

    for (int i = 0; i < s_whitelistCount; i++) {
        sceIoWrite(fd, s_whitelist[i], strlen(s_whitelist[i]));
        sceIoWrite(fd, "\n", 1);
    }
    sceIoClose(fd);
}

void whitelistSave() {
    lockMutex(&s_wlMutex);
    whitelistSaveUnlocked();
    unlockMutex(&s_wlMutex);
}

int whitelistAdd(const char *entry) {
    if (!entry || entry[0] == '\0') return 0;

    char clean[MAX_PATH_LENGTH];
    safe_strncpy(clean, entry, sizeof(clean));
    trimString(clean);
    if (clean[0] == '\0') return 0;

    size_t len = strlen(clean);
    if (len > 4 && clean[len - 1] == '/' && clean[len - 2] != ':') {
        clean[len - 1] = '\0';
    }

    lockMutex(&s_wlMutex);
    if (!s_whitelistLoaded) whitelistLoadUnlocked();

    for (int i = 0; i < s_whitelistCount; i++) {
        if (strcasecmp(s_whitelist[i], clean) == 0) {
            unlockMutex(&s_wlMutex);
            return 0;
        }
    }

    if (s_whitelistCount >= WHITELIST_MAX_ITEMS) {
        unlockMutex(&s_wlMutex);
        return 0;
    }
    safe_strncpy(s_whitelist[s_whitelistCount], clean, MAX_PATH_LENGTH);
    __atomic_store_n(&s_whitelistCount, s_whitelistCount + 1, __ATOMIC_RELEASE);
    __atomic_store_n(&s_whitelistLoaded, 1, __ATOMIC_RELEASE);
    whitelistSaveUnlocked();
    unlockMutex(&s_wlMutex);

    invalidateSpaceCache();
    return 1;
}

int whitelistRemove(int index) {
    lockMutex(&s_wlMutex);
    if (!s_whitelistLoaded) whitelistLoadUnlocked();
    if (index < 0 || index >= s_whitelistCount) {
        unlockMutex(&s_wlMutex);
        return 0;
    }

    for (int i = index; i < s_whitelistCount - 1; i++) {
        safe_strncpy(s_whitelist[i], s_whitelist[i + 1], MAX_PATH_LENGTH);
    }
    __atomic_store_n(&s_whitelistCount, s_whitelistCount - 1, __ATOMIC_RELEASE);
    whitelistSaveUnlocked();
    unlockMutex(&s_wlMutex);

    invalidateSpaceCache();
    return 1;
}

void whitelistClear() {
    lockMutex(&s_wlMutex);
    __atomic_store_n(&s_whitelistCount, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_whitelistLoaded, 1, __ATOMIC_RELEASE);
    whitelistSaveUnlocked();
    unlockMutex(&s_wlMutex);

    invalidateSpaceCache();
}

int whitelistCheck(const char *path, const char *titleId) {
    if (__atomic_load_n(&s_whitelistLoaded, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&s_whitelistCount, __ATOMIC_ACQUIRE) == 0) {
        return 0;
    }

    lockMutex(&s_wlMutex);
    if (!s_whitelistLoaded) whitelistLoadUnlocked();
    if (s_whitelistCount == 0) {
        unlockMutex(&s_wlMutex);
        return 0;
    }

    char normPath[MAX_PATH_LENGTH];
    if (path && path[0]) {
        normalizeVitaPath(path, normPath, sizeof(normPath));
    } else {
        normPath[0] = '\0';
    }

    for (int i = 0; i < s_whitelistCount; i++) {
        const char *w = s_whitelist[i];
        size_t wLen = strlen(w);
        if (wLen == 0) continue;

        if (titleId && titleId[0] && strcasecmp(w, titleId) == 0) {
            unlockMutex(&s_wlMutex);
            return 1;
        }

        if (normPath[0]) {
            char normW[MAX_PATH_LENGTH];
            normalizeVitaPath(w, normW, sizeof(normW));
            size_t nwLen = strlen(normW);

            if (strcasecmp(normPath, normW) == 0) {
                unlockMutex(&s_wlMutex);
                return 1;
            }

            if (nwLen > 0 && strncasecmp(normPath, normW, nwLen) == 0) {
                if (normPath[nwLen] == '\0' || normPath[nwLen] == '/' || normW[nwLen - 1] == '/') {
                    unlockMutex(&s_wlMutex);
                    return 1;
                }
            }

            if (safetyIsValidTitleId(w)) {
                char seg[24];
                safe_snprintf(seg, sizeof(seg), "/%s", w);
                const char *found = strstr(normPath, seg);
                if (!found) {
                    safe_snprintf(seg, sizeof(seg), ":%s", w);
                    found = strstr(normPath, seg);
                }
                if (found) {
                    char next = found[strlen(seg)];
                    if (next == '\0' || next == '/') {
                        unlockMutex(&s_wlMutex);
                        return 1;
                    }
                }
            }
        }
    }

    unlockMutex(&s_wlMutex);
    return 0;
}

int whitelistGetCount() {
    lockMutex(&s_wlMutex);
    if (!s_whitelistLoaded) whitelistLoadUnlocked();
    int c = s_whitelistCount;
    unlockMutex(&s_wlMutex);
    return c;
}

const char *whitelistGetItem(int index) {
    static char itemBuf[MAX_PATH_LENGTH];
    lockMutex(&s_wlMutex);
    if (!s_whitelistLoaded) whitelistLoadUnlocked();
    if (index < 0 || index >= s_whitelistCount) {
        unlockMutex(&s_wlMutex);
        return "";
    }
    safe_strncpy(itemBuf, s_whitelist[index], sizeof(itemBuf));
    unlockMutex(&s_wlMutex);
    return itemBuf;
}

typedef struct {
    int version;
    unsigned int totalCleanups;
    unsigned long long totalFilesDeleted;
    unsigned long long totalBytesFreed;
} PersistentStats;

static void saveLifetimeStatsUnlocked() {
    PersistentStats ps;
    ps.version = STATS_VERSION;
    ps.totalCleanups = s_lifetimeStats.totalCleanups;
    ps.totalFilesDeleted = s_lifetimeStats.totalFilesDeleted;
    ps.totalBytesFreed = s_lifetimeStats.totalBytesFreed;

    ensureDirRecursive("ux0:data/PSV_Cleaner");
    SceUID fd = sceIoOpen(STATS_FILE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, &ps, sizeof(ps));
        sceIoClose(fd);
    }
}

static void loadLifetimeStatsUnlocked() {
    memset(&s_lifetimeStats, 0, sizeof(s_lifetimeStats));
    SceUID fd = sceIoOpen(STATS_FILE_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) return;

    PersistentStats ps;
    int rd = sceIoRead(fd, &ps, sizeof(ps));
    sceIoClose(fd);
    if (rd == (int)sizeof(ps) && ps.version == STATS_VERSION) {
        s_lifetimeStats.totalCleanups = ps.totalCleanups;
        s_lifetimeStats.totalFilesDeleted = ps.totalFilesDeleted;
        s_lifetimeStats.totalBytesFreed = ps.totalBytesFreed;
    }
}

static void historyLoadUnlocked() {
    s_historyCount = 0;
    s_historyLoaded = 1;
    loadLifetimeStatsUnlocked();

    SceUID fd = sceIoOpen(HISTORY_FILE_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) return;

    char *buf = (char *)malloc(16384);
    if (!buf) {
        sceIoClose(fd);
        return;
    }

    int rd = sceIoRead(fd, buf, 16383);
    sceIoClose(fd);
    if (rd <= 0) {
        free(buf);
        return;
    }
    buf[rd] = '\0';

    char *line = buf;
    while (line && *line && s_historyCount < HISTORY_MAX_ENTRIES) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        trimString(line);

        if (line[0] != '\0') {
            HistoryEntry entry;
            memset(&entry, 0, sizeof(entry));
            unsigned long long bytes = 0;
            int del = 0, fail = 0, inter = 0;
            char *p1 = strchr(line, '|');
            if (p1) {
                *p1 = '\0';
                char *p2 = strchr(p1 + 1, '|');
                if (p2) {
                    *p2 = '\0';
                    safe_strncpy(entry.timestamp, line, sizeof(entry.timestamp));
                    safe_strncpy(entry.mode, p1 + 1, sizeof(entry.mode));
                    if (sscanf(p2 + 1, "%d|%d|%d|%llu", &del, &fail, &inter, &bytes) == 4) {
                        entry.deleted = del;
                        entry.failed = fail;
                        entry.interrupted = inter;
                        entry.bytesFreed = bytes;
                        s_history[s_historyCount++] = entry;
                    }
                }
            }
        }
        line = nl ? nl + 1 : NULL;
    }

    free(buf);
}

void historyLoad() {
    lockMutex(&s_histMutex);
    historyLoadUnlocked();
    unlockMutex(&s_histMutex);
}

static void historySaveAllUnlocked() {
    ensureDirRecursive("ux0:data/PSV_Cleaner");
    SceUID fd = sceIoOpen(HISTORY_FILE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return;

    char line[160];
    for (int i = 0; i < s_historyCount; i++) {
        int n = snprintf(line, sizeof(line), "%s|%s|%d|%d|%d|%llu\n",
                         s_history[i].timestamp,
                         s_history[i].mode,
                         s_history[i].deleted,
                         s_history[i].failed,
                         s_history[i].interrupted,
                         s_history[i].bytesFreed);
        if (n > 0) sceIoWrite(fd, line, (SceSize)n);
    }
    sceIoClose(fd);
}

void historyAppend(const char *mode, int deleted, int failed, int interrupted, unsigned long long bytesFreed) {
    SceDateTime dt;
    memset(&dt, 0, sizeof(dt));
    sceRtcGetCurrentClockLocalTime(&dt);

    HistoryEntry entry;
    memset(&entry, 0, sizeof(entry));
    snprintf(entry.timestamp, sizeof(entry.timestamp), "%04u-%02u-%02u %02u:%02u:%02u",
             (unsigned int)(dt.year % 10000U), (unsigned int)(dt.month % 100U), (unsigned int)(dt.day % 100U),
             (unsigned int)(dt.hour % 100U), (unsigned int)(dt.minute % 100U), (unsigned int)(dt.second % 100U));
    safe_strncpy(entry.mode, mode ? mode : "Clean", sizeof(entry.mode));
    entry.deleted = deleted;
    entry.failed = failed;
    entry.interrupted = interrupted;
    entry.bytesFreed = bytesFreed;

    lockMutex(&s_histMutex);
    if (!s_historyLoaded) historyLoadUnlocked();

    int moveCount = s_historyCount < HISTORY_MAX_ENTRIES ? s_historyCount : HISTORY_MAX_ENTRIES - 1;
    for (int i = moveCount; i > 0; i--) {
        s_history[i] = s_history[i - 1];
    }
    s_history[0] = entry;
    if (s_historyCount < HISTORY_MAX_ENTRIES) s_historyCount++;

    if (bytesFreed > 0) {
        s_lifetimeStats.totalCleanups++;
        if (deleted > 0) s_lifetimeStats.totalFilesDeleted += (unsigned long long)deleted;
        s_lifetimeStats.totalBytesFreed += bytesFreed;
    }

    historySaveAllUnlocked();
    saveLifetimeStatsUnlocked();
    unlockMutex(&s_histMutex);
}

int historyGetCount() {
    lockMutex(&s_histMutex);
    if (!s_historyLoaded) historyLoadUnlocked();
    int c = s_historyCount;
    unlockMutex(&s_histMutex);
    return c;
}

const HistoryEntry *historyGetEntry(int index) {
    static HistoryEntry copy;
    lockMutex(&s_histMutex);
    if (!s_historyLoaded) historyLoadUnlocked();
    if (index < 0 || index >= s_historyCount) {
        unlockMutex(&s_histMutex);
        return NULL;
    }
    copy = s_history[index];
    unlockMutex(&s_histMutex);
    return &copy;
}

void historyGetLifetimeStats(LifetimeStats *outStats) {
    lockMutex(&s_histMutex);
    if (!s_historyLoaded) historyLoadUnlocked();
    if (outStats) *outStats = s_lifetimeStats;
    unlockMutex(&s_histMutex);
}

void historyClear() {
    lockMutex(&s_histMutex);
    s_historyCount = 0;
    s_historyLoaded = 1;
    sceIoRemove(HISTORY_FILE_PATH);
    unlockMutex(&s_histMutex);
}

static void sessionLogFlushUnlocked() {
    if (s_sessionLogFd >= 0 && s_sessionLogBufPos > 0) {
        sceIoWrite(s_sessionLogFd, s_sessionLogBuf, (SceSize)s_sessionLogBufPos);
        s_sessionLogBufPos = 0;
    }
}

static void sessionLogWriteBufferedUnlocked(const char *data, int len) {
    if (s_sessionLogFd < 0 || !data || len <= 0) return;
    if (s_sessionLogBufPos + len > SESSION_LOG_BUF_SIZE) {
        sessionLogFlushUnlocked();
    }
    if (len > SESSION_LOG_BUF_SIZE) {
        sceIoWrite(s_sessionLogFd, data, (SceSize)len);
    } else {
        memcpy(s_sessionLogBuf + s_sessionLogBufPos, data, (size_t)len);
        s_sessionLogBufPos += len;
    }
}

void sessionLogBegin(const char *mode, int dryRun) {
    lockMutex(&s_logMutex);
    if (s_sessionLogFd >= 0) {
        sessionLogFlushUnlocked();
        sceIoClose(s_sessionLogFd);
        s_sessionLogFd = -1;
    }
    s_sessionLogBufPos = 0;
    ensureDirRecursive("ux0:data/PSV_Cleaner");
    s_sessionLogFd = sceIoOpen(SESSION_LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    s_sessionLogLines = 0;
    if (s_sessionLogFd >= 0) {
        SceDateTime dt;
        memset(&dt, 0, sizeof(dt));
        sceRtcGetCurrentClockLocalTime(&dt);
        char hdr[192];
        int n = snprintf(hdr, sizeof(hdr), "[SESSION] %04u-%02u-%02u %02u:%02u:%02u | %s%s\n",
                         (unsigned int)(dt.year % 10000U), (unsigned int)(dt.month % 100U), (unsigned int)(dt.day % 100U),
                         (unsigned int)(dt.hour % 100U), (unsigned int)(dt.minute % 100U), (unsigned int)(dt.second % 100U),
                         mode ? mode : "Clean", dryRun ? " [DRY-RUN]" : "");
        if (n > 0) {
            if (n >= (int)sizeof(hdr)) n = (int)sizeof(hdr) - 1;
            sessionLogWriteBufferedUnlocked(hdr, n);
        }
        s_sessionLogLines++;
    }
    unlockMutex(&s_logMutex);
}

void sessionLogEntry(const char *action, const char *path, unsigned long long size, const char *note) {
    lockMutex(&s_logMutex);
    if (s_sessionLogFd >= 0 && s_sessionLogLines < SESSION_LOG_MAX_LINES - 2) {
        char line[256];
        int n = snprintf(line, sizeof(line), "%s | %llu B | %s | %s\n",
                         action ? action : "OP", size, path ? path : "-", note ? note : "");
        if (n > 0) {
            if (n >= (int)sizeof(line)) {
                n = (int)sizeof(line) - 1;
                line[n - 1] = '\n';
            }
            sessionLogWriteBufferedUnlocked(line, n);
            s_sessionLogLines++;
        }
    }
    unlockMutex(&s_logMutex);
}

void sessionLogEnd(int deleted, int quarantined, int skipped, int failed, unsigned long long bytesRecovered) {
    lockMutex(&s_logMutex);
    if (s_sessionLogFd >= 0) {
        char ftr[192];
        int n = snprintf(ftr, sizeof(ftr), "[SUMMARY] items=%d quar=%d skip=%d fail=%d bytes=%llu\n",
                         deleted, quarantined, skipped, failed, bytesRecovered);
        if (n > 0) {
            if (n >= (int)sizeof(ftr)) n = (int)sizeof(ftr) - 1;
            sessionLogWriteBufferedUnlocked(ftr, n);
        }
        sessionLogFlushUnlocked();
        sceIoClose(s_sessionLogFd);
        s_sessionLogFd = -1;
    }
    unlockMutex(&s_logMutex);
}

int sessionLogReadLines(char lines[][160], int maxLines) {
    if (!lines || maxLines <= 0) return 0;
    lockMutex(&s_logMutex);
    SceUID fd = sceIoOpen(SESSION_LOG_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) {
        unlockMutex(&s_logMutex);
        return 0;
    }

    char *buf = (char *)malloc(32768);
    if (!buf) {
        sceIoClose(fd);
        unlockMutex(&s_logMutex);
        return 0;
    }

    int rd = sceIoRead(fd, buf, 32767);
    sceIoClose(fd);
    unlockMutex(&s_logMutex);

    if (rd <= 0) {
        free(buf);
        return 0;
    }
    buf[rd] = '\0';

    int count = 0;
    char *line = buf;
    while (line && *line && count < maxLines) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        trimString(line);
        if (line[0] != '\0') {
            safe_strncpy(lines[count], line, 160);
            count++;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
    return count;
}

static void deleteUncheckedRecursive(const char *path) {
    SceUID dfd = sceIoDopen(path);
    if (dfd < 0) {
        sceIoRemove(path);
        return;
    }

    char **names = NULL;
    int *isDirs = NULL;
    int count = 0, cap = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
        if (count >= cap) {
            int nc = cap ? cap * 2 : 32;
            char **nn = (char **)realloc(names, sizeof(char *) * nc);
            int *nd = (int *)realloc(isDirs, sizeof(int) * nc);
            if (!nn || !nd) {
                if (nn) names = nn;
                if (nd) isDirs = nd;
                break;
            }
            names = nn;
            isDirs = nd;
            cap = nc;
        }
        names[count] = strdup(dir.d_name);
        isDirs[count] = SCE_S_ISDIR(dir.d_stat.st_mode);
        if (names[count]) count++;
    }
    sceIoDclose(dfd);

    for (int i = 0; i < count; i++) {
        char child[MAX_PATH_LENGTH];
        safe_snprintf(child, sizeof(child), "%s%s%s", path, (path[strlen(path) - 1] == '/') ? "" : "/", names[i]);
        if (isDirs[i]) {
            deleteUncheckedRecursive(child);
        } else {
            sceIoRemove(child);
        }
        free(names[i]);
    }
    if (names) free(names);
    if (isDirs) free(isDirs);
    sceIoRmdir(path);
}

static void quarantineSaveUnlocked() {
    ensureDirRecursive("ux0:data/PSV_Cleaner");
    SceUID fd = sceIoOpen(QUARANTINE_IDX_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return;

    char line[2300];
    int count = g_quarantineCount;
    for (int i = 0; i < count; i++) {
        QuarantineItem *q = &g_quarantineItems[i];
        int n = snprintf(line, sizeof(line), "%s|%s|%d|%llu|%s|%s\n",
                         q->id, q->timestamp, q->isDir, q->size, q->origPath, q->storePath);
        if (n > 0) sceIoWrite(fd, line, (SceSize)n);
    }
    sceIoClose(fd);
}

static void quarantineLoadUnlocked() {
    g_quarantineCount = 0;
    s_quarantineLoaded = 1;
    ensureDirRecursive(QUARANTINE_DIR);

    SceUID fd = sceIoOpen(QUARANTINE_IDX_PATH, SCE_O_RDONLY, 0777);
    if (fd < 0) return;

    char *buf = (char *)malloc(65536);
    if (!buf) {
        sceIoClose(fd);
        return;
    }
    int rd = sceIoRead(fd, buf, 65535);
    sceIoClose(fd);
    if (rd <= 0) {
        free(buf);
        return;
    }
    buf[rd] = '\0';

    char *line = buf;
    while (line && *line && g_quarantineCount < QUARANTINE_MAX_ITEMS) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        trimString(line);
        if (line[0] != '\0') {
            char *p1 = strchr(line, '|');
            char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
            char *p3 = p2 ? strchr(p2 + 1, '|') : NULL;
            char *p4 = p3 ? strchr(p3 + 1, '|') : NULL;
            char *p5 = p4 ? strchr(p4 + 1, '|') : NULL;
            if (p1 && p2 && p3 && p4 && p5) {
                *p1 = *p2 = *p3 = *p4 = *p5 = '\0';
                QuarantineItem item;
                memset(&item, 0, sizeof(item));
                safe_strncpy(item.id, line, sizeof(item.id));
                safe_strncpy(item.timestamp, p1 + 1, sizeof(item.timestamp));
                item.isDir = atoi(p2 + 1);
                item.size = strtoull(p3 + 1, NULL, 10);
                safe_strncpy(item.origPath, p4 + 1, sizeof(item.origPath));
                safe_strncpy(item.storePath, p5 + 1, sizeof(item.storePath));

                SceIoStat st;
                if (sceIoGetstat(item.storePath, &st) >= 0) {
                    g_quarantineItems[g_quarantineCount++] = item;
                }
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
}

void quarantineBeginBatch() {
    lockMutex(&s_qMutex);
    if (!s_quarantineLoaded) quarantineLoadUnlocked();
    s_qBatchDepth++;
    unlockMutex(&s_qMutex);
}

void quarantineEndBatch() {
    lockMutex(&s_qMutex);
    if (s_qBatchDepth > 0) s_qBatchDepth--;
    if (s_qBatchDepth == 0 && s_qDirty) {
        quarantineSaveUnlocked();
        s_qDirty = 0;
    }
    unlockMutex(&s_qMutex);
}

void quarantineLoad() {
    lockMutex(&s_qMutex);
    quarantineLoadUnlocked();
    s_qDirty = 0;
    unlockMutex(&s_qMutex);
}

int quarantineMoveItem(const char *path, unsigned long long size, int isDir) {
    if (!path || path[0] == '\0') return 0;

    lockMutex(&s_qMutex);
    if (!s_quarantineLoaded) quarantineLoadUnlocked();
    ensureDirRecursive(QUARANTINE_DIR);

    while (g_quarantineCount >= QUARANTINE_MAX_ITEMS) {
        int last = g_quarantineCount - 1;
        deleteUncheckedRecursive(g_quarantineItems[last].storePath);
        g_quarantineCount--;
    }

    SceDateTime dt;
    memset(&dt, 0, sizeof(dt));
    sceRtcGetCurrentClockLocalTime(&dt);

    const char *base = strrchr(path, '/');
    const char *colon = strrchr(path, ':');
    if (!base || (colon && colon > base)) base = colon;
    base = base ? base + 1 : path;
    if (!base[0]) base = "item";

    char cleanBase[48];
    safe_strncpy(cleanBase, base, sizeof(cleanBase));
    for (size_t i = 0; cleanBase[i]; i++) {
        if (cleanBase[i] == '|' || cleanBase[i] == '/' || cleanBase[i] == ':' || cleanBase[i] == ' ') {
            cleanBase[i] = '_';
        }
    }

    unsigned int seq = s_quarantineSeq++;
    char idBuf[24];
    snprintf(idBuf, sizeof(idBuf), "Q%04u%02u%02u_%u",
             (unsigned int)(dt.year % 10000U), (unsigned int)(dt.month % 100U), (unsigned int)(dt.day % 100U),
             seq % 100000U);

    char storePath[MAX_PATH_LENGTH];
    safe_snprintf(storePath, sizeof(storePath), "%s/%s_%s", QUARANTINE_DIR, idBuf, cleanBase);

    if (sceIoRename(path, storePath) < 0) {
        unlockMutex(&s_qMutex);
        return 0;
    }

    QuarantineItem item;
    memset(&item, 0, sizeof(item));
    safe_strncpy(item.id, idBuf, sizeof(item.id));
    snprintf(item.timestamp, sizeof(item.timestamp), "%04u-%02u-%02u %02u:%02u",
             (unsigned int)(dt.year % 10000U), (unsigned int)(dt.month % 100U), (unsigned int)(dt.day % 100U),
             (unsigned int)(dt.hour % 100U), (unsigned int)(dt.minute % 100U));
    safe_strncpy(item.origPath, path, sizeof(item.origPath));
    safe_strncpy(item.storePath, storePath, sizeof(item.storePath));
    item.size = size;
    item.isDir = isDir ? 1 : 0;

    for (int i = g_quarantineCount; i > 0; i--) {
        g_quarantineItems[i] = g_quarantineItems[i - 1];
    }
    g_quarantineItems[0] = item;
    g_quarantineCount++;

    if (s_qBatchDepth > 0) {
        s_qDirty = 1;
    } else {
        quarantineSaveUnlocked();
        s_qDirty = 0;
    }
    unlockMutex(&s_qMutex);
    return 1;
}

int quarantineRestoreItem(int index) {
    lockMutex(&s_qMutex);
    if (!s_quarantineLoaded) quarantineLoadUnlocked();
    if (index < 0 || index >= g_quarantineCount) {
        unlockMutex(&s_qMutex);
        return 0;
    }

    QuarantineItem item = g_quarantineItems[index];
    SceIoStat st;
    if (sceIoGetstat(item.origPath, &st) >= 0) {
        unlockMutex(&s_qMutex);
        return 0;
    }

    char parent[MAX_PATH_LENGTH];
    safe_strncpy(parent, item.origPath, sizeof(parent));
    char *slash = strrchr(parent, '/');
    if (slash) {
        *slash = '\0';
        ensureDirRecursive(parent);
    }

    if (sceIoRename(item.storePath, item.origPath) < 0) {
        unlockMutex(&s_qMutex);
        return 0;
    }

    for (int i = index; i < g_quarantineCount - 1; i++) {
        g_quarantineItems[i] = g_quarantineItems[i + 1];
    }
    g_quarantineCount--;
    quarantineSaveUnlocked();
    unlockMutex(&s_qMutex);
    return 1;
}

int quarantineDeleteItem(int index) {
    lockMutex(&s_qMutex);
    if (!s_quarantineLoaded) quarantineLoadUnlocked();
    if (index < 0 || index >= g_quarantineCount) {
        unlockMutex(&s_qMutex);
        return 0;
    }

    deleteUncheckedRecursive(g_quarantineItems[index].storePath);
    for (int i = index; i < g_quarantineCount - 1; i++) {
        g_quarantineItems[i] = g_quarantineItems[i + 1];
    }
    g_quarantineCount--;
    quarantineSaveUnlocked();
    unlockMutex(&s_qMutex);
    return 1;
}

void quarantineClearAll() {
    lockMutex(&s_qMutex);
    if (!s_quarantineLoaded) quarantineLoadUnlocked();
    for (int i = 0; i < g_quarantineCount; i++) {
        deleteUncheckedRecursive(g_quarantineItems[i].storePath);
    }
    g_quarantineCount = 0;
    quarantineSaveUnlocked();
    unlockMutex(&s_qMutex);
}

unsigned long long quarantineTotalBytes() {
    lockMutex(&s_qMutex);
    if (!s_quarantineLoaded) quarantineLoadUnlocked();
    unsigned long long total = 0;
    for (int i = 0; i < g_quarantineCount; i++) {
        total += g_quarantineItems[i].size;
    }
    unlockMutex(&s_qMutex);
    return total;
}

typedef struct {
    char *relName;
    unsigned int crc;
    unsigned int compSize;
    unsigned int uncompSize;
    unsigned int localOffset;
    unsigned int dosDateTime;
    unsigned short method;
} ZipCdRecord;

typedef struct {
    SceUID fd;
    unsigned int currentOffset;
    ZipCdRecord *records;
    int count;
    int capacity;
    unsigned long long totalUncomp;
    unsigned long long totalComp;
    int error;
} ZipWriter;

static int zipAddRecord(ZipWriter *zw, const char *relName, unsigned int crc, unsigned int compSize,
                        unsigned int uncompSize, unsigned int localOffset, unsigned int dosDT, unsigned short method) {
    if (zw->count >= zw->capacity) {
        int newCap = zw->capacity ? zw->capacity * 2 : 32;
        ZipCdRecord *nr = (ZipCdRecord *)realloc(zw->records, sizeof(ZipCdRecord) * newCap);
        if (!nr) return 0;
        zw->records = nr;
        zw->capacity = newCap;
    }

    ZipCdRecord *r = &zw->records[zw->count];
    r->relName = strdup(relName);
    if (!r->relName) return 0;
    r->crc = crc;
    r->compSize = compSize;
    r->uncompSize = uncompSize;
    r->localOffset = localOffset;
    r->dosDateTime = dosDT;
    r->method = method;
    zw->count++;
    return 1;
}

static void zipWriteFileEntry(ZipWriter *zw, const char *srcPath, const char *relPath, const SceDateTime *mtime) {
    if (zw->error || isEmergencyStopRequested()) return;

    SceUID inFd = sceIoOpen(srcPath, SCE_O_RDONLY, 0777);
    if (inFd < 0) {
        zw->error = 1;
        return;
    }

    unsigned int dosDT = 0;
    if (mtime) sceRtcGetDosTime(mtime, &dosDT);
    unsigned short dosTime = (unsigned short)(dosDT & 0xFFFF);
    unsigned short dosDate = (unsigned short)((dosDT >> 16) & 0xFFFF);

    size_t nameLen = strlen(relPath);
    if (nameLen > 0xFFFF) nameLen = 0xFFFF;

    unsigned int localOff = zw->currentOffset;
    unsigned char lfh[30];
    memset(lfh, 0, sizeof(lfh));
    writeLE32(lfh, 0x04034b50U);
    writeLE16(lfh + 4, 20);
    writeLE16(lfh + 6, 0x0800);
    writeLE16(lfh + 8, Z_DEFLATED);
    writeLE16(lfh + 10, dosTime);
    writeLE16(lfh + 12, dosDate);
    writeLE16(lfh + 26, (unsigned short)nameLen);

    if (sceIoWrite(zw->fd, lfh, sizeof(lfh)) != sizeof(lfh) ||
        sceIoWrite(zw->fd, relPath, (SceSize)nameLen) != (int)nameLen) {
        sceIoClose(inFd);
        zw->error = 1;
        return;
    }
    zw->currentOffset += (unsigned int)(sizeof(lfh) + nameLen);

    z_stream strm;
    memset(&strm, 0, sizeof(strm));
    if (deflateInit2(&strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        sceIoClose(inFd);
        zw->error = 1;
        return;
    }

    unsigned char *inBuf = (unsigned char *)malloc(16384);
    unsigned char *outBuf = (unsigned char *)malloc(16384);
    if (!inBuf || !outBuf) {
        if (inBuf) free(inBuf);
        if (outBuf) free(outBuf);
        deflateEnd(&strm);
        sceIoClose(inFd);
        zw->error = 1;
        return;
    }

    uLong crc = crc32(0L, Z_NULL, 0);
    unsigned int uncompTotal = 0;
    unsigned int compTotal = 0;
    int flush = Z_NO_FLUSH;

    do {
        int rd = sceIoRead(inFd, inBuf, 16384);
        if (rd < 0) {
            zw->error = 1;
            break;
        }
        if (rd > 0) {
            crc = crc32(crc, inBuf, (uInt)rd);
            uncompTotal += (unsigned int)rd;
            flush = Z_NO_FLUSH;
        } else {
            flush = Z_FINISH;
        }

        strm.next_in = inBuf;
        strm.avail_in = (uInt)rd;

        do {
            strm.next_out = outBuf;
            strm.avail_out = 16384;
            int zret = deflate(&strm, flush);
            if (zret == Z_STREAM_ERROR) {
                zw->error = 1;
                break;
            }
            unsigned int have = 16384 - strm.avail_out;
            if (have > 0) {
                if (sceIoWrite(zw->fd, outBuf, have) != (int)have) {
                    zw->error = 1;
                    break;
                }
                compTotal += have;
                zw->currentOffset += have;
            }
        } while (strm.avail_out == 0 && !zw->error);
    } while (flush != Z_FINISH && !zw->error);

    free(inBuf);
    free(outBuf);
    deflateEnd(&strm);
    sceIoClose(inFd);

    if (zw->error) return;

    unsigned char sizes[12];
    writeLE32(sizes, (unsigned int)crc);
    writeLE32(sizes + 4, compTotal);
    writeLE32(sizes + 8, uncompTotal);

    if (sceIoLseek(zw->fd, (SceOff)(localOff + 14), SCE_SEEK_SET) < 0 ||
        sceIoWrite(zw->fd, sizes, sizeof(sizes)) != sizeof(sizes) ||
        sceIoLseek(zw->fd, (SceOff)zw->currentOffset, SCE_SEEK_SET) < 0) {
        zw->error = 1;
        return;
    }

    if (!zipAddRecord(zw, relPath, (unsigned int)crc, compTotal, uncompTotal, localOff, dosDT, Z_DEFLATED)) {
        zw->error = 1;
        return;
    }

    zw->totalUncomp += uncompTotal;
    zw->totalComp += compTotal;
}

static void zipWalkDir(ZipWriter *zw, const char *rootDir, const char *relPrefix) {
    if (zw->error || isEmergencyStopRequested()) return;

    SceUID dfd = sceIoDopen(rootDir);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (zw->error || isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        char fullPath[MAX_PATH_LENGTH];
        safe_snprintf(fullPath, sizeof(fullPath), "%s%s%s", rootDir,
                      (rootDir[strlen(rootDir) - 1] == '/') ? "" : "/", dir.d_name);

        char relPath[MAX_PATH_LENGTH];
        if (relPrefix && relPrefix[0]) {
            safe_snprintf(relPath, sizeof(relPath), "%s/%s", relPrefix, dir.d_name);
        } else {
            safe_strncpy(relPath, dir.d_name, sizeof(relPath));
        }

        if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
            zipWalkDir(zw, fullPath, relPath);
        } else {
            zipWriteFileEntry(zw, fullPath, relPath, &dir.d_stat.st_mtime);
        }
    }

    sceIoDclose(dfd);
}

static int verifyZipEocd(const char *zipPath) {
    SceIoStat st;
    if (sceIoGetstat(zipPath, &st) < 0 || st.st_size < 22) return 0;

    SceUID fd = sceIoOpen(zipPath, SCE_O_RDONLY, 0777);
    if (fd < 0) return 0;

    if (sceIoLseek(fd, st.st_size - 22, SCE_SEEK_SET) < 0) {
        sceIoClose(fd);
        return 0;
    }

    unsigned char eocd[22];
    int rd = sceIoRead(fd, eocd, sizeof(eocd));
    sceIoClose(fd);
    if (rd != sizeof(eocd)) return 0;

    return readLE32(eocd) == 0x06054b50U && readLE16(eocd + 10) > 0;
}

int backupDirToZip(const char *srcDir, const char *zipPath, unsigned long long *outUncompressed, unsigned long long *outCompressed) {
    if (!srcDir || !zipPath) return 0;

    ZipWriter zw;
    memset(&zw, 0, sizeof(zw));

    zw.fd = sceIoOpen(zipPath, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (zw.fd < 0) return 0;

    zipWalkDir(&zw, srcDir, "");

    unsigned int cdStart = zw.currentOffset;
    unsigned int cdSize = 0;

    if (!zw.error && zw.count > 0) {
        for (int i = 0; i < zw.count; i++) {
            ZipCdRecord *r = &zw.records[i];
            size_t nameLen = strlen(r->relName);
            unsigned char cdh[46];
            memset(cdh, 0, sizeof(cdh));
            writeLE32(cdh, 0x02014b50U);
            writeLE16(cdh + 4, 20);
            writeLE16(cdh + 6, 20);
            writeLE16(cdh + 8, 0x0800);
            writeLE16(cdh + 10, r->method);
            writeLE16(cdh + 12, (unsigned short)(r->dosDateTime & 0xFFFF));
            writeLE16(cdh + 14, (unsigned short)((r->dosDateTime >> 16) & 0xFFFF));
            writeLE32(cdh + 16, r->crc);
            writeLE32(cdh + 20, r->compSize);
            writeLE32(cdh + 24, r->uncompSize);
            writeLE16(cdh + 28, (unsigned short)nameLen);
            writeLE32(cdh + 42, r->localOffset);

            if (sceIoWrite(zw.fd, cdh, sizeof(cdh)) != sizeof(cdh) ||
                sceIoWrite(zw.fd, r->relName, (SceSize)nameLen) != (int)nameLen) {
                zw.error = 1;
                break;
            }
            cdSize += (unsigned int)(sizeof(cdh) + nameLen);
        }

        if (!zw.error) {
            unsigned char eocd[22];
            memset(eocd, 0, sizeof(eocd));
            writeLE32(eocd, 0x06054b50U);
            writeLE16(eocd + 8, (unsigned short)zw.count);
            writeLE16(eocd + 10, (unsigned short)zw.count);
            writeLE32(eocd + 12, cdSize);
            writeLE32(eocd + 16, cdStart);
            if (sceIoWrite(zw.fd, eocd, sizeof(eocd)) != sizeof(eocd)) {
                zw.error = 1;
            }
        }
    } else if (zw.count == 0) {
        zw.error = 1;
    }

    sceIoClose(zw.fd);

    for (int i = 0; i < zw.count; i++) {
        free(zw.records[i].relName);
    }
    if (zw.records) free(zw.records);

    if (zw.error || !verifyZipEocd(zipPath)) {
        sceIoRemove(zipPath);
        return 0;
    }

    if (outUncompressed) *outUncompressed = zw.totalUncomp;
    if (outCompressed) *outCompressed = zw.totalComp;
    return 1;
}

static int isVerifiedOrphanSavePath(const char *saveDir) {
    if (!saveDir) return 0;
    const char *prefixes[] = {
        "ux0:user/00/savedata/",
        "uma0:user/00/savedata/",
        "imc0:user/00/savedata/"
    };
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t plen = strlen(prefixes[i]);
        if (strncasecmp(saveDir, prefixes[i], plen) == 0 && strlen(saveDir) == plen + 9) {
            return safetyIsValidTitleId(saveDir + plen);
        }
    }
    return 0;
}

int backupOrphanSaveZip(const char *titleId, const char *saveDir, int deleteAfterBackup, char *outZipPath, size_t outZipSize) {
    if (!titleId || !saveDir || !safetyIsValidTitleId(titleId)) return 0;

    char baseDir[128];
    SceIoStat st;
    if (sceIoGetstat("uma0:", &st) >= 0) {
        sceIoMkdir("uma0:PSV_Cleaner_Backups", 0777);
        if (sceIoGetstat("uma0:PSV_Cleaner_Backups", &st) >= 0) {
            safe_strncpy(baseDir, "uma0:PSV_Cleaner_Backups", sizeof(baseDir));
        } else {
            ensureDirRecursive("ux0:data/PSV_Cleaner/saves_backup");
            safe_strncpy(baseDir, "ux0:data/PSV_Cleaner/saves_backup", sizeof(baseDir));
        }
    } else {
        ensureDirRecursive("ux0:data/PSV_Cleaner/saves_backup");
        safe_strncpy(baseDir, "ux0:data/PSV_Cleaner/saves_backup", sizeof(baseDir));
    }

    SceDateTime dt;
    memset(&dt, 0, sizeof(dt));
    sceRtcGetCurrentClockLocalTime(&dt);

    char zipPath[MAX_PATH_LENGTH];
    safe_snprintf(zipPath, sizeof(zipPath), "%s/%s_%04d%02d%02d_%02d%02d%02d.zip",
                  baseDir, titleId, dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);

    unsigned long long uncomp = 0, comp = 0;
    if (!backupDirToZip(saveDir, zipPath, &uncomp, &comp)) {
        return 0;
    }

    if (outZipPath && outZipSize > 0) {
        safe_strncpy(outZipPath, zipPath, outZipSize);
    }

    if (deleteAfterBackup && !isDryRunEnabled()) {
        if (isVerifiedOrphanSavePath(saveDir) && !isTitleIdInstalled(titleId)) {
            deleteUncheckedRecursive(saveDir);
            historyAppend("Save Backup+Del", 1, 0, 0, uncomp);
        }
    } else {
        historyAppend("Save ZIP Backup", 0, 0, 0, 0);
    }

    return 1;
}

int backupAllOrphanSavesZip(int *outCount, char *outSummary, size_t outSize) {
    if (outCount) *outCount = 0;
    int saved = 0;
    char lastZip[MAX_PATH_LENGTH] = "";

    for (int i = 0; i < g_orphanItemCount; i++) {
        if (isEmergencyStopRequested()) break;
        SafetyItem *it = &g_orphanItems[i];
        if (it->category != CAT_PROTECTED) continue;
        if (!isVerifiedOrphanSavePath(it->path)) continue;

        if (backupOrphanSaveZip(it->titleId, it->path, 0, lastZip, sizeof(lastZip))) {
            saved++;
        }
    }

    if (outCount) *outCount = saved;
    if (outSummary && outSize > 0) {
        if (saved > 0) {
            snprintf(outSummary, outSize, "Backed up %d orphan save(s) to ZIP", saved);
        } else {
            snprintf(outSummary, outSize, "No orphaned savedata to backup");
        }
    }
    return saved > 0;
}

static int containsCaseInsensitive(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t hLen = strlen(hay);
    size_t nLen = strlen(needle);
    if (nLen > hLen) return 0;
    for (size_t i = 0; i <= hLen - nLen; i++) {
        size_t j = 0;
        while (j < nLen && tolower((unsigned char)hay[i + j]) == tolower((unsigned char)needle[j])) {
            j++;
        }
        if (j == nLen) return 1;
    }
    return 0;
}

static int taiIsCriticalPlugin(const char *path) {
    if (!path) return 0;
    static const char *CRIT[] = {
        "henkaku.suprx", "henkaku.skprx", "taihen", "storagemgr.skprx",
        "gamesd.skprx", "yamt", "0syscall6.skprx", "nonpdrm.skprx",
        "repatch.skprx", "kubridge.skprx", "ref00d.skprx", "fd_fix.skprx",
        "itls.skprx", "shellbat.suprx", "psvshell.skprx"
    };
    for (size_t i = 0; i < sizeof(CRIT) / sizeof(CRIT[0]); i++) {
        if (containsCaseInsensitive(path, CRIT[i])) return 1;
    }
    return 0;
}

static int taiPathEndsWith(const char *s, const char *ext) {
    size_t ls = strlen(s);
    size_t le = strlen(ext);
    if (ls <= le) return 0;
    return strcasecmp(s + ls - le, ext) == 0;
}

static void taiAddEntry(const char *path, const char *section, TaiStatus status, unsigned long long size) {
    if (g_taiAudit.entryCount >= TAI_MAX_ITEMS) return;
    TaiAuditEntry *e = &g_taiAudit.entries[g_taiAudit.entryCount++];
    safe_strncpy(e->path, path, sizeof(e->path));
    safe_strncpy(e->section, section, sizeof(e->section));
    e->status = status;
    e->size = size;
    e->userSelected = 0;
    e->isCritical = (unsigned char)taiIsCriticalPlugin(path);
}

static int taiIsReferenced(const char *fullPath, const char refList[][MAX_PATH_LENGTH], int refCount) {
    for (int i = 0; i < refCount; i++) {
        if (strcasecmp(fullPath, refList[i]) == 0) return 1;
    }
    return 0;
}

static void taiParseConfig(const char *cfgPath, char refList[][MAX_PATH_LENGTH], int *refCount, int maxRefs) {
    SceUID fd = sceIoOpen(cfgPath, SCE_O_RDONLY, 0777);
    if (fd < 0) return;

    char *buf = (char *)malloc(16384);
    if (!buf) {
        sceIoClose(fd);
        return;
    }

    int rd = sceIoRead(fd, buf, 16383);
    sceIoClose(fd);
    if (rd <= 0) {
        free(buf);
        return;
    }
    buf[rd] = '\0';

    char currentSection[32] = "*KERNEL";
    char *line = buf;

    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        trimString(line);

        if (line[0] != '\0' && line[0] != '#') {
            if (line[0] == '*') {
                safe_strncpy(currentSection, line, sizeof(currentSection));
            } else if (strchr(line, ':') != NULL) {
                char *sp = strpbrk(line, " \t");
                if (sp) *sp = '\0';

                int isDup = taiIsReferenced(line, refList, *refCount);
                SceIoStat st;
                int exists = (sceIoGetstat(line, &st) >= 0);

                if (isDup) {
                    taiAddEntry(line, currentSection, TAI_DUPLICATE, exists ? (unsigned long long)st.st_size : 0);
                    g_taiAudit.duplicateCount++;
                } else if (!exists) {
                    taiAddEntry(line, currentSection, TAI_BROKEN, 0);
                    g_taiAudit.brokenCount++;
                } else {
                    taiAddEntry(line, currentSection, TAI_OK, (unsigned long long)st.st_size);
                }

                if (!isDup && *refCount < maxRefs) {
                    safe_strncpy(refList[*refCount], line, MAX_PATH_LENGTH);
                    (*refCount)++;
                }
            }
        }

        line = nl ? nl + 1 : NULL;
    }

    free(buf);
}

static void taiScanDirForUnused(const char *dirPath, const char refList[][MAX_PATH_LENGTH], int refCount) {
    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
        if (strcasecmp(dir.d_name, "config.txt") == 0) continue;

        char fullPath[MAX_PATH_LENGTH];
        safe_snprintf(fullPath, sizeof(fullPath), "%s%s%s", dirPath,
                      (dirPath[strlen(dirPath) - 1] == '/') ? "" : "/", dir.d_name);

        if (taiPathEndsWith(dir.d_name, ".bak") || taiPathEndsWith(dir.d_name, ".old") || taiPathEndsWith(dir.d_name, ".tmp")) {
            taiAddEntry(fullPath, "BACKUP", TAI_BACKUP, (unsigned long long)dir.d_stat.st_size);
            g_taiAudit.unusedCount++;
        } else if (taiPathEndsWith(dir.d_name, ".skprx") || taiPathEndsWith(dir.d_name, ".suprx")) {
            if (!taiIsReferenced(fullPath, refList, refCount)) {
                taiAddEntry(fullPath, "DISK", TAI_UNUSED, (unsigned long long)dir.d_stat.st_size);
                g_taiAudit.unusedCount++;
            }
        }
    }

    sceIoDclose(dfd);
}

void taiAuditRun() {
    memset(&g_taiAudit, 0, sizeof(g_taiAudit));
    SceIoStat st;

    g_taiAudit.hasUx0Tai = (sceIoGetstat("ux0:tai", &st) >= 0) ? 1 : 0;
    g_taiAudit.hasUr0Tai = (sceIoGetstat("ur0:tai", &st) >= 0) ? 1 : 0;
    g_taiAudit.hasUx0Config = (sceIoGetstat("ux0:tai/config.txt", &st) >= 0) ? 1 : 0;
    g_taiAudit.hasUr0Config = (sceIoGetstat("ur0:tai/config.txt", &st) >= 0) ? 1 : 0;
    g_taiAudit.conflictDetected = (g_taiAudit.hasUx0Tai && g_taiAudit.hasUr0Tai) ? 1 : 0;

    char (*refList)[MAX_PATH_LENGTH] = (char (*)[MAX_PATH_LENGTH])malloc(sizeof(char[MAX_PATH_LENGTH]) * 96);
    if (!refList) return;
    int refCount = 0;

    if (g_taiAudit.hasUx0Config) {
        safe_strncpy(g_taiAudit.activeConfig, "ux0:tai/config.txt", sizeof(g_taiAudit.activeConfig));
        taiParseConfig("ux0:tai/config.txt", refList, &refCount, 96);
    } else if (g_taiAudit.hasUr0Config) {
        safe_strncpy(g_taiAudit.activeConfig, "ur0:tai/config.txt", sizeof(g_taiAudit.activeConfig));
        taiParseConfig("ur0:tai/config.txt", refList, &refCount, 96);
    } else {
        safe_strncpy(g_taiAudit.activeConfig, "None", sizeof(g_taiAudit.activeConfig));
    }

    if (g_taiAudit.hasUr0Tai) taiScanDirForUnused("ur0:tai/", refList, refCount);
    if (g_taiAudit.hasUx0Tai) taiScanDirForUnused("ux0:tai/", refList, refCount);

    free(refList);
}

int taiBackupConfig(char *outBackupPath, size_t outSize) {
    const char *src = NULL;
    const char *dst = NULL;
    SceIoStat st;

    if (sceIoGetstat("ux0:tai/config.txt", &st) >= 0) {
        src = "ux0:tai/config.txt";
        dst = "ux0:tai/config.txt.bak";
    } else if (sceIoGetstat("ur0:tai/config.txt", &st) >= 0) {
        src = "ur0:tai/config.txt";
        dst = "ur0:tai/config.txt.bak";
    } else {
        return 0;
    }

    SceUID inFd = sceIoOpen(src, SCE_O_RDONLY, 0777);
    if (inFd < 0) return 0;
    SceUID outFd = sceIoOpen(dst, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (outFd < 0) {
        sceIoClose(inFd);
        return 0;
    }

    char buf[4096];
    int rd;
    int ok = 1;
    while ((rd = sceIoRead(inFd, buf, sizeof(buf))) > 0) {
        if (sceIoWrite(outFd, buf, (SceSize)rd) != rd) {
            ok = 0;
            break;
        }
    }
    sceIoClose(inFd);
    sceIoClose(outFd);

    if (ok && outBackupPath && outSize > 0) {
        safe_strncpy(outBackupPath, dst, outSize);
    }
    return ok;
}

int taiDisableBrokenAndDuplicates(char *outMsg, size_t outSize) {
    if (g_taiAudit.brokenCount == 0 && g_taiAudit.duplicateCount == 0) {
        if (outMsg) snprintf(outMsg, outSize, "No broken or duplicate entries to fix");
        return 0;
    }

    char backupPath[128];
    if (!taiBackupConfig(backupPath, sizeof(backupPath))) {
        if (outMsg) snprintf(outMsg, outSize, "Backup failed - aborting edit");
        return 0;
    }

    if (strcmp(g_taiAudit.activeConfig, "None") == 0) {
        if (outMsg) snprintf(outMsg, outSize, "No active config.txt");
        return 0;
    }

    SceUID fd = sceIoOpen(g_taiAudit.activeConfig, SCE_O_RDONLY, 0777);
    if (fd < 0) return 0;

    char *buf = (char *)malloc(32768);
    if (!buf) {
        sceIoClose(fd);
        return 0;
    }
    int rd = sceIoRead(fd, buf, 32767);
    sceIoClose(fd);
    if (rd <= 0) {
        free(buf);
        return 0;
    }
    buf[rd] = '\0';

    char tmpCfg[MAX_PATH_LENGTH];
    safe_snprintf(tmpCfg, sizeof(tmpCfg), "%s.tmp", g_taiAudit.activeConfig);
    SceUID outFd = sceIoOpen(tmpCfg, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (outFd < 0) {
        free(buf);
        return 0;
    }

    char (*seen)[MAX_PATH_LENGTH] = (char (*)[MAX_PATH_LENGTH])malloc(sizeof(char[MAX_PATH_LENGTH]) * 96);
    int seenCount = 0;
    int disabled = 0;
    int writeErr = 0;

    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        char raw[MAX_PATH_LENGTH];
        safe_strncpy(raw, line, sizeof(raw));
        trimString(raw);

        char outLine[MAX_PATH_LENGTH + 48];
        if (raw[0] != '\0' && raw[0] != '#' && raw[0] != '*' && strchr(raw, ':') != NULL) {
            char pluginPath[MAX_PATH_LENGTH];
            safe_strncpy(pluginPath, raw, sizeof(pluginPath));
            char *sp = strpbrk(pluginPath, " \t");
            if (sp) *sp = '\0';

            SceIoStat st;
            int exists = (sceIoGetstat(pluginPath, &st) >= 0);
            int isDup = seen ? taiIsReferenced(pluginPath, seen, seenCount) : 0;

            if ((!exists || isDup) && !taiIsCriticalPlugin(pluginPath)) {
                snprintf(outLine, sizeof(outLine), "# [PSV-Cleaner disabled] %s\n", raw);
                disabled++;
            } else {
                if (seen && !isDup && seenCount < 96) {
                    safe_strncpy(seen[seenCount++], pluginPath, MAX_PATH_LENGTH);
                }
                snprintf(outLine, sizeof(outLine), "%s\n", raw);
            }
        } else {
            snprintf(outLine, sizeof(outLine), "%s\n", raw);
        }

        if (sceIoWrite(outFd, outLine, strlen(outLine)) < 0) {
            writeErr = 1;
            break;
        }
        line = nl ? nl + 1 : NULL;
    }

    sceIoClose(outFd);
    free(buf);
    if (seen) free(seen);

    if (writeErr) {
        sceIoRemove(tmpCfg);
        if (outMsg) snprintf(outMsg, outSize, "Write error");
        return 0;
    }

    sceIoRemove(g_taiAudit.activeConfig);
    if (sceIoRename(tmpCfg, g_taiAudit.activeConfig) < 0) {
        if (outMsg) snprintf(outMsg, outSize, "Rename failed - backup at .bak");
        return 0;
    }

    if (outMsg) snprintf(outMsg, outSize, "Commented %d invalid/dup line(s)", disabled);
    return disabled > 0;
}

int taiDeleteUnusedSelected() {
    int deleted = 0;
    unsigned long long freed = 0;

    sessionLogBegin("TaiHEN Cleanup", isDryRunEnabled());
    safetySetUserConfirmed(1);

    for (int i = 0; i < g_taiAudit.entryCount; i++) {
        TaiAuditEntry *e = &g_taiAudit.entries[i];
        if (!e->userSelected) continue;
        if (e->status != TAI_UNUSED && e->status != TAI_BACKUP) continue;
        if (e->isCritical) continue;
        if (whitelistCheck(e->path, NULL)) continue;
        if (strstr(e->path, "config.txt") != NULL) continue;

        if (isDryRunEnabled()) {
            deleted++;
            freed += e->size;
            sessionLogEntry("DRY-RUN", e->path, e->size, "tai unused/bak");
            continue;
        }

        if (sceIoRemove(e->path) >= 0) {
            deleted++;
            freed += e->size;
            incrementDeletedFilesCount();
            sessionLogEntry("DELETE", e->path, e->size, "tai unused/bak");
        }
    }

    safetySetUserConfirmed(0);
    sessionLogEnd(deleted, 0, 0, 0, freed);

    if (deleted > 0 && !isDryRunEnabled()) {
        historyAppend("TaiHEN Cleanup", deleted, 0, 0, freed);
        taiAuditRun();
    }
    return deleted;
}

static int largeExtKind(const char *name, LargeFileKind *outKind) {
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    if (strcasecmp(dot, ".vpk") == 0) { *outKind = LARGE_KIND_VPK; return 1; }
    if (strcasecmp(dot, ".pkg") == 0) { *outKind = LARGE_KIND_PKG; return 1; }
    if (strcasecmp(dot, ".zip") == 0 || strcasecmp(dot, ".7z") == 0 || strcasecmp(dot, ".rar") == 0 || strcasecmp(dot, ".cso") == 0) {
        *outKind = LARGE_KIND_ARCHIVE;
        return 1;
    }
    return 0;
}

static int largeShouldSkipDir(const char *path) {
    if (safetyPathIsProtected(path)) {
        if (strncasecmp(path, "ux0:data", 8) == 0 ||
            strncasecmp(path, "uma0:data", 9) == 0 ||
            strncasecmp(path, "imc0:data", 9) == 0 ||
            strncasecmp(path, "ur0:data", 8) == 0) {
            if (strlen(path) <= 9) return 0;
        }
        return 1;
    }
    if (whitelistCheck(path, NULL)) return 1;
    return 0;
}

static int largeCompareDesc(const void *a, const void *b) {
    const LargeFileItem *la = (const LargeFileItem *)a;
    const LargeFileItem *lb = (const LargeFileItem *)b;
    if (la->size > lb->size) return -1;
    if (la->size < lb->size) return 1;
    return 0;
}

static void largeInsertItem(const char *path, unsigned long long size, LargeFileKind kind) {
    if (g_largeItemCount < LARGE_MAX_ITEMS) {
        LargeFileItem *it = &g_largeItems[g_largeItemCount++];
        safe_strncpy(it->path, path, sizeof(it->path));
        it->size = size;
        it->kind = kind;
        it->selected = 0;
        return;
    }

    g_largeTruncated = 1;
    int smallestIdx = 0;
    for (int i = 1; i < g_largeItemCount; i++) {
        if (g_largeItems[i].size < g_largeItems[smallestIdx].size) smallestIdx = i;
    }
    if (size > g_largeItems[smallestIdx].size) {
        LargeFileItem *it = &g_largeItems[smallestIdx];
        safe_strncpy(it->path, path, sizeof(it->path));
        it->size = size;
        it->kind = kind;
        it->selected = 0;
    }
}

void largeFilesScanRun(int minSizeMB) {
    g_largeItemCount = 0;
    g_largeTruncated = 0;
    unsigned long long minBytes = (unsigned long long)(minSizeMB > 0 ? minSizeMB : 50) * 1024ULL * 1024ULL;

    const char *roots[] = {"ux0:", "uma0:", "imc0:", "ur0:data/"};
    char (*stack)[MAX_PATH_LENGTH] = (char (*)[MAX_PATH_LENGTH])malloc(sizeof(char[MAX_PATH_LENGTH]) * LARGE_SCAN_SLOTS);
    if (!stack) return;

    initScanProgress(4);

    for (size_t r = 0; r < sizeof(roots) / sizeof(roots[0]); r++) {
        if (isEmergencyStopRequested()) break;
        SceIoStat rootStat;
        if (sceIoGetstat(roots[r], &rootStat) < 0) {
            updateScanProgress((int)(r + 1));
            continue;
        }

        int top = 0;
        safe_strncpy(stack[top++], roots[r], MAX_PATH_LENGTH);
        unsigned int yields = 0;

        while (top > 0) {
            if (isEmergencyStopRequested()) break;

            char cur[MAX_PATH_LENGTH];
            safe_strncpy(cur, stack[--top], MAX_PATH_LENGTH);

            SceUID dfd = sceIoDopen(cur);
            if (dfd < 0) continue;

            SceIoDirent dir;
            memset(&dir, 0, sizeof(dir));

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) break;
                if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

                char child[MAX_PATH_LENGTH];
                size_t curLen = strlen(cur);
                const char *sep = (curLen > 0 && (cur[curLen - 1] == '/' || cur[curLen - 1] == ':')) ? "" : "/";
                safe_snprintf(child, sizeof(child), "%s%s%s", cur, sep, dir.d_name);

                if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
                    if (!largeShouldSkipDir(child) && top < LARGE_SCAN_SLOTS) {
                        safe_strncpy(stack[top++], child, MAX_PATH_LENGTH);
                    }
                } else {
                    if (whitelistCheck(child, NULL)) continue;
                    unsigned long long sz = (unsigned long long)dir.d_stat.st_size;
                    LargeFileKind kind = LARGE_KIND_SIZE;
                    int isArch = largeExtKind(dir.d_name, &kind);

                    if (g_largeFilterMode == LARGE_FILTER_PACKAGES) {
                        if (isArch && (kind == LARGE_KIND_VPK || kind == LARGE_KIND_PKG)) {
                            largeInsertItem(child, sz, kind);
                        }
                    } else if (g_largeFilterMode == LARGE_FILTER_ARCHIVES) {
                        if (isArch && kind == LARGE_KIND_ARCHIVE) {
                            largeInsertItem(child, sz, kind);
                        }
                    } else {
                        if (sz >= minBytes || isArch) {
                            largeInsertItem(child, sz, isArch ? kind : LARGE_KIND_SIZE);
                        }
                    }
                }
            }

            sceIoDclose(dfd);
            yields++;
            if ((yields % 128) == 0) sceKernelDelayThread(1000);
        }

        updateScanProgress((int)(r + 1));
    }

    free(stack);

    if (g_largeItemCount > 1) {
        qsort(g_largeItems, (size_t)g_largeItemCount, sizeof(LargeFileItem), largeCompareDesc);
    }
}

void largeFilesSelectAllPackages() {
    for (int i = 0; i < g_largeItemCount; i++) {
        if (g_largeItems[i].kind == LARGE_KIND_VPK || g_largeItems[i].kind == LARGE_KIND_PKG) {
            g_largeItems[i].selected = 1;
        }
    }
}

void largeFilesDeleteSelected() {
    CleanReport report;
    memset(&report, 0, sizeof(report));
    report.dryRun = isDryRunEnabled();
    SceRtcTick start, end;
    sceRtcGetCurrentTick(&start);
    sessionLogBegin("Large File Clean", report.dryRun);

    int selCount = 0;
    for (int i = 0; i < g_largeItemCount; i++) {
        if (g_largeItems[i].selected) selCount++;
    }
    initScanProgress(selCount > 0 ? selCount : 1);
    quarantineBeginBatch();

    int done = 0;
    for (int i = 0; i < g_largeItemCount; i++) {
        if (isEmergencyStopRequested()) break;
        if (!g_largeItems[i].selected) continue;

        report.filesScanned++;
        int q = 0;
        if (safeRemoveOrQuarantineFile(g_largeItems[i].path, g_largeItems[i].size, NULL, 0, 1, &q)) {
            report.filesDeleted++;
            if (q) report.filesQuarantined++;
            report.bytesRecovered += g_largeItems[i].size;
            if (!report.dryRun) g_largeItems[i].selected = 0;
        } else {
            report.filesSkipped++;
        }

        done++;
        updateScanProgress(done);
    }

    quarantineEndBatch();

    sceRtcGetCurrentTick(&end);
    unsigned int res = sceRtcGetTickResolution();
    if (res == 0) res = 1000000;
    report.elapsedSeconds = (unsigned int)((end.tick - start.tick) / res);
    sessionLogEnd((int)report.filesDeleted, (int)report.filesQuarantined, (int)report.filesSkipped, (int)report.filesFailed, report.bytesRecovered);
    g_cleanReport = report;

    if (!report.dryRun) {
        historyAppend("Large File Clean", (int)report.filesDeleted, (int)report.filesFailed, isEmergencyStopRequested(), report.bytesRecovered);
        invalidateSpaceCache();
    }
}

void sysDiagGather() {
    memset(&g_sysDiag, 0, sizeof(g_sysDiag));

    g_sysDiag.model = sceKernelGetModel();
    g_sysDiag.isPstv = sceKernelIsPSVitaTV();

    int enterBtn = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enterBtn);
    g_sysDiag.enterButton = enterBtn;

    SceChar8 uname[32];
    memset(uname, 0, sizeof(uname));
    if (sceAppUtilSystemParamGetString(SCE_SYSTEM_PARAM_ID_USERNAME, uname, sizeof(uname) - 1) >= 0) {
        safe_strncpy(g_sysDiag.username, (const char *)uname, sizeof(g_sysDiag.username));
    } else {
        safe_strncpy(g_sysDiag.username, "PS Vita User", sizeof(g_sysDiag.username));
    }

    g_sysDiag.batPercent = scePowerGetBatteryLifePercent();
    g_sysDiag.batCharging = scePowerIsBatteryCharging();
    g_sysDiag.batTempC = scePowerGetBatteryTemp() / 100;
    g_sysDiag.batVoltMv = scePowerGetBatteryVolt();
    g_sysDiag.batSoh = scePowerGetBatterySOH();
    g_sysDiag.batCycles = scePowerGetBatteryCycleCount();

    g_sysDiag.armClk = scePowerGetArmClockFrequency();
    g_sysDiag.busClk = scePowerGetBusClockFrequency();
    g_sysDiag.gpuClk = scePowerGetGpuClockFrequency();

    SceKernelFreeMemorySizeInfo memInfo;
    memset(&memInfo, 0, sizeof(memInfo));
    memInfo.size = sizeof(memInfo);
    if (sceKernelGetFreeMemorySize(&memInfo) >= 0) {
        g_sysDiag.freeUserMem = (unsigned int)memInfo.size_user;
        g_sysDiag.freeCdram = (unsigned int)memInfo.size_cdram;
        g_sysDiag.freePhycont = (unsigned int)memInfo.size_phycont;
    }

    const char *vols[] = {"ux0:", "ur0:", "uma0:", "imc0:", "gro0:", "os0:", "vs0:", "sa0:"};
    for (size_t i = 0; i < sizeof(vols) / sizeof(vols[0]) && g_sysDiag.volumeCount < 8; i++) {
        SysDiagVolume *v = &g_sysDiag.volumes[g_sysDiag.volumeCount];
        safe_strncpy(v->name, vols[i], sizeof(v->name));

        SceIoDevInfo dinfo;
        memset(&dinfo, 0, sizeof(dinfo));
        int ok = (sceIoDevctl(vols[i], 0x3001, NULL, 0, &dinfo, sizeof(dinfo)) >= 0);
        if (ok && dinfo.max_size > 0) {
            v->mounted = 1;
            v->totalSize = (unsigned long long)dinfo.max_size;
            v->freeSize = (unsigned long long)dinfo.free_size;
        } else {
            uint64_t mx = 0, fr = 0;
            if (sceAppMgrGetDevInfo(vols[i], &mx, &fr) >= 0 && mx > 0) {
                v->mounted = 1;
                v->totalSize = (unsigned long long)mx;
                v->freeSize = (unsigned long long)fr;
            } else {
                SceIoStat st;
                if (sceIoGetstat(vols[i], &st) >= 0) v->mounted = 1;
            }
        }

        if (v->mounted) {
            if (v->totalSize > 0) {
                if (v->freeSize > v->totalSize) v->freeSize = v->totalSize;
                v->usedSize = v->totalSize - v->freeSize;
                v->usedPercent = (int)((v->usedSize * 100) / v->totalSize);
            }
            if (strcasecmp(vols[i], "ur0:") == 0 && v->freeSize > 0 && v->freeSize < 100ULL * 1024ULL * 1024ULL) {
                g_sysDiag.ur0LowSpace = 1;
            }
            g_sysDiag.volumeCount++;
        }
    }
}

static int analyzerDirCompareDesc(const void *a, const void *b) {
    const AnalyzerDirEntry *ea = (const AnalyzerDirEntry *)a;
    const AnalyzerDirEntry *eb = (const AnalyzerDirEntry *)b;
    if (ea->size > eb->size) return -1;
    if (ea->size < eb->size) return 1;
    return strcasecmp(ea->name, eb->name);
}

void analyzerBrowseDir(const char *dirPath) {
    g_analyzerDirEntryCount = 0;
    g_analyzerDirTruncated = 0;
    if (!dirPath || dirPath[0] == '\0') return;

    safe_strncpy(g_analyzerBrowsePath, dirPath, sizeof(g_analyzerBrowsePath));

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));
    size_t baseLen = strlen(dirPath);
    const char *sep = (baseLen > 0 && (dirPath[baseLen - 1] == '/' || dirPath[baseLen - 1] == ':')) ? "" : "/";

    initScanProgress(1);

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        if (g_analyzerDirEntryCount >= ANALYZER_DIR_ENTRIES) {
            g_analyzerDirTruncated = 1;
            break;
        }

        AnalyzerDirEntry *e = &g_analyzerDirEntries[g_analyzerDirEntryCount];
        memset(e, 0, sizeof(*e));
        safe_strncpy(e->name, dir.d_name, sizeof(e->name));
        safe_snprintf(e->fullPath, sizeof(e->fullPath), "%s%s%s", dirPath, sep, dir.d_name);
        e->isDir = SCE_S_ISDIR(dir.d_stat.st_mode);

        if (e->isDir) {
            e->size = calculateTempSizeRecursive(e->fullPath);
        } else {
            e->size = (unsigned long long)dir.d_stat.st_size;
        }

        e->deletable = (!safetyPathIsProtected(e->fullPath) &&
                        !safetyIsProtectedSystemFile(e->fullPath) &&
                        (!e->isDir || safetyCanRemoveDir(e->fullPath)) &&
                        !whitelistCheck(e->fullPath, NULL)) ? 1 : 0;
        g_analyzerDirEntryCount++;
    }

    sceIoDclose(dfd);

    if (g_analyzerDirEntryCount > 1) {
        qsort(g_analyzerDirEntries, (size_t)g_analyzerDirEntryCount, sizeof(AnalyzerDirEntry), analyzerDirCompareDesc);
    }
    updateScanProgress(1);
}

int analyzerDeleteEntry(const char *path) {
    if (!path || safetyPathIsProtected(path) || safetyIsProtectedSystemFile(path) || whitelistCheck(path, NULL)) return 0;

    SceIoStat st;
    int isDir = (sceIoGetstat(path, &st) >= 0 && SCE_S_ISDIR(st.st_mode));
    if (isDir && !safetyCanRemoveDir(path)) return 0;

    SafetyItem item;
    safetyItemInit(&item, path, isDir ? 0 : (unsigned long long)st.st_size, SAFETY_ORPHAN_NONE);
    item.user_selected = 1;
    safetyRecompute(&item);

    char reason[SAFETY_MAX_REASON];
    safetySetUserConfirmed(1);
    int ok = safetyVerifyDelete(&item, reason, sizeof(reason));
    if (!ok) {
        safetySetUserConfirmed(0);
        return 0;
    }

    unsigned long long sizeBefore = isDir ? calculateTempSizeRecursive(path) : (unsigned long long)st.st_size;
    sessionLogBegin("Analyzer Delete", isDryRunEnabled());
    resetDeletedFilesCount();
    resetQuarantinedFilesCount();

    int q = 0;
    if (isDir) {
        if (!safeRemoveOrQuarantineDir(path, sizeBefore, NULL, 0, &q)) {
            deleteRecursive(path);
        }
    } else {
        safeRemoveOrQuarantineFile(path, sizeBefore, NULL, 0, 1, &q);
    }

    int delCount = getDeletedFilesCount();
    int qCount = getQuarantinedFilesCount();
    safetySetUserConfirmed(0);
    sessionLogEnd(delCount, qCount, 0, 0, sizeBefore);

    if (delCount > 0 && !isDryRunEnabled()) {
        historyAppend(qCount > 0 ? "Analyzer Quar" : "Analyzer Delete", delCount, 0, 0, sizeBefore);
        invalidateSpaceCache();
        analyzerInvalidateCache();
        return 1;
    }
    return isDryRunEnabled() ? 1 : 0;
}

static int s_netSysmodsLoaded = 0;
static int s_netInited = 0;
static int s_httpInited = 0;
static unsigned char *s_netMemPool = NULL;

static void parseVersionTuple(const char *ver, int out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    if (!ver) return;
    while (*ver == ' ' || *ver == '\t' || *ver == 'v' || *ver == 'V') ver++;
    int idx = 0;
    while (*ver && idx < 4) {
        if (*ver >= '0' && *ver <= '9') {
            int val = 0;
            while (*ver >= '0' && *ver <= '9') {
                if (val < 100000) val = val * 10 + (*ver - '0');
                ver++;
            }
            out[idx++] = val;
        } else if (*ver == '.' || *ver == '-' || *ver == '_') {
            if (idx == 0) idx = 1;
            ver++;
        } else {
            break;
        }
    }
}

int updateCompareVersions(const char *vA, const char *vB) {
    int a[4];
    int b[4];
    parseVersionTuple(vA, a);
    parseVersionTuple(vB, b);
    for (int i = 0; i < 4; i++) {
        if (a[i] < b[i]) return -1;
        if (a[i] > b[i]) return 1;
    }
    return 0;
}

static const char *skipJsonWs(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *findJsonKeyInRange(const char *start, const char *end, const char *key) {
    if (!start || !end || !key) return NULL;
    size_t klen = strlen(key);
    const char *p = start;
    int inStr = 0;
    while (p < end) {
        if (*p == '\\' && inStr) {
            p += 2;
            continue;
        }
        if (*p == '"') {
            if (!inStr) {
                if ((size_t)(end - p - 1) > klen && strncmp(p + 1, key, klen) == 0 && p[1 + klen] == '"') {
                    const char *after = skipJsonWs(p + 2 + klen);
                    if (after < end && *after == ':') {
                        return skipJsonWs(after + 1);
                    }
                }
                inStr = 1;
            } else {
                inStr = 0;
            }
        }
        p++;
    }
    return NULL;
}

static int extractJsonStringVal(const char *valStart, char *out, int outSize) {
    if (!valStart || !out || outSize <= 0) return 0;
    out[0] = '\0';
    valStart = skipJsonWs(valStart);
    if (*valStart != '"') return 0;
    const char *p = valStart + 1;
    int w = 0;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) {
            char esc = *p++;
            if (esc == 'n' || esc == 'r') c = ' ';
            else if (esc == 't') c = ' ';
            else c = esc;
        }
        if ((unsigned char)c < 0x20) c = ' ';
        if (w < outSize - 1) {
            out[w++] = c;
        }
    }
    out[w] = '\0';
    return 1;
}

static unsigned long long extractJsonUintVal(const char *valStart) {
    if (!valStart) return 0;
    valStart = skipJsonWs(valStart);
    if (*valStart < '0' || *valStart > '9') return 0;
    return strtoull(valStart, NULL, 10);
}

int updateParseReleaseJson(const char *json, char *outTag, size_t tagSize, char *outUrl, size_t urlSize, unsigned long long *outAssetSize, char *outNotes, size_t notesSize) {
    if (!json || !outTag || tagSize == 0) return 0;
    outTag[0] = '\0';
    if (outUrl && urlSize > 0) outUrl[0] = '\0';
    if (outAssetSize) *outAssetSize = 0;
    if (outNotes && notesSize > 0) outNotes[0] = '\0';

    size_t jlen = strlen(json);
    const char *end = json + jlen;

    char tag[32] = {0};
    const char *v = findJsonKeyInRange(json, end, "tag_name");
    if (!v || !extractJsonStringVal(v, tag, sizeof(tag))) {
        v = findJsonKeyInRange(json, end, "name");
        if (!v || !extractJsonStringVal(v, tag, sizeof(tag))) return 0;
    }

    const char *cleanTag = tag;
    while (*cleanTag == ' ' || *cleanTag == 'v' || *cleanTag == 'V') cleanTag++;
    safe_strncpy(outTag, cleanTag, tagSize);
    if (outTag[0] == '\0') return 0;

    if (outNotes && notesSize > 0) {
        v = findJsonKeyInRange(json, end, "body");
        if (v) {
            extractJsonStringVal(v, outNotes, (int)notesSize);
        }
    }

    if (outUrl && urlSize > 0) {
        const char *assetsVal = findJsonKeyInRange(json, end, "assets");
        const char *scanStart = assetsVal ? assetsVal : json;
        const char *search = scanStart;
        char fallbackUrl[512] = {0};
        while (search < end) {
            const char *u = findJsonKeyInRange(search, end, "browser_download_url");
            if (!u) break;
            char urlBuf[512] = {0};
            if (extractJsonStringVal(u, urlBuf, sizeof(urlBuf))) {
                if (!fallbackUrl[0]) safe_strncpy(fallbackUrl, urlBuf, sizeof(fallbackUrl));
                size_t ulen = strlen(urlBuf);
                if (ulen > 4 && strcasecmp(urlBuf + ulen - 4, ".vpk") == 0) {
                    safe_strncpy(outUrl, urlBuf, urlSize);
                    if (outAssetSize) {
                        const char *szVal = findJsonKeyInRange(search, u, "size");
                        if (szVal) *outAssetSize = extractJsonUintVal(szVal);
                        if (*outAssetSize == 0) {
                            szVal = findJsonKeyInRange(u, end, "size");
                            if (szVal) *outAssetSize = extractJsonUintVal(szVal);
                        }
                    }
                    break;
                }
            }
            search = u + 4;
        }
        if (!outUrl[0] && fallbackUrl[0]) {
            safe_strncpy(outUrl, fallbackUrl, urlSize);
        }
    }

    return 1;
}

static int sslAcceptAllCb(unsigned int verifyEsrr, void * const sslCert[], int certNum, void *userArg) {
    return 0;
}

static int ensureNetworkReady(char *errBuf, int errSize) {
    if (!s_netSysmodsLoaded) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
        sceSysmoduleLoadModule(SCE_SYSMODULE_HTTP);
        sceSysmoduleLoadModule(SCE_SYSMODULE_SSL);
        sceSysmoduleLoadModule(SCE_SYSMODULE_HTTPS);
        s_netSysmodsLoaded = 1;
    }

    if (!s_netInited) {
        if (!s_netMemPool) {
            s_netMemPool = (unsigned char *)malloc(256 * 1024);
        }
        if (!s_netMemPool) {
            safe_strncpy(errBuf, "Out of network memory", errSize);
            return 0;
        }
        SceNetInitParam initParam;
        initParam.memory = s_netMemPool;
        initParam.size = 256 * 1024;
        initParam.flags = 0;
        int ret = sceNetInit(&initParam);
        if (ret < 0 && ret != (int)0x80410104) {
            snprintf(errBuf, (size_t)errSize, "Net init failed: 0x%08X", (unsigned int)ret);
            return 0;
        }
        ret = sceNetCtlInit();
        if (ret < 0 && ret != (int)0x80412104) {
            snprintf(errBuf, (size_t)errSize, "NetCtl init failed: 0x%08X", (unsigned int)ret);
            return 0;
        }
        s_netInited = 1;
    }

    int connState = 0;
    if (sceNetCtlInetGetState(&connState) < 0 || connState != SCE_NETCTL_STATE_CONNECTED) {
        safe_strncpy(errBuf, "Wi-Fi not connected", errSize);
        return 0;
    }

    if (!s_httpInited) {
        sceSslInit(256 * 1024);
        int hret = sceHttpInit(1024 * 1024);
        if (hret < 0 && hret != (int)0x80431002) {
            snprintf(errBuf, (size_t)errSize, "HTTP init failed: 0x%08X", (unsigned int)hret);
            return 0;
        }
        sceHttpsDisableOption(SCE_HTTPS_FLAG_SERVER_VERIFY | SCE_HTTPS_FLAG_CN_CHECK |
                              SCE_HTTPS_FLAG_NOT_AFTER_CHECK | SCE_HTTPS_FLAG_NOT_BEFORE_CHECK |
                              SCE_HTTPS_FLAG_KNOWN_CA_CHECK);
        s_httpInited = 1;
    }

    return 1;
}

static int httpOpenRequest(const char *url, int *outTmpl, int *outConn, int *outReq, int *outStatus, unsigned long long *outLen, char *errBuf, int errSize) {
    *outTmpl = -1;
    *outConn = -1;
    *outReq = -1;
    if (outStatus) *outStatus = 0;
    if (outLen) *outLen = 0;

    int tmpl = sceHttpCreateTemplate("PSV-Cleaner/1.19", SCE_HTTP_VERSION_1_1, 1);
    if (tmpl < 0) {
        snprintf(errBuf, (size_t)errSize, "HTTP template error: 0x%08X", (unsigned int)tmpl);
        return 0;
    }
    sceHttpSetAutoRedirect(tmpl, 1);
    sceHttpSetResolveTimeOut(tmpl, 10000000);
    sceHttpSetConnectTimeOut(tmpl, 15000000);
    sceHttpSetRecvTimeOut(tmpl, 30000000);
    sceHttpsSetSslCallback(tmpl, sslAcceptAllCb, NULL);

    int conn = sceHttpCreateConnectionWithURL(tmpl, url, 0);
    if (conn < 0) {
        sceHttpDeleteTemplate(tmpl);
        snprintf(errBuf, (size_t)errSize, "Connection failed: 0x%08X", (unsigned int)conn);
        return 0;
    }

    int req = sceHttpCreateRequestWithURL(conn, SCE_HTTP_METHOD_GET, url, 0);
    if (req < 0) {
        sceHttpDeleteConnection(conn);
        sceHttpDeleteTemplate(tmpl);
        snprintf(errBuf, (size_t)errSize, "Request create failed: 0x%08X", (unsigned int)req);
        return 0;
    }

    sceHttpAddRequestHeader(req, "User-Agent", "PSV-Cleaner/1.19", SCE_HTTP_HEADER_OVERWRITE);
    sceHttpAddRequestHeader(req, "Accept", "application/vnd.github+json", SCE_HTTP_HEADER_OVERWRITE);

    int sret = sceHttpSendRequest(req, NULL, 0);
    if (sret < 0) {
        sceHttpDeleteRequest(req);
        sceHttpDeleteConnection(conn);
        sceHttpDeleteTemplate(tmpl);
        snprintf(errBuf, (size_t)errSize, "Network error: 0x%08X", (unsigned int)sret);
        return 0;
    }

    int status = 0;
    sceHttpGetStatusCode(req, &status);
    if (outStatus) *outStatus = status;

    uint64_t clen = 0;
    if (sceHttpGetResponseContentLength(req, &clen) >= 0) {
        if (outLen) *outLen = (unsigned long long)clen;
    }

    *outTmpl = tmpl;
    *outConn = conn;
    *outReq = req;
    return 1;
}

static void httpCloseRequest(int tmpl, int conn, int req) {
    if (req >= 0) sceHttpDeleteRequest(req);
    if (conn >= 0) sceHttpDeleteConnection(conn);
    if (tmpl >= 0) sceHttpDeleteTemplate(tmpl);
}

static unsigned short readLe16(const unsigned char *p) {
    return (unsigned short)((unsigned int)p[0] | ((unsigned int)p[1] << 8));
}

static unsigned int readLe32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int verifyZipEntryData(SceUID zfd, unsigned int localOffset, unsigned short method,
                              unsigned int compSize, unsigned int uncompSize, unsigned int expectedCrc,
                              const char *destPath) {
    if (sceIoLseek(zfd, (SceOff)localOffset, SCE_SEEK_SET) < 0) return 0;
    unsigned char lfh[30];
    if (sceIoRead(zfd, lfh, 30) != 30) return 0;
    if (readLe32(lfh) != 0x04034b50U) return 0;
    unsigned short fnLen = readLe16(lfh + 26);
    unsigned short exLen = readLe16(lfh + 28);
    if (sceIoLseek(zfd, (SceOff)(localOffset + 30 + fnLen + exLen), SCE_SEEK_SET) < 0) return 0;

    SceUID outFd = -1;
    char tmpDest[MAX_PATH_LENGTH] = {0};
    if (destPath && destPath[0]) {
        safe_snprintf(tmpDest, sizeof(tmpDest), "%s.upd_tmp", destPath);
        outFd = sceIoOpen(tmpDest, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (outFd < 0) return -1;
    }

    unsigned char *inBuf = (unsigned char *)malloc(32768);
    unsigned char *outBuf = (unsigned char *)malloc(32768);
    if (!inBuf || !outBuf) {
        if (inBuf) free(inBuf);
        if (outBuf) free(outBuf);
        if (outFd >= 0) {
            sceIoClose(outFd);
            sceIoRemove(tmpDest);
        }
        return 0;
    }

    uLong runningCrc = crc32(0L, Z_NULL, 0);
    int ok = 1;

    if (method == 0) {
        unsigned int left = compSize;
        unsigned int totalWritten = 0;
        while (left > 0) {
            unsigned int chunk = left > 32768 ? 32768 : left;
            int rd = sceIoRead(zfd, inBuf, chunk);
            if (rd <= 0) {
                ok = 0;
                break;
            }
            runningCrc = crc32(runningCrc, inBuf, (uInt)rd);
            if (outFd >= 0 && sceIoWrite(outFd, inBuf, (SceSize)rd) != rd) {
                ok = 0;
                break;
            }
            left -= (unsigned int)rd;
            totalWritten += (unsigned int)rd;
        }
        if (totalWritten != uncompSize) ok = 0;
    } else if (method == 8) {
        z_stream strm;
        memset(&strm, 0, sizeof(strm));
        if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) {
            ok = 0;
        } else {
            unsigned int left = compSize;
            unsigned long totalOut = 0;
            int zret = Z_OK;
            while (left > 0 || zret == Z_OK) {
                if (strm.avail_in == 0 && left > 0) {
                    unsigned int chunk = left > 32768 ? 32768 : left;
                    int rd = sceIoRead(zfd, inBuf, chunk);
                    if (rd <= 0) {
                        ok = 0;
                        break;
                    }
                    left -= (unsigned int)rd;
                    strm.next_in = inBuf;
                    strm.avail_in = (uInt)rd;
                }
                strm.next_out = outBuf;
                strm.avail_out = 32768;
                zret = inflate(&strm, Z_NO_FLUSH);
                if (zret != Z_OK && zret != Z_STREAM_END) {
                    ok = 0;
                    break;
                }
                unsigned int produced = 32768 - strm.avail_out;
                if (produced > 0) {
                    runningCrc = crc32(runningCrc, outBuf, (uInt)produced);
                    if (outFd >= 0 && sceIoWrite(outFd, outBuf, (SceSize)produced) != (int)produced) {
                        ok = 0;
                        break;
                    }
                    totalOut += produced;
                }
                if (zret == Z_STREAM_END) break;
            }
            if (zret != Z_STREAM_END || totalOut != uncompSize) ok = 0;
            inflateEnd(&strm);
        }
    } else {
        ok = 0;
    }

    free(inBuf);
    free(outBuf);

    if (ok && (unsigned int)runningCrc != expectedCrc) ok = 0;

    if (outFd >= 0) {
        sceIoClose(outFd);
        if (ok) {
            sceIoRemove(destPath);
            if (sceIoRename(tmpDest, destPath) < 0) {
                sceIoRemove(tmpDest);
                ok = -1;
            }
        } else {
            sceIoRemove(tmpDest);
        }
    }
    return ok;
}

static int isSafeRelPath(const char *name) {
    if (!name || name[0] == '\0' || name[0] == '/') return 0;
    if (strstr(name, "..") != NULL) return 0;
    return 1;
}

static int installVerifiedVpk(const char *vpkPath, int *outInstalledDirect, char *errBuf, int errSize) {
    *outInstalledDirect = 0;
    SceUID zfd = sceIoOpen(vpkPath, SCE_O_RDONLY, 0777);
    if (zfd < 0) {
        safe_strncpy(errBuf, "Cannot open downloaded VPK", errSize);
        return 0;
    }

    SceOff fileSize = sceIoLseek(zfd, 0, SCE_SEEK_END);
    if (fileSize < 22) {
        sceIoClose(zfd);
        safe_strncpy(errBuf, "Downloaded VPK too small", errSize);
        return 0;
    }

    unsigned int tailSize = (fileSize > 65558) ? 65558U : (unsigned int)fileSize;
    unsigned char *tail = (unsigned char *)malloc(tailSize);
    if (!tail) {
        sceIoClose(zfd);
        safe_strncpy(errBuf, "Memory allocation error", errSize);
        return 0;
    }

    sceIoLseek(zfd, fileSize - (SceOff)tailSize, SCE_SEEK_SET);
    int tailRead = sceIoRead(zfd, tail, tailSize);
    int eocdPos = -1;
    if (tailRead >= 22) {
        for (int i = tailRead - 22; i >= 0; i--) {
            if (tail[i] == 0x50 && tail[i + 1] == 0x4b && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) {
                eocdPos = i;
                break;
            }
        }
    }

    if (eocdPos < 0) {
        free(tail);
        sceIoClose(zfd);
        safe_strncpy(errBuf, "Invalid VPK archive (missing EOCD)", errSize);
        return 0;
    }

    unsigned short totalEntries = readLe16(tail + eocdPos + 10);
    unsigned int cdSize = readLe32(tail + eocdPos + 12);
    unsigned int cdOffset = readLe32(tail + eocdPos + 16);
    free(tail);

    if (totalEntries == 0 || cdSize == 0 || (SceOff)cdOffset + (SceOff)cdSize > fileSize || cdSize > 2 * 1024 * 1024) {
        sceIoClose(zfd);
        safe_strncpy(errBuf, "Invalid VPK directory table", errSize);
        return 0;
    }

    unsigned char *cd = (unsigned char *)malloc(cdSize);
    if (!cd) {
        sceIoClose(zfd);
        safe_strncpy(errBuf, "Memory allocation error", errSize);
        return 0;
    }

    sceIoLseek(zfd, (SceOff)cdOffset, SCE_SEEK_SET);
    if (sceIoRead(zfd, cd, cdSize) != (int)cdSize) {
        free(cd);
        sceIoClose(zfd);
        safe_strncpy(errBuf, "Failed reading VPK table", errSize);
        return 0;
    }

    int hasEboot = 0;
    unsigned int pos = 0;
    for (unsigned short i = 0; i < totalEntries && pos + 46 <= cdSize; i++) {
        if (readLe32(cd + pos) != 0x02014b50U) {
            free(cd);
            sceIoClose(zfd);
            safe_strncpy(errBuf, "Corrupt VPK directory entry", errSize);
            return 0;
        }
        unsigned short method = readLe16(cd + pos + 10);
        unsigned int crc = readLe32(cd + pos + 16);
        unsigned int compSize = readLe32(cd + pos + 20);
        unsigned int uncompSize = readLe32(cd + pos + 24);
        unsigned short fnLen = readLe16(cd + pos + 28);
        unsigned short exLen = readLe16(cd + pos + 30);
        unsigned short cmLen = readLe16(cd + pos + 32);
        unsigned int localOffset = readLe32(cd + pos + 42);
        if (pos + 46 + fnLen + exLen + cmLen > cdSize) break;

        char entryName[256];
        int copyLen = fnLen < 255 ? fnLen : 255;
        memcpy(entryName, cd + pos + 46, (size_t)copyLen);
        entryName[copyLen] = '\0';

        int isDir = (copyLen > 0 && entryName[copyLen - 1] == '/');
        if (!isDir) {
            if (!isSafeRelPath(entryName)) {
                free(cd);
                sceIoClose(zfd);
                safe_strncpy(errBuf, "Unsafe path inside VPK", errSize);
                return 0;
            }
            if (strcasecmp(entryName, "eboot.bin") == 0 && uncompSize > 16384) hasEboot = 1;
            if (verifyZipEntryData(zfd, localOffset, method, compSize, uncompSize, crc, NULL) != 1) {
                free(cd);
                sceIoClose(zfd);
                safe_strncpy(errBuf, "VPK CRC verification failed", errSize);
                return 0;
            }
        }
        pos += 46U + fnLen + exLen + cmLen;
    }

    if (!hasEboot) {
        free(cd);
        sceIoClose(zfd);
        safe_strncpy(errBuf, "VPK missing valid eboot.bin", errSize);
        return 0;
    }

    sceAppMgrUmount("app0:");
    int directOk = 1;
    pos = 0;
    for (unsigned short i = 0; i < totalEntries && pos + 46 <= cdSize && directOk; i++) {
        unsigned short method = readLe16(cd + pos + 10);
        unsigned int crc = readLe32(cd + pos + 16);
        unsigned int compSize = readLe32(cd + pos + 20);
        unsigned int uncompSize = readLe32(cd + pos + 24);
        unsigned short fnLen = readLe16(cd + pos + 28);
        unsigned short exLen = readLe16(cd + pos + 30);
        unsigned short cmLen = readLe16(cd + pos + 32);
        unsigned int localOffset = readLe32(cd + pos + 42);

        char entryName[256];
        int copyLen = fnLen < 255 ? fnLen : 255;
        memcpy(entryName, cd + pos + 46, (size_t)copyLen);
        entryName[copyLen] = '\0';

        int isDir = (copyLen > 0 && entryName[copyLen - 1] == '/');
        if (!isDir && (strcasecmp(entryName, "eboot.bin") == 0 || strncasecmp(entryName, "sce_sys/", 8) == 0)) {
            char destPath[MAX_PATH_LENGTH];
            safe_snprintf(destPath, sizeof(destPath), "%s/%s", APP_SELF_INSTALL_DIR, entryName);
            char parentDir[MAX_PATH_LENGTH];
            safe_strncpy(parentDir, destPath, sizeof(parentDir));
            char *sl = strrchr(parentDir, '/');
            if (sl) {
                *sl = '\0';
                ensureDirRecursive(parentDir);
            }
            if (verifyZipEntryData(zfd, localOffset, method, compSize, uncompSize, crc, destPath) != 1) {
                directOk = 0;
            }
        }
        pos += 46U + fnLen + exLen + cmLen;
    }

    free(cd);
    sceIoClose(zfd);

    if (directOk) {
        *outInstalledDirect = 1;
        return 1;
    }

    SceUID src = sceIoOpen(vpkPath, SCE_O_RDONLY, 0777);
    if (src >= 0) {
        SceUID dst = sceIoOpen(UPDATE_FALLBACK_VPK, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (dst >= 0) {
            unsigned char *cpBuf = (unsigned char *)malloc(32768);
            if (cpBuf) {
                int r;
                while ((r = sceIoRead(src, cpBuf, 32768)) > 0) {
                    sceIoWrite(dst, cpBuf, (SceSize)r);
                }
                free(cpBuf);
            }
            sceIoClose(dst);
        }
        sceIoClose(src);
    }
    *outInstalledDirect = 0;
    return 1;
}

void updateCheckRun() {
    memset(&g_updateState, 0, sizeof(g_updateState));
    safe_strncpy(g_updateState.currentVer, APP_CURRENT_VERSION, sizeof(g_updateState.currentVer));
    g_updateState.checking = 1;
    safe_strncpy(g_updateState.statusMsg, "Checking GitHub...", sizeof(g_updateState.statusMsg));

    char err[128] = {0};
    if (!ensureNetworkReady(err, sizeof(err))) {
        g_updateState.checking = 0;
        g_updateState.hasChecked = 1;
        g_updateState.netError = 1;
        safe_strncpy(g_updateState.statusMsg, err, sizeof(g_updateState.statusMsg));
        return;
    }

    int tmpl = -1, conn = -1, req = -1, httpStatus = 0;
    unsigned long long clen = 0;
    if (!httpOpenRequest(UPDATE_RELEASE_URL, &tmpl, &conn, &req, &httpStatus, &clen, err, sizeof(err))) {
        g_updateState.checking = 0;
        g_updateState.hasChecked = 1;
        g_updateState.netError = 1;
        safe_strncpy(g_updateState.statusMsg, err, sizeof(g_updateState.statusMsg));
        return;
    }

    if (httpStatus != 200) {
        httpCloseRequest(tmpl, conn, req);
        snprintf(g_updateState.statusMsg, sizeof(g_updateState.statusMsg), "GitHub HTTP %d", httpStatus);
        g_updateState.checking = 0;
        g_updateState.hasChecked = 1;
        g_updateState.netError = 1;
        return;
    }

    size_t cap = 128 * 1024;
    char *json = (char *)malloc(cap);
    if (!json) {
        httpCloseRequest(tmpl, conn, req);
        safe_strncpy(g_updateState.statusMsg, "Out of memory", sizeof(g_updateState.statusMsg));
        g_updateState.checking = 0;
        g_updateState.hasChecked = 1;
        g_updateState.netError = 1;
        return;
    }

    size_t total = 0;
    while (total + 1 < cap) {
        int rd = sceHttpReadData(req, json + total, (unsigned int)(cap - 1 - total));
        if (rd <= 0) break;
        total += (size_t)rd;
    }
    json[total] = '\0';
    httpCloseRequest(tmpl, conn, req);

    int ok = updateParseReleaseJson(json,
                                    g_updateState.latestVer, sizeof(g_updateState.latestVer),
                                    g_updateState.downloadUrl, sizeof(g_updateState.downloadUrl),
                                    &g_updateState.expectedSize,
                                    g_updateState.releaseNotes, sizeof(g_updateState.releaseNotes));
    free(json);

    g_updateState.checking = 0;
    g_updateState.hasChecked = 1;

    if (!ok) {
        safe_strncpy(g_updateState.statusMsg, "Invalid release JSON", sizeof(g_updateState.statusMsg));
        g_updateState.netError = 1;
        return;
    }

    g_updateState.updateAvailable = (updateCompareVersions(g_updateState.latestVer, APP_CURRENT_VERSION) > 0) ? 1 : 0;
    g_updateState.netError = 0;

    if (g_updateState.updateAvailable) {
        snprintf(g_updateState.statusMsg, sizeof(g_updateState.statusMsg),
                 "Update v%.15s available!", g_updateState.latestVer);
    } else {
        snprintf(g_updateState.statusMsg, sizeof(g_updateState.statusMsg),
                 "Up to date (v%.15s)", g_updateState.currentVer);
    }
}

void updateDownloadAndInstall() {
    if (!g_updateState.downloadUrl[0]) {
        safe_strncpy(g_updateState.statusMsg, "No VPK URL found", sizeof(g_updateState.statusMsg));
        g_updateState.netError = 1;
        return;
    }

    g_updateState.downloading = 1;
    g_updateState.netError = 0;
    g_updateState.downloadedBytes = 0;
    g_updateState.downloadPct = 0;
    g_updateState.installedDirect = 0;
    g_updateState.savedVpkPath[0] = '\0';
    safe_strncpy(g_updateState.statusMsg, "Connecting...", sizeof(g_updateState.statusMsg));

    char err[128] = {0};
    if (!ensureNetworkReady(err, sizeof(err))) {
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        safe_strncpy(g_updateState.statusMsg, err, sizeof(g_updateState.statusMsg));
        return;
    }

    int tmpl = -1, conn = -1, req = -1, httpStatus = 0;
    unsigned long long clen = 0;
    if (!httpOpenRequest(g_updateState.downloadUrl, &tmpl, &conn, &req, &httpStatus, &clen, err, sizeof(err))) {
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        safe_strncpy(g_updateState.statusMsg, err, sizeof(g_updateState.statusMsg));
        return;
    }

    if (httpStatus != 200) {
        httpCloseRequest(tmpl, conn, req);
        snprintf(g_updateState.statusMsg, sizeof(g_updateState.statusMsg), "Download HTTP %d", httpStatus);
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        return;
    }

    if (clen > 0) g_updateState.expectedSize = clen;
    ensureDirRecursive(UPDATE_DIR);
    sceIoRemove(UPDATE_VPK_PATH);

    SceUID outFd = sceIoOpen(UPDATE_VPK_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (outFd < 0) {
        httpCloseRequest(tmpl, conn, req);
        safe_strncpy(g_updateState.statusMsg, "Cannot create VPK file", sizeof(g_updateState.statusMsg));
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        return;
    }

    unsigned char *buf = (unsigned char *)malloc(65536);
    if (!buf) {
        sceIoClose(outFd);
        sceIoRemove(UPDATE_VPK_PATH);
        httpCloseRequest(tmpl, conn, req);
        safe_strncpy(g_updateState.statusMsg, "Out of memory", sizeof(g_updateState.statusMsg));
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        return;
    }

    safe_strncpy(g_updateState.statusMsg, "Downloading VPK...", sizeof(g_updateState.statusMsg));
    int dlOk = 1;
    char failMsg[128] = {0};
    while (!isEmergencyStopRequested()) {
        int rd = sceHttpReadData(req, buf, 65536);
        if (rd < 0) {
            dlOk = 0;
            snprintf(failMsg, sizeof(failMsg), "Download failed: 0x%08X", (unsigned int)rd);
            break;
        }
        if (rd == 0) break;
        if (sceIoWrite(outFd, buf, (SceSize)rd) != rd) {
            dlOk = 0;
            safe_strncpy(failMsg, "Write error on ux0:", sizeof(failMsg));
            break;
        }
        g_updateState.downloadedBytes += (unsigned long long)rd;
        if (g_updateState.expectedSize > 0) {
            int p = (int)((g_updateState.downloadedBytes * 100ULL) / g_updateState.expectedSize);
            if (p > 100) p = 100;
            g_updateState.downloadPct = p;
        }
    }

    free(buf);
    sceIoClose(outFd);
    httpCloseRequest(tmpl, conn, req);

    if (isEmergencyStopRequested()) {
        sceIoRemove(UPDATE_VPK_PATH);
        safe_strncpy(g_updateState.statusMsg, "Update cancelled", sizeof(g_updateState.statusMsg));
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        return;
    }

    if (!dlOk || g_updateState.downloadedBytes < 1024) {
        sceIoRemove(UPDATE_VPK_PATH);
        safe_strncpy(g_updateState.statusMsg, failMsg[0] ? failMsg : "Incomplete download", sizeof(g_updateState.statusMsg));
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        return;
    }

    safe_strncpy(g_updateState.statusMsg, "Verifying & installing...", sizeof(g_updateState.statusMsg));
    int direct = 0;
    if (!installVerifiedVpk(UPDATE_VPK_PATH, &direct, err, sizeof(err))) {
        sceIoRemove(UPDATE_VPK_PATH);
        safe_strncpy(g_updateState.statusMsg, err, sizeof(g_updateState.statusMsg));
        g_updateState.downloading = 0;
        g_updateState.netError = 1;
        return;
    }

    g_updateState.downloading = 0;
    g_updateState.netError = 0;
    g_updateState.downloadPct = 100;
    g_updateState.installedDirect = direct;
    if (direct) {
        sceIoRemove(UPDATE_VPK_PATH);
        safe_strncpy(g_updateState.statusMsg, "Installed! Press X to restart.", sizeof(g_updateState.statusMsg));
    } else {
        safe_strncpy(g_updateState.savedVpkPath, UPDATE_FALLBACK_VPK, sizeof(g_updateState.savedVpkPath));
        safe_strncpy(g_updateState.statusMsg, "Saved VPK to ux0:data/PSV_Cleaner/", sizeof(g_updateState.statusMsg));
    }
}
