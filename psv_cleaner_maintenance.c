#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/devctl.h>
#include <psp2/appmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include "psv_cleaner_core.h"
#include "psv_cleaner_tools.h"

#define SCAN_INITIAL_SLOTS 512
#define SCAN_MAX_SLOTS 16384
#define SCAN_YIELD_INTERVAL 384

static const char *ANALYZER_VOLUMES[] = {"ux0:", "ur0:", "uma0:", "imc0:"};

static const char *ANALYZER_CATEGORY_NAMES[ANALYZER_MAX_CATEGORIES] = {
    "app", "appmeta", "data", "addcont", "patch", "license", "tai", "temp", "other"
};

static const char *DUMP_SEARCH_ROOTS[] = {
    "ux0:data/", "ux0:temp/", "ux0:cache/", "ux0:log/",
    "ur0:data/", "ur0:temp/",
    "uma0:data/", "uma0:temp/",
    "imc0:data/", "imc0:temp/"
};

static const char *UNIVERSAL_SUBDIRS[] = {
    "cache", "caches", "temp", "tmp", "logs", "log",
    "shader_cache", "shadercache", "shaderlog",
    "crash", "dumps", "crash_dumps", ".cache", ".thumbnails"
};

AnalyzerVolumeState g_analyzerVolumes[ANALYZER_MAX_VOLUMES];
volatile int g_analyzerVolumeCount = 0;
volatile int g_analyzerActiveVolume = 0;
char g_analyzerBrowsePath[MAX_PATH_LENGTH] = "";
int g_analyzerPathDepth = 0;
AnalyzerDirEntry g_analyzerDirEntries[ANALYZER_DIR_ENTRIES];
volatile int g_analyzerDirEntryCount = 0;
volatile int g_analyzerDirTruncated = 0;

SmartCleanPlan g_smartCleanPlan;
CleanScanStats g_smartCleanStats;
CleanReport g_cleanReport;

SafetyItem g_orphanItems[ORPHAN_MAX_ITEMS];
volatile int g_orphanItemCount = 0;
volatile int g_orphanTruncated = 0;
volatile int g_orphanSkipped = 0;
volatile int g_orphanProtected = 0;

static int analyzerCategoryIndex(const char *name) {
    if (strcasecmp(name, "app") == 0) return 0;
    if (strcasecmp(name, "appmeta") == 0) return 1;
    if (strcasecmp(name, "data") == 0) return 2;
    if (strcasecmp(name, "addcont") == 0) return 3;
    if (strcasecmp(name, "patch") == 0) return 4;
    if (strcasecmp(name, "license") == 0) return 5;
    if (strcasecmp(name, "tai") == 0) return 6;
    if (strcasecmp(name, "temp") == 0 || strcasecmp(name, "cache") == 0 ||
        strcasecmp(name, "log") == 0 || strcasecmp(name, "ptmp") == 0) return 7;
    return 8;
}

static void analyzerAddTopDir(AnalyzerVolumeState *state, const char *name, unsigned long long size) {
    int insertAt = state->topDirCount;

    for (int i = 0; i < state->topDirCount; i++) {
        if (size > state->topDirs[i].size) {
            insertAt = i;
            break;
        }
    }

    if (insertAt >= ANALYZER_TOP_DIRS) return;

    int last = state->topDirCount < ANALYZER_TOP_DIRS ? state->topDirCount : ANALYZER_TOP_DIRS - 1;

    for (int i = last; i > insertAt; i--) {
        state->topDirs[i] = state->topDirs[i - 1];
    }

    safe_strncpy(state->topDirs[insertAt].name, name, sizeof(state->topDirs[insertAt].name));
    state->topDirs[insertAt].size = size;

    if (state->topDirCount < ANALYZER_TOP_DIRS) state->topDirCount++;
}

static void analyzerReadVolumeInfo(const char *vol, AnalyzerVolumeState *state) {
    SceIoDevInfo info;
    memset(&info, 0, sizeof(info));

    int available = 0;
    if (sceIoDevctl(vol, 0x3001, NULL, 0, &info, sizeof(info)) >= 0) {
        available = 1;
        state->totalSize = (unsigned long long)info.max_size;
        state->freeSize = (unsigned long long)info.free_size;
    }

    if (!available || state->totalSize == 0) {
        uint64_t maxSz = 0, freeSz = 0;
        if (sceAppMgrGetDevInfo(vol, &maxSz, &freeSz) >= 0 && maxSz > 0) {
            available = 1;
            state->totalSize = (unsigned long long)maxSz;
            state->freeSize = (unsigned long long)freeSz;
        }
    }

    if (!available) {
        SceIoStat stat;
        if (sceIoGetstat(vol, &stat) < 0) {
            state->available = 0;
            return;
        }
        available = 1;
    }

    state->available = available;
    if (state->totalSize > 0) {
        if (state->freeSize > state->totalSize) state->freeSize = state->totalSize;
        state->usedSize = state->totalSize - state->freeSize;
        state->usedPercent = (int)((state->usedSize * 100) / state->totalSize);
    }
}

void analyzerPrepare() {
    int count = 0;

    for (size_t i = 0; i < sizeof(ANALYZER_VOLUMES) / sizeof(ANALYZER_VOLUMES[0]); i++) {
        if (count >= ANALYZER_MAX_VOLUMES) break;

        AnalyzerVolumeState *state = &g_analyzerVolumes[count];
        int prevScanned = state->scanned;
        if (!prevScanned) {
            memset(state, 0, sizeof(*state));
        }
        safe_strncpy(state->volume, ANALYZER_VOLUMES[i], sizeof(state->volume));
        analyzerReadVolumeInfo(ANALYZER_VOLUMES[i], state);
        if (!state->available) continue;

        count++;
    }

    g_analyzerVolumeCount = count;
    if (g_analyzerActiveVolume >= count) g_analyzerActiveVolume = 0;
}

void analyzerInvalidateCache() {
    for (int i = 0; i < ANALYZER_MAX_VOLUMES; i++) {
        g_analyzerVolumes[i].scanned = 0;
    }
    analyzerPrepare();
}

typedef int (*ScanFileFn)(void *ctx, const char *path, unsigned long long size);

typedef struct {
    char path[SAFETY_MAX_PATH];
    int isLeave;
} ScanSlot;

typedef struct {
    ScanFileFn fileFn;
    void *ctx;
    int allowDelete;
    int allowQuarantine;
    int mode;
    int partial;
    unsigned long long filesSeen;
    unsigned long long filesIgnored;
    unsigned long long filesSkipped;
    unsigned long long filesFailed;
    unsigned long long filesDeleted;
    unsigned long long filesQuarantined;
    unsigned long long dirsFailed;
    unsigned long long dirsDeleted;
    unsigned long long bytesDeleted;
    ScanSlot *slots;
    int slotTop;
    int slotCapacity;
    unsigned int yieldCounter;
} ScanWalker;

static int scanPushSlot(ScanWalker *walker, const char *path, int isLeave) {
    if (walker->slotTop >= walker->slotCapacity) {
        if (walker->slotCapacity >= SCAN_MAX_SLOTS) {
            walker->partial = 1;
            return 0;
        }
        int newCap = walker->slotCapacity ? walker->slotCapacity * 2 : SCAN_INITIAL_SLOTS;
        if (newCap > SCAN_MAX_SLOTS) newCap = SCAN_MAX_SLOTS;
        ScanSlot *ns = (ScanSlot *)realloc(walker->slots, sizeof(ScanSlot) * newCap);
        if (!ns) {
            walker->partial = 1;
            return 0;
        }
        walker->slots = ns;
        walker->slotCapacity = newCap;
    }

    safe_strncpy(walker->slots[walker->slotTop].path, path, sizeof(walker->slots[walker->slotTop].path));
    walker->slots[walker->slotTop].isLeave = isLeave;
    walker->slotTop++;
    return 1;
}

static void scanFreeWalker(ScanWalker *walker) {
    if (walker->slots) {
        free(walker->slots);
        walker->slots = NULL;
    }
    walker->slotTop = 0;
    walker->slotCapacity = 0;
}

static void scanHandleFile(ScanWalker *walker, const char *path, unsigned long long size) {
    int action = 0;

    walker->filesSeen++;

    if (walker->fileFn) {
        action = walker->fileFn(walker->ctx, path, size);
    }

    if (action == 1) {
        if (!walker->allowDelete) {
            walker->filesIgnored++;
            return;
        }

        if (isDryRunEnabled()) {
            walker->filesDeleted++;
            walker->bytesDeleted += size;
            incrementDeletedFilesCount();
            sessionLogEntry("DRY-RUN", path, size, "smart/orphan");
            return;
        }

        if (walker->allowQuarantine && isQuarantineEnabled() && size <= QUARANTINE_MAX_ITEM_BYTES &&
            strncasecmp(path, "ux0:", 4) == 0 &&
            strncasecmp(path, "ux0:data/PSV_Cleaner/", 21) != 0) {
            if (quarantineMoveItem(path, size, 0)) {
                walker->filesDeleted++;
                walker->filesQuarantined++;
                walker->bytesDeleted += size;
                incrementQuarantinedFilesCount();
                incrementDeletedFilesCount();
                sessionLogEntry("QUARANTINE", path, size, "smart/orphan");
                return;
            }
        }

        if (sceIoRemove(path) >= 0) {
            walker->filesDeleted++;
            walker->bytesDeleted += size;
            incrementDeletedFilesCount();
            sessionLogEntry("DELETE", path, size, "smart/orphan");
            return;
        }

        walker->filesFailed++;
        sessionLogEntry("FAIL", path, size, "io remove failed");
        return;
    }

    if (action == 2) {
        walker->filesSkipped++;
        return;
    }

    walker->filesIgnored++;
}

static void scanTree(ScanWalker *walker, const char *root) {
    if (!scanPushSlot(walker, root, 0)) return;

    while (walker->slotTop > 0) {
        if (isEmergencyStopRequested()) {
            walker->partial = 1;
            break;
        }

        walker->slotTop--;
        ScanSlot slot;
        memcpy(&slot, &walker->slots[walker->slotTop], sizeof(slot));

        if (slot.isLeave) {
            if (walker->allowDelete && !isDryRunEnabled() &&
                safetyCanRemoveDir(slot.path) && !whitelistCheck(slot.path, NULL)) {
                if (sceIoRmdir(slot.path) >= 0) walker->dirsDeleted++;
                else walker->dirsFailed++;
            }
            continue;
        }

        if (whitelistCheck(slot.path, NULL)) {
            walker->filesSkipped++;
            continue;
        }

        SceUID dfd = sceIoDopen(slot.path);
        if (dfd < 0) {
            SceIoStat stat;
            if (sceIoGetstat(slot.path, &stat) >= 0 && !SCE_S_ISDIR(stat.st_mode)) {
                scanHandleFile(walker, slot.path, (unsigned long long)stat.st_size);
            } else {
                walker->filesSkipped++;
            }
            continue;
        }

        int hasSubdir = 0;
        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));

        if (!walker->allowDelete) {
            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) {
                    walker->partial = 1;
                    break;
                }

                if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

                char child[SAFETY_MAX_PATH];
                safe_snprintf(child, sizeof(child), "%s%s%s", slot.path,
                              (slot.path[strlen(slot.path) - 1] == '/') ? "" : "/",
                              dir.d_name);

                if (whitelistCheck(child, NULL)) {
                    walker->filesSkipped++;
                    continue;
                }

                if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
                    scanPushSlot(walker, child, 0);
                } else {
                    scanHandleFile(walker, child, (unsigned long long)dir.d_stat.st_size);
                }
            }
            sceIoDclose(dfd);
        } else {
            typedef struct {
                char *name;
                int isDir;
                unsigned long long size;
            } CollectedEntry;

            CollectedEntry *entries = NULL;
            int count = 0, capacity = 0;

            while (sceIoDread(dfd, &dir) > 0) {
                if (isEmergencyStopRequested()) {
                    walker->partial = 1;
                    break;
                }

                if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

                if (count >= capacity) {
                    int newCap = capacity ? capacity * 2 : 64;
                    CollectedEntry *newEntries = (CollectedEntry *)realloc(entries, newCap * sizeof(CollectedEntry));
                    if (!newEntries) break;
                    entries = newEntries;
                    capacity = newCap;
                }

                entries[count].name = strdup(dir.d_name);
                if (entries[count].name) {
                    entries[count].isDir = SCE_S_ISDIR(dir.d_stat.st_mode);
                    entries[count].size = (unsigned long long)dir.d_stat.st_size;
                    count++;
                }
            }
            sceIoDclose(dfd);

            for (int i = 0; i < count; i++) {
                if (isEmergencyStopRequested()) {
                    walker->partial = 1;
                    free(entries[i].name);
                    continue;
                }

                char child[SAFETY_MAX_PATH];
                safe_snprintf(child, sizeof(child), "%s%s%s", slot.path,
                              (slot.path[strlen(slot.path) - 1] == '/') ? "" : "/",
                              entries[i].name);

                if (whitelistCheck(child, NULL)) {
                    walker->filesSkipped++;
                } else if (entries[i].isDir) {
                    if (!hasSubdir) {
                        hasSubdir = 1;
                        scanPushSlot(walker, slot.path, 1);
                    }
                    scanPushSlot(walker, child, 0);
                } else {
                    scanHandleFile(walker, child, entries[i].size);
                }

                free(entries[i].name);
            }

            if (entries) free(entries);

            if (!hasSubdir && !isDryRunEnabled() &&
                safetyCanRemoveDir(slot.path) && !whitelistCheck(slot.path, NULL)) {
                if (sceIoRmdir(slot.path) >= 0) walker->dirsDeleted++;
                else walker->dirsFailed++;
            }
        }

        walker->yieldCounter++;
        if ((walker->yieldCounter % SCAN_YIELD_INTERVAL) == 0) {
            sceKernelDelayThread(1000);
        }
    }

    scanFreeWalker(walker);
}

typedef struct {
    unsigned long long total;
} MeasureContext;

static int measureFile(void *ctx, const char *path, unsigned long long size) {
    (void)path;
    ((MeasureContext *)ctx)->total += size;
    return 0;
}

static unsigned long long measurePath(const char *path) {
    ScanWalker walker;
    MeasureContext ctx;

    memset(&walker, 0, sizeof(walker));
    memset(&ctx, 0, sizeof(ctx));

    walker.fileFn = measureFile;
    walker.ctx = &ctx;

    scanTree(&walker, path);

    return ctx.total;
}

static int analyzerCountRootEntries(const char *volume) {
    SceUID dfd = sceIoDopen(volume);
    if (dfd < 0) return 0;

    int count = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
        count++;
    }

    sceIoDclose(dfd);
    return count;
}

void analyzerScanVolume(int index) {
    if (index < 0 || index >= g_analyzerVolumeCount) return;

    AnalyzerVolumeState *state = &g_analyzerVolumes[index];
    analyzerReadVolumeInfo(state->volume, state);

    if (state->scanned) {
        analyzerBrowseDir(state->volume);
        g_analyzerPathDepth = 0;
        return;
    }

    state->partial = 0;
    state->topDirCount = 0;
    state->categoryCount = ANALYZER_MAX_CATEGORIES;

    for (int k = 0; k < ANALYZER_MAX_CATEGORIES; k++) {
        safe_strncpy(state->categories[k].name, ANALYZER_CATEGORY_NAMES[k], sizeof(state->categories[k].name));
        state->categories[k].size = 0;
    }

    int totalEntries = analyzerCountRootEntries(state->volume);
    initScanProgress(totalEntries > 0 ? totalEntries : 1);

    SceUID dfd = sceIoDopen(state->volume);
    if (dfd < 0) {
        state->partial = 1;
        updateScanProgress(1);
        return;
    }

    int processed = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    char rootPrefix[SAFETY_MAX_PATH];
    safe_snprintf(rootPrefix, sizeof(rootPrefix), "%s%s", state->volume,
                  (state->volume[strlen(state->volume) - 1] == '/') ? "" : "/");

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) {
            state->partial = 1;
            break;
        }

        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        char fullPath[SAFETY_MAX_PATH];
        safe_strncpy(fullPath, rootPrefix, sizeof(fullPath));
        safe_strncat(fullPath, dir.d_name, sizeof(fullPath));

        unsigned long long size = 0;
        if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
            size = measurePath(fullPath);
        } else {
            size = (unsigned long long)dir.d_stat.st_size;
        }

        int category = analyzerCategoryIndex(dir.d_name);
        state->categories[category].size += size;
        analyzerAddTopDir(state, dir.d_name, size);

        processed++;
        updateScanProgress(processed);
    }

    sceIoDclose(dfd);

    updateScanProgress(totalEntries > 0 ? totalEntries : 1);

    for (int i = 1; i < state->categoryCount; i++) {
        AnalyzerCategory current = state->categories[i];
        int j = i - 1;

        while (j >= 0 && state->categories[j].size < current.size) {
            state->categories[j + 1] = state->categories[j];
            j--;
        }
        state->categories[j + 1] = current;
    }

    if (!state->partial) state->scanned = 1;
    analyzerBrowseDir(state->volume);
    g_analyzerPathDepth = 0;
}

typedef enum {
    ORPHAN_SRC_DATA = 0,
    ORPHAN_SRC_ADDCONT,
    ORPHAN_SRC_PATCH,
    ORPHAN_SRC_APPMETA,
    ORPHAN_SRC_LICENSE_RIF,
    ORPHAN_SRC_LICENSE_DIR,
    ORPHAN_SRC_SAVEDATA,
    ORPHAN_SRC_REPATCH,
    ORPHAN_SRC_READDCONT
} OrphanSource;

static int orphanMakeTitleId(const char *name, int offset, char *titleOut, size_t titleSize) {
    char buffer[SAFETY_MAX_TITLE];

    if (strlen(name) < (size_t)(offset + 9)) return 0;

    memcpy(buffer, name + offset, 9);
    buffer[9] = '\0';

    if (!safetyIsValidTitleId(buffer)) return 0;

    safe_strncpy(titleOut, buffer, titleSize);
    return 1;
}

static int orphanEvaluate(OrphanSource source, const char *name, const SceDateTime *mtime, char *titleOut, size_t titleSize) {
    switch (source) {
        case ORPHAN_SRC_DATA:
            if (!orphanMakeTitleId(name, 0, titleOut, titleSize)) {
                if (isSystemDataDirName(name)) return 0;
                if (!isOlderThanDays(mtime, 30)) return 0;
                safe_strncpy(titleOut, name, titleSize);
                return 2;
            }
            if (!isOlderThanDays(mtime, 30)) return 0;
            break;
        case ORPHAN_SRC_ADDCONT:
        case ORPHAN_SRC_PATCH:
        case ORPHAN_SRC_REPATCH:
        case ORPHAN_SRC_READDCONT:
            if (!orphanMakeTitleId(name, 0, titleOut, titleSize)) return 0;
            if (source != ORPHAN_SRC_ADDCONT && source != ORPHAN_SRC_READDCONT && !isOlderThanDays(mtime, 30)) return 0;
            break;
        case ORPHAN_SRC_APPMETA:
            if (strncmp(name, "NPXS", 4) == 0) return 0;
            if (!orphanMakeTitleId(name, 0, titleOut, titleSize)) return 0;
            if (!isOlderThanDays(mtime, 30)) return 0;
            if (isAppBinaryInstalled(titleOut)) return 0;
            return 2;
        case ORPHAN_SRC_LICENSE_DIR:
            if (strlen(name) != 16) return 0;
            if (!orphanMakeTitleId(name, 7, titleOut, titleSize)) return 0;
            if (!isOlderThanDays(mtime, 30)) return 0;
            break;
        case ORPHAN_SRC_LICENSE_RIF:
            if (strlen(name) < 4 || strcasecmp(name + strlen(name) - 4, ".rif") != 0) return 0;
            if (strlen(name) == 20) {
                if (!orphanMakeTitleId(name, 0, titleOut, titleSize)) return 2;
            } else if (strlen(name) == 16) {
                if (!orphanMakeTitleId(name, 7, titleOut, titleSize)) return 2;
                if (!isOlderThanDays(mtime, 60)) return 0;
            } else {
                return 0;
            }
            break;
        default:
            return 0;
    }

    if (isAppBinaryInstalled(titleOut)) return 0;
    if (hasAppMetaBubble(titleOut)) return 2;
    return 1;
}

static void orphanAddItem(const char *path, const char *titleId, unsigned long long size, int certain) {
    if (g_orphanItemCount >= ORPHAN_MAX_ITEMS) {
        g_orphanTruncated = 1;
        return;
    }

    if (whitelistCheck(path, titleId)) {
        g_orphanSkipped++;
        return;
    }

    SafetyItem item;
    safetyItemInitWithTitle(&item, path, size,
                            certain ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_UNCERTAIN,
                            titleId);
    resolveTitleName(titleId, item.appName, sizeof(item.appName));
    item.user_selected = 0;
    safetyRecompute(&item);

    memcpy(&g_orphanItems[g_orphanItemCount], &item, sizeof(SafetyItem));
    g_orphanItemCount++;
}

static void orphanAddProtectedItem(const char *path, const char *titleId, unsigned long long size) {
    if (g_orphanItemCount >= ORPHAN_MAX_ITEMS) {
        g_orphanTruncated = 1;
        return;
    }

    if (whitelistCheck(path, titleId)) {
        g_orphanSkipped++;
        return;
    }

    SafetyItem item;
    safetyItemInitWithTitle(&item, path, size, SAFETY_ORPHAN_NONE, titleId);
    resolveTitleName(titleId, item.appName, sizeof(item.appName));
    item.category = CAT_PROTECTED;
    item.group = GRP_PROTECTED;
    item.certainty = SAFETY_CERTAINTY_NONE;
    item.user_selected = 0;
    safetySetItemReason(&item, "user save data, protected");
    safetyRecompute(&item);

    memcpy(&g_orphanItems[g_orphanItemCount], &item, sizeof(SafetyItem));
    g_orphanItemCount++;
    g_orphanProtected++;
}

static void orphanScanDirectoryRoot(const char *root, OrphanSource source, int dirsOnly) {
    SceUID dfd = sceIoDopen(root);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    char rootPrefix[SAFETY_MAX_PATH];
    safe_snprintf(rootPrefix, sizeof(rootPrefix), "%s%s", root,
                  (root[strlen(root) - 1] == '/') ? "" : "/");

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        int isDir = SCE_S_ISDIR(dir.d_stat.st_mode);
        if (dirsOnly && !isDir) continue;
        if (!dirsOnly && isDir) continue;

        char titleId[SAFETY_MAX_TITLE] = {0};

        int verdict = orphanEvaluate(source, dir.d_name, &dir.d_stat.st_mtime, titleId, sizeof(titleId));
        if (verdict == 0) {
            g_orphanSkipped++;
            continue;
        }

        char fullPath[SAFETY_MAX_PATH];
        safe_strncpy(fullPath, rootPrefix, sizeof(fullPath));
        safe_strncat(fullPath, dir.d_name, sizeof(fullPath));

        if (whitelistCheck(fullPath, titleId)) {
            g_orphanSkipped++;
            continue;
        }

        unsigned long long size = isDir ? measurePath(fullPath) : (unsigned long long)dir.d_stat.st_size;

        if (verdict == 2) {
            orphanAddItem(fullPath, titleId, size, 0);
        } else {
            orphanAddItem(fullPath, titleId, size, 1);
        }
    }

    sceIoDclose(dfd);
}

static void orphanScanSaveData() {
    const char *saveRoots[] = {
        "ux0:user/00/savedata/",
        "uma0:user/00/savedata/",
        "imc0:user/00/savedata/"
    };

    for (size_t r = 0; r < sizeof(saveRoots) / sizeof(saveRoots[0]); r++) {
        if (!isPathVolumeMounted(saveRoots[r])) continue;
        SceUID dfd = sceIoDopen(saveRoots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyIsValidTitleId(dir.d_name)) continue;
            if (isTitleIdInstalled(dir.d_name)) continue;

            char fullPath[SAFETY_MAX_PATH];
            safe_snprintf(fullPath, sizeof(fullPath), "%s%s", saveRoots[r], dir.d_name);

            orphanAddProtectedItem(fullPath, dir.d_name, measurePath(fullPath));

            if (g_orphanItemCount >= ORPHAN_MAX_ITEMS) break;
        }

        sceIoDclose(dfd);
    }
}

typedef struct {
    const char *root;
    OrphanSource source;
    int dirsOnly;
} OrphanRootSpec;

static const OrphanRootSpec ORPHAN_ROOTS[] = {
    {"ux0:data/", ORPHAN_SRC_DATA, 1},
    {"ux0:addcont/", ORPHAN_SRC_ADDCONT, 1},
    {"ux0:patch/", ORPHAN_SRC_PATCH, 1},
    {"ux0:appmeta/", ORPHAN_SRC_APPMETA, 1},
    {"ux0:license/", ORPHAN_SRC_LICENSE_RIF, 0},
    {"ux0:license/", ORPHAN_SRC_LICENSE_DIR, 1},
    {"ux0:rePatch/", ORPHAN_SRC_REPATCH, 1},
    {"ux0:reAddcont/", ORPHAN_SRC_READDCONT, 1},
    {"uma0:data/", ORPHAN_SRC_DATA, 1},
    {"uma0:addcont/", ORPHAN_SRC_ADDCONT, 1},
    {"uma0:patch/", ORPHAN_SRC_PATCH, 1},
    {"uma0:appmeta/", ORPHAN_SRC_APPMETA, 1},
    {"uma0:license/", ORPHAN_SRC_LICENSE_RIF, 0},
    {"uma0:license/", ORPHAN_SRC_LICENSE_DIR, 1},
    {"uma0:rePatch/", ORPHAN_SRC_REPATCH, 1},
    {"imc0:data/", ORPHAN_SRC_DATA, 1},
    {"imc0:addcont/", ORPHAN_SRC_ADDCONT, 1},
    {"imc0:patch/", ORPHAN_SRC_PATCH, 1},
    {"imc0:appmeta/", ORPHAN_SRC_APPMETA, 1},
    {"imc0:license/", ORPHAN_SRC_LICENSE_RIF, 0},
    {"imc0:license/", ORPHAN_SRC_LICENSE_DIR, 1}
};

void orphanScanRun() {
    g_orphanItemCount = 0;
    g_orphanTruncated = 0;
    g_orphanSkipped = 0;
    g_orphanProtected = 0;

    int totalSteps = (int)(sizeof(ORPHAN_ROOTS) / sizeof(ORPHAN_ROOTS[0])) + 1;
    initScanProgress(totalSteps);

    for (size_t i = 0; i < sizeof(ORPHAN_ROOTS) / sizeof(ORPHAN_ROOTS[0]); i++) {
        if (isEmergencyStopRequested()) break;
        orphanScanDirectoryRoot(ORPHAN_ROOTS[i].root, ORPHAN_ROOTS[i].source, ORPHAN_ROOTS[i].dirsOnly);
        updateScanProgress((int)(i + 1));
    }

    if (!isEmergencyStopRequested()) {
        orphanScanSaveData();
    }
    updateScanProgress(totalSteps);
}

static unsigned int maintenanceElapsedSeconds(const SceRtcTick *start, const SceRtcTick *end) {
    unsigned long long ticks = end->tick - start->tick;
    unsigned int resolution = sceRtcGetTickResolution();

    if (resolution == 0) resolution = 1000000;
    return (unsigned int)(ticks / resolution);
}

static int orphanDeleteFile(void *ctx, const char *path, unsigned long long size) {
    SafetyItem *root = (SafetyItem *)ctx;
    SafetyItem item;
    char reason[SAFETY_MAX_REASON];

    safetyItemInitWithTitle(&item, path, size,
                            (root->category == CAT_ORPHANED) ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_UNCERTAIN,
                            root->titleId);
    item.user_selected = 1;
    safetyRecompute(&item);

    if (!safetyVerifyDelete(&item, reason, sizeof(reason))) return 2;
    return 1;
}

void orphanDeleteSelected() {
    CleanReport report;
    SceRtcTick start;
    SceRtcTick end;

    memset(&report, 0, sizeof(report));
    report.dryRun = isDryRunEnabled();
    sceRtcGetCurrentTick(&start);
    sessionLogBegin("Orphan Clean", report.dryRun);

    int selected = 0;
    for (int i = 0; i < g_orphanItemCount; i++) {
        if (g_orphanItems[i].user_selected) selected++;
    }

    initScanProgress(selected > 0 ? selected : 1);
    quarantineBeginBatch();

    int processed = 0;
    for (int i = 0; i < g_orphanItemCount; i++) {
        if (isEmergencyStopRequested()) break;

        SafetyItem *item = &g_orphanItems[i];
        if (!item->user_selected) continue;

        char titleId[SAFETY_MAX_TITLE];
        safe_strncpy(titleId, item->titleId, sizeof(titleId));

        int certain = safetyIsValidTitleId(titleId) && !isTitleIdInstalled(titleId);

        SafetyItem fresh;
        safetyItemInitWithTitle(&fresh, item->path, item->size,
                                certain ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_UNCERTAIN,
                                titleId);
        fresh.user_selected = 1;
        safetyRecompute(&fresh);

        char reason[SAFETY_MAX_REASON];
        if (!safetyVerifyDelete(&fresh, reason, sizeof(reason))) {
            report.filesSkipped++;
            processed++;
            updateScanProgress(processed);
            continue;
        }

        int qDir = 0;
        SceIoStat st;
        if (sceIoGetstat(item->path, &st) >= 0 && SCE_S_ISDIR(st.st_mode)) {
            if (safeRemoveOrQuarantineDir(item->path, item->size, titleId, certain, &qDir)) {
                report.filesScanned++;
                report.filesDeleted++;
                report.filesQuarantined++;
                report.bytesRecovered += item->size;
                item->user_selected = 0;
                item->size = 0;
                processed++;
                updateScanProgress(processed);
                continue;
            }
        }

        ScanWalker walker;
        memset(&walker, 0, sizeof(walker));
        walker.allowDelete = 1;
        walker.allowQuarantine = 1;
        walker.ctx = &fresh;
        walker.fileFn = orphanDeleteFile;

        scanTree(&walker, item->path);

        report.filesScanned += walker.filesSeen;
        report.filesDeleted += walker.filesDeleted;
        report.filesQuarantined += walker.filesQuarantined;
        report.filesSkipped += walker.filesSkipped;
        report.filesFailed += walker.filesFailed + walker.dirsFailed;
        report.bytesRecovered += walker.bytesDeleted;

        if (!report.dryRun && (walker.filesDeleted > 0 || walker.dirsDeleted > 0)) {
            item->user_selected = 0;
            item->size = 0;
        }

        processed++;
        updateScanProgress(processed);
    }

    quarantineEndBatch();

    if (!report.dryRun) {
        int writeIdx = 0;
        for (int i = 0; i < g_orphanItemCount; i++) {
            if (g_orphanItems[i].size > 0 || g_orphanItems[i].category == CAT_PROTECTED) {
                SceIoStat st;
                if (sceIoGetstat(g_orphanItems[i].path, &st) >= 0) {
                    if (writeIdx != i) g_orphanItems[writeIdx] = g_orphanItems[i];
                    writeIdx++;
                }
            }
        }
        g_orphanItemCount = writeIdx;
        invalidateSpaceCache();
    }

    updateScanProgress(selected > 0 ? selected : 1);
    sceRtcGetCurrentTick(&end);
    report.elapsedSeconds = maintenanceElapsedSeconds(&start, &end);

    sessionLogEnd((int)report.filesDeleted, (int)report.filesQuarantined, (int)report.filesSkipped, (int)report.filesFailed, report.bytesRecovered);
    g_cleanReport = report;
}

static void maintenanceResetWalker(ScanWalker *walker, ScanFileFn fileFn, void *ctx, int allowDelete, int allowQuarantine) {
    memset(walker, 0, sizeof(*walker));
    walker->fileFn = fileFn;
    walker->ctx = ctx;
    walker->allowDelete = allowDelete;
    walker->allowQuarantine = allowQuarantine;
}

static int smartScanFile(void *ctx, const char *path, unsigned long long size) {
    (void)ctx;

    if (whitelistCheck(path, NULL)) {
        g_smartCleanStats.filesSkipped++;
        return 0;
    }

    SafetyItem item;
    safetyItemInit(&item, path, size, SAFETY_ORPHAN_NONE);
    safetyStatsAdd(&g_smartCleanStats, &item);
    safetyPlanAdd(&g_smartCleanPlan, &item);

    return 0;
}

static void smartScanPath(const char *path) {
    if (!isPathVolumeMounted(path) || whitelistCheck(path, NULL)) return;

    if (strchr(path, '*') != NULL) {
        const char *slash = strrchr(path, '/');
        const char *colon = strrchr(path, ':');
        const char *split = slash ? slash : colon;
        if (!split) return;
        char dirPath[SAFETY_MAX_PATH];
        size_t dirLen = (size_t)(split - path) + 1;
        if (dirLen >= sizeof(dirPath)) return;
        memcpy(dirPath, path, dirLen);
        dirPath[dirLen] = '\0';
        if (split == colon) safe_strncat(dirPath, "/", sizeof(dirPath));
        const char *glob = split + 1;

        SceUID dfd = sceIoDopen(dirPath);
        if (dfd < 0) return;
        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));
        while (sceIoDread(dfd, &dir) > 0) {
            if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyMatchWildcard(glob, dir.d_name)) continue;
            char full[SAFETY_MAX_PATH];
            safe_snprintf(full, sizeof(full), "%s%s", dirPath, dir.d_name);
            smartScanFile(NULL, full, (unsigned long long)dir.d_stat.st_size);
        }
        sceIoDclose(dfd);
        return;
    }

    ScanWalker walker;
    SceIoStat stat;

    if (sceIoGetstat(path, &stat) < 0) return;

    maintenanceResetWalker(&walker, smartScanFile, NULL, 0, 0);
    scanTree(&walker, path);

    g_smartCleanStats.filesSkipped += walker.filesSkipped;
}

static void smartScanDumpRoots() {
    for (size_t i = 0; i < sizeof(DUMP_SEARCH_ROOTS) / sizeof(DUMP_SEARCH_ROOTS[0]); i++) {
        if (!isPathVolumeMounted(DUMP_SEARCH_ROOTS[i])) continue;
        SceUID dfd = sceIoDopen(DUMP_SEARCH_ROOTS[i]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));

        char rootPrefix[SAFETY_MAX_PATH];
        safe_snprintf(rootPrefix, sizeof(rootPrefix), "%s%s", DUMP_SEARCH_ROOTS[i],
                      (DUMP_SEARCH_ROOTS[i][strlen(DUMP_SEARCH_ROOTS[i]) - 1] == '/') ? "" : "/");

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyIsDumpFileName(dir.d_name)) continue;

            char fullPath[SAFETY_MAX_PATH];
            safe_strncpy(fullPath, rootPrefix, sizeof(fullPath));
            safe_strncat(fullPath, dir.d_name, sizeof(fullPath));
            if (whitelistCheck(fullPath, NULL)) continue;

            SafetyItem item;
            safetyItemInit(&item, fullPath, (unsigned long long)dir.d_stat.st_size, SAFETY_ORPHAN_NONE);
            safetyStatsAdd(&g_smartCleanStats, &item);
            safetyPlanAdd(&g_smartCleanPlan, &item);
        }

        sceIoDclose(dfd);
    }
}

static int smartIsUniversalTempDir(const char *name) {
    for (size_t i = 0; i < sizeof(UNIVERSAL_SUBDIRS) / sizeof(UNIVERSAL_SUBDIRS[0]); i++) {
        if (strcasecmp(name, UNIVERSAL_SUBDIRS[i]) == 0) return 1;
    }
    return 0;
}

static int smartIsProtectedSubdir(const char *name) {
    static const char *SKIP_SUBS[] = {
        "save", "saves", "savedata", "savegame", "savegames",
        "backup", "backups", "sce_sys", "sce_pfs", "quarantine"
    };
    for (size_t i = 0; i < sizeof(SKIP_SUBS) / sizeof(SKIP_SUBS[0]); i++) {
        if (strcasecmp(name, SKIP_SUBS[i]) == 0) return 1;
    }
    return 0;
}

static void smartScanUniversalDir(const char *dirPath, int depth) {
    if (isEmergencyStopRequested() || depth > 2) return;
    if (whitelistCheck(dirPath, NULL)) return;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));
    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        char child[MAX_PATH_LENGTH];
        safe_snprintf(child, sizeof(child), "%s/%s", dirPath, dir.d_name);
        if (whitelistCheck(child, NULL)) continue;

        if (SCE_S_ISDIR(dir.d_stat.st_mode)) {
            if (smartIsProtectedSubdir(dir.d_name)) continue;
            if (smartIsUniversalTempDir(dir.d_name)) {
                smartScanPath(child);
            } else if (depth < 2) {
                smartScanUniversalDir(child, depth + 1);
            }
        } else if (isTempFileExtension(dir.d_name)) {
            smartScanFile(NULL, child, (unsigned long long)dir.d_stat.st_size);
        }
    }
    sceIoDclose(dfd);
}

static void smartScanAppTempFiles() {
    char **apps = NULL;
    int appCount = 0;

    getAllCleanableAppTargets(&apps, &appCount);
    if (!apps) return;

    const char *appDirs[] = {"ux0:data/%s", "uma0:data/%s", "imc0:data/%s"};

    for (int i = 0; i < appCount; i++) {
        if (!isEmergencyStopRequested() && !whitelistCheck(NULL, apps[i])) {
            for (size_t d = 0; d < sizeof(appDirs) / sizeof(appDirs[0]); d++) {
                char appPath[MAX_PATH_LENGTH];
                safe_snprintf(appPath, sizeof(appPath), appDirs[d], apps[i]);
                if (!isPathVolumeMounted(appPath)) continue;

                SceIoStat stat;
                if (sceIoGetstat(appPath, &stat) < 0) continue;
                if (!SCE_S_ISDIR(stat.st_mode)) continue;

                smartScanUniversalDir(appPath, 0);
            }
        }

        free(apps[i]);
    }

    free(apps);
}

static void smartScanOrphanRoot(const char *root, OrphanSource source, int dirsOnly) {
    if (!isPathVolumeMounted(root)) return;
    SceUID dfd = sceIoDopen(root);
    if (dfd < 0) return;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    char rootPrefix[SAFETY_MAX_PATH];
    safe_snprintf(rootPrefix, sizeof(rootPrefix), "%s%s", root,
                  (root[strlen(root) - 1] == '/') ? "" : "/");

    while (sceIoDread(dfd, &dir) > 0) {
        if (isEmergencyStopRequested()) break;
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        int isDir = SCE_S_ISDIR(dir.d_stat.st_mode);
        if (dirsOnly && !isDir) continue;
        if (!dirsOnly && isDir) continue;

        char titleId[SAFETY_MAX_TITLE] = {0};
        int verdict = orphanEvaluate(source, dir.d_name, &dir.d_stat.st_mtime, titleId, sizeof(titleId));

        if (verdict == 0) {
            g_smartCleanStats.filesSkipped++;
            continue;
        }

        char fullPath[SAFETY_MAX_PATH];
        safe_strncpy(fullPath, rootPrefix, sizeof(fullPath));
        safe_strncat(fullPath, dir.d_name, sizeof(fullPath));

        if (whitelistCheck(fullPath, titleId)) {
            g_smartCleanStats.filesSkipped++;
            continue;
        }

        unsigned long long size = isDir ? measurePath(fullPath) : (unsigned long long)dir.d_stat.st_size;

        SafetyItem item;
        safetyItemInitWithTitle(&item, fullPath, size,
                                (verdict == 1) ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_UNCERTAIN,
                                titleId);
        safetyStatsAdd(&g_smartCleanStats, &item);
        safetyPlanAdd(&g_smartCleanPlan, &item);
    }

    sceIoDclose(dfd);
}

static int smartCleanFile(void *ctx, const char *path, unsigned long long size) {
    (void)ctx;

    SafetyItem item;
    char reason[SAFETY_MAX_REASON];

    safetyItemInit(&item, path, size, SAFETY_ORPHAN_NONE);
    if (!safetyGroupDeletable(item.group, &g_smartCleanPlan)) return 2;
    if (!safetyVerifyDelete(&item, reason, sizeof(reason))) return 2;

    return 1;
}

static int smartCleanOrphanFile(void *ctx, const char *path, unsigned long long size) {
    if (!g_smartCleanPlan.enabled[GRP_ORPHANED]) return 2;
    return orphanDeleteFile(ctx, path, size);
}

static void smartCleanAddResults(CleanReport *report, const ScanWalker *walker) {
    report->filesScanned += walker->filesSeen;
    report->filesDeleted += walker->filesDeleted;
    report->filesQuarantined += walker->filesQuarantined;
    report->filesSkipped += walker->filesSkipped;
    report->filesFailed += walker->filesFailed;
    report->bytesRecovered += walker->bytesDeleted;
}

static void smartCleanPath(const char *path, CleanReport *report) {
    if (!isPathVolumeMounted(path) || whitelistCheck(path, NULL)) return;

    if (strchr(path, '*') != NULL) {
        const char *slash = strrchr(path, '/');
        const char *colon = strrchr(path, ':');
        const char *split = slash ? slash : colon;
        if (!split) return;
        char dirPath[SAFETY_MAX_PATH];
        size_t dirLen = (size_t)(split - path) + 1;
        if (dirLen >= sizeof(dirPath)) return;
        memcpy(dirPath, path, dirLen);
        dirPath[dirLen] = '\0';
        if (split == colon) safe_strncat(dirPath, "/", sizeof(dirPath));
        const char *glob = split + 1;

        SceUID dfd = sceIoDopen(dirPath);
        if (dfd < 0) return;
        char **matches = NULL;
        unsigned long long *sizes = NULL;
        int count = 0, cap = 0;
        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));
        while (sceIoDread(dfd, &dir) > 0) {
            if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyMatchWildcard(glob, dir.d_name)) continue;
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
                char full[SAFETY_MAX_PATH];
                safe_snprintf(full, sizeof(full), "%s%s", dirPath, matches[i]);
                report->filesScanned++;
                SafetyItem item;
                char reason[SAFETY_MAX_REASON];
                safetyItemInit(&item, full, sizes[i], SAFETY_ORPHAN_NONE);
                if (!safetyGroupDeletable(item.group, &g_smartCleanPlan) || !safetyVerifyDelete(&item, reason, sizeof(reason))) {
                    report->filesSkipped++;
                } else {
                    int q = 0;
                    if (safeRemoveOrQuarantineFile(full, sizes[i], NULL, 0, 0, &q)) {
                        report->filesDeleted++;
                        if (q) report->filesQuarantined++;
                        report->bytesRecovered += sizes[i];
                    } else {
                        report->filesFailed++;
                    }
                }
            }
            free(matches[i]);
        }
        if (matches) free(matches);
        if (sizes) free(sizes);
        return;
    }

    ScanWalker walker;
    SceIoStat stat;

    if (sceIoGetstat(path, &stat) < 0) return;

    maintenanceResetWalker(&walker, smartCleanFile, NULL, 1, 0);
    scanTree(&walker, path);
    smartCleanAddResults(report, &walker);
}

static void smartCleanDumpRoots(CleanReport *report) {
    for (size_t i = 0; i < sizeof(DUMP_SEARCH_ROOTS) / sizeof(DUMP_SEARCH_ROOTS[0]); i++) {
        if (isEmergencyStopRequested()) break;
        if (!isPathVolumeMounted(DUMP_SEARCH_ROOTS[i])) continue;

        SceUID dfd = sceIoDopen(DUMP_SEARCH_ROOTS[i]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));

        char rootPrefix[SAFETY_MAX_PATH];
        safe_snprintf(rootPrefix, sizeof(rootPrefix), "%s%s", DUMP_SEARCH_ROOTS[i],
                      (DUMP_SEARCH_ROOTS[i][strlen(DUMP_SEARCH_ROOTS[i]) - 1] == '/') ? "" : "/");

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyIsDumpFileName(dir.d_name)) continue;

            char fullPath[SAFETY_MAX_PATH];
            safe_strncpy(fullPath, rootPrefix, sizeof(fullPath));
            safe_strncat(fullPath, dir.d_name, sizeof(fullPath));

            SafetyItem item;
            char reason[SAFETY_MAX_REASON];
            safetyItemInit(&item, fullPath, (unsigned long long)dir.d_stat.st_size, SAFETY_ORPHAN_NONE);

            report->filesScanned++;

            if (!safetyGroupDeletable(item.group, &g_smartCleanPlan) || !safetyVerifyDelete(&item, reason, sizeof(reason))) {
                report->filesSkipped++;
                continue;
            }

            int q = 0;
            if (safeRemoveOrQuarantineFile(fullPath, (unsigned long long)dir.d_stat.st_size, NULL, 0, 0, &q)) {
                report->filesDeleted++;
                if (q) report->filesQuarantined++;
                report->bytesRecovered += (unsigned long long)dir.d_stat.st_size;
            } else {
                report->filesFailed++;
            }
        }

        sceIoDclose(dfd);
    }
}

static void smartCleanUniversalDir(const char *dirPath, const char *titleId, int depth, CleanReport *report) {
    if (isEmergencyStopRequested() || depth > 2) return;
    if (whitelistCheck(dirPath, titleId)) return;

    SceUID dfd = sceIoDopen(dirPath);
    if (dfd < 0) return;

    typedef struct {
        char *name;
        int isDir;
        unsigned long long size;
    } SmartAppEntry;

    SmartAppEntry *entries = NULL;
    int count = 0, cap = 0;
    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));
    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
        if (count >= cap) {
            int nc = cap ? cap * 2 : 32;
            SmartAppEntry *ne = (SmartAppEntry *)realloc(entries, sizeof(SmartAppEntry) * nc);
            if (!ne) break;
            entries = ne;
            cap = nc;
        }
        entries[count].name = strdup(dir.d_name);
        if (entries[count].name) {
            entries[count].isDir = SCE_S_ISDIR(dir.d_stat.st_mode);
            entries[count].size = (unsigned long long)dir.d_stat.st_size;
            count++;
        }
    }
    sceIoDclose(dfd);

    for (int i = 0; i < count; i++) {
        if (!isEmergencyStopRequested()) {
            char child[MAX_PATH_LENGTH];
            safe_snprintf(child, sizeof(child), "%s/%s", dirPath, entries[i].name);
            if (!whitelistCheck(child, titleId)) {
                if (entries[i].isDir) {
                    if (!smartIsProtectedSubdir(entries[i].name)) {
                        if (smartIsUniversalTempDir(entries[i].name)) {
                            smartCleanPath(child, report);
                        } else if (depth < 2) {
                            smartCleanUniversalDir(child, titleId, depth + 1, report);
                        }
                    }
                } else if (isTempFileExtension(entries[i].name)) {
                    report->filesScanned++;
                    SafetyItem item;
                    char reason[SAFETY_MAX_REASON];
                    safetyItemInitWithTitle(&item, child, entries[i].size, SAFETY_ORPHAN_NONE, titleId);
                    if (!safetyGroupDeletable(item.group, &g_smartCleanPlan) || !safetyVerifyDelete(&item, reason, sizeof(reason))) {
                        report->filesSkipped++;
                    } else {
                        int q = 0;
                        if (safeRemoveOrQuarantineFile(child, entries[i].size, titleId, 0, 0, &q)) {
                            report->filesDeleted++;
                            if (q) report->filesQuarantined++;
                            report->bytesRecovered += entries[i].size;
                        } else {
                            report->filesFailed++;
                        }
                    }
                }
            }
        }
        free(entries[i].name);
    }
    if (entries) free(entries);
}

static void smartCleanAppTempFiles(CleanReport *report) {
    char **apps = NULL;
    int appCount = 0;

    getAllCleanableAppTargets(&apps, &appCount);
    if (!apps) return;

    const char *appDirs[] = {"ux0:data/%s", "uma0:data/%s", "imc0:data/%s"};

    for (int i = 0; i < appCount; i++) {
        if (!isEmergencyStopRequested() && !whitelistCheck(NULL, apps[i])) {
            for (size_t d = 0; d < sizeof(appDirs) / sizeof(appDirs[0]); d++) {
                char appPath[MAX_PATH_LENGTH];
                safe_snprintf(appPath, sizeof(appPath), appDirs[d], apps[i]);
                if (!isPathVolumeMounted(appPath)) continue;

                SceIoStat stat;
                if (sceIoGetstat(appPath, &stat) < 0) continue;
                if (!SCE_S_ISDIR(stat.st_mode)) continue;

                smartCleanUniversalDir(appPath, apps[i], 0, report);
            }
        }

        free(apps[i]);
    }

    free(apps);
}

static void smartCleanOrphanRoot(const char *root, OrphanSource source, int dirsOnly, CleanReport *report) {
    if (!isPathVolumeMounted(root)) return;
    SceUID dfd = sceIoDopen(root);
    if (dfd < 0) return;

    typedef struct {
        char *name;
        int isDir;
        SceDateTime mtime;
        unsigned long long size;
    } OrphanCandidate;

    OrphanCandidate *candidates = NULL;
    int count = 0, capacity = 0;

    SceIoDirent dir;
    memset(&dir, 0, sizeof(dir));

    while (sceIoDread(dfd, &dir) > 0) {
        if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;

        int isDir = SCE_S_ISDIR(dir.d_stat.st_mode);
        if (dirsOnly && !isDir) continue;
        if (!dirsOnly && isDir) continue;

        if (count >= capacity) {
            int newCap = capacity ? capacity * 2 : 32;
            OrphanCandidate *newCands = (OrphanCandidate *)realloc(candidates, newCap * sizeof(OrphanCandidate));
            if (!newCands) break;
            candidates = newCands;
            capacity = newCap;
        }

        candidates[count].name = strdup(dir.d_name);
        if (candidates[count].name) {
            candidates[count].isDir = isDir;
            candidates[count].mtime = dir.d_stat.st_mtime;
            candidates[count].size = (unsigned long long)dir.d_stat.st_size;
            count++;
        }
    }

    sceIoDclose(dfd);

    char rootPrefix[SAFETY_MAX_PATH];
    safe_snprintf(rootPrefix, sizeof(rootPrefix), "%s%s", root,
                  (root[strlen(root) - 1] == '/') ? "" : "/");

    for (int i = 0; i < count; i++) {
        if (isEmergencyStopRequested()) {
            free(candidates[i].name);
            continue;
        }

        char titleId[SAFETY_MAX_TITLE] = {0};
        int verdict = orphanEvaluate(source, candidates[i].name, &candidates[i].mtime, titleId, sizeof(titleId));

        if (verdict != 0) {
            char fullPath[SAFETY_MAX_PATH];
            safe_strncpy(fullPath, rootPrefix, sizeof(fullPath));
            safe_strncat(fullPath, candidates[i].name, sizeof(fullPath));

            report->filesScanned++;

            if (whitelistCheck(fullPath, titleId)) {
                report->filesSkipped++;
                free(candidates[i].name);
                continue;
            }

            unsigned long long itemSize = candidates[i].isDir ? measurePath(fullPath) : candidates[i].size;

            SafetyItem item;
            safetyItemInitWithTitle(&item, fullPath, itemSize,
                                    (verdict == 1) ? SAFETY_ORPHAN_CERTAIN : SAFETY_ORPHAN_UNCERTAIN,
                                    titleId);
            item.user_selected = 0;
            safetyRecompute(&item);

            if (safetyGroupDeletable(item.group, &g_smartCleanPlan)) {
                char reason[SAFETY_MAX_REASON];
                if (safetyVerifyDelete(&item, reason, sizeof(reason))) {
                    int qDir = 0;
                    if (candidates[i].isDir && safeRemoveOrQuarantineDir(fullPath, itemSize, titleId, 1, &qDir)) {
                        report->filesDeleted++;
                        report->filesQuarantined++;
                        report->bytesRecovered += itemSize;
                    } else {
                        ScanWalker walker;
                        maintenanceResetWalker(&walker, smartCleanOrphanFile, &item, 1, 1);
                        scanTree(&walker, fullPath);
                        smartCleanAddResults(report, &walker);
                    }
                } else {
                    report->filesSkipped++;
                }
            } else {
                report->filesSkipped++;
            }
        }

        free(candidates[i].name);
    }

    if (candidates) free(candidates);
}

static void smartScanSaveData() {
    const char *saveRoots[] = {"ux0:user/00/savedata/", "uma0:user/00/savedata/", "imc0:user/00/savedata/"};
    for (size_t r = 0; r < sizeof(saveRoots) / sizeof(saveRoots[0]); r++) {
        if (!isPathVolumeMounted(saveRoots[r])) continue;
        SceUID dfd = sceIoDopen(saveRoots[r]);
        if (dfd < 0) continue;

        SceIoDirent dir;
        memset(&dir, 0, sizeof(dir));

        while (sceIoDread(dfd, &dir) > 0) {
            if (isEmergencyStopRequested()) break;
            if (strcmp(dir.d_name, ".") == 0 || strcmp(dir.d_name, "..") == 0) continue;
            if (!SCE_S_ISDIR(dir.d_stat.st_mode)) continue;
            if (!safetyIsValidTitleId(dir.d_name)) continue;
            if (isTitleIdInstalled(dir.d_name)) continue;

            char fullPath[SAFETY_MAX_PATH];
            safe_snprintf(fullPath, sizeof(fullPath), "%s%s", saveRoots[r], dir.d_name);

            SafetyItem item;
            safetyItemInitWithTitle(&item, fullPath, measurePath(fullPath), SAFETY_ORPHAN_NONE, dir.d_name);
            item.category = CAT_PROTECTED;
            item.group = GRP_PROTECTED;
            item.certainty = SAFETY_CERTAINTY_NONE;
            safetySetItemReason(&item, "user save data, protected");
            safetyRecompute(&item);

            safetyStatsAdd(&g_smartCleanStats, &item);
            safetyPlanAdd(&g_smartCleanPlan, &item);
        }

        sceIoDclose(dfd);
    }
}

static int smartCleanStepCount() {
    int steps = (int)TEMP_PATHS_COUNT;
    steps += 2;
    steps += (int)(sizeof(ORPHAN_ROOTS) / sizeof(ORPHAN_ROOTS[0]));
    steps += 1;
    return steps > 0 ? steps : 1;
}

void smartCleanReset() {
    safetyPlanResetDefaults(&g_smartCleanPlan);
    memset(&g_smartCleanStats, 0, sizeof(g_smartCleanStats));
    memset(&g_cleanReport, 0, sizeof(g_cleanReport));
}

void smartCleanScan() {
    int steps = smartCleanStepCount();
    int processed = 0;

    smartCleanReset();
    initScanProgress(steps);

    for (size_t i = 0; i < TEMP_PATHS_COUNT; i++) {
        if (isEmergencyStopRequested()) break;
        if (!shouldCleanPath(TEMP_PATHS[i])) {
            processed++;
            updateScanProgress(processed);
            continue;
        }
        smartScanPath(TEMP_PATHS[i]);
        processed++;
        updateScanProgress(processed);
    }

    smartScanDumpRoots();
    updateScanProgress(++processed);

    smartScanAppTempFiles();
    updateScanProgress(++processed);

    for (size_t i = 0; i < sizeof(ORPHAN_ROOTS) / sizeof(ORPHAN_ROOTS[0]); i++) {
        if (isEmergencyStopRequested()) break;
        smartScanOrphanRoot(ORPHAN_ROOTS[i].root, ORPHAN_ROOTS[i].source, ORPHAN_ROOTS[i].dirsOnly);
        updateScanProgress(++processed);
    }

    smartScanSaveData();
    updateScanProgress(++processed);

    updateScanProgress(steps);
}

void smartCleanRun() {
    CleanReport report;
    SceRtcTick start;
    SceRtcTick end;

    int steps = smartCleanStepCount();
    int processed = 0;

    memset(&report, 0, sizeof(report));
    report.dryRun = isDryRunEnabled();
    sceRtcGetCurrentTick(&start);
    sessionLogBegin("Smart Clean", report.dryRun);
    initScanProgress(steps);

    for (size_t i = 0; i < TEMP_PATHS_COUNT; i++) {
        if (isEmergencyStopRequested()) break;
        if (!shouldCleanPath(TEMP_PATHS[i])) {
            processed++;
            updateScanProgress(processed);
            continue;
        }
        smartCleanPath(TEMP_PATHS[i], &report);
        processed++;
        updateScanProgress(processed);
    }

    smartCleanDumpRoots(&report);
    updateScanProgress(++processed);

    smartCleanAppTempFiles(&report);
    updateScanProgress(++processed);

    quarantineBeginBatch();
    for (size_t i = 0; i < sizeof(ORPHAN_ROOTS) / sizeof(ORPHAN_ROOTS[0]); i++) {
        if (isEmergencyStopRequested()) break;
        smartCleanOrphanRoot(ORPHAN_ROOTS[i].root, ORPHAN_ROOTS[i].source, ORPHAN_ROOTS[i].dirsOnly, &report);
        updateScanProgress(++processed);
    }
    quarantineEndBatch();

    if (cleanEmptyDirs && !isEmergencyStopRequested()) {
        cleanEmptyTempAndDataDirs();
    }

    updateScanProgress(steps);
    sceRtcGetCurrentTick(&end);
    report.elapsedSeconds = maintenanceElapsedSeconds(&start, &end);

    sessionLogEnd((int)report.filesDeleted, (int)report.filesQuarantined, (int)report.filesSkipped, (int)report.filesFailed, report.bytesRecovered);
    g_cleanReport = report;
    if (!report.dryRun) {
        invalidateSpaceCache();
    }
}

void maintenanceInit() {
    toolsInit();
    refreshMountedVolumesCache();
    whitelistLoad();
    historyLoad();
    quarantineLoad();
    safetySetWhitelistCallback(whitelistCheck);
    safetyInit(TEMP_PATHS, TEMP_PATHS_COUNT);
    analyzerPrepare();
}
