#ifndef PSV_CLEANER_CORE_H
#define PSV_CLEANER_CORE_H

#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <psp2/rtc.h>
#include "psv_cleaner_safety.h"

#define RGBA(r,g,b,a) ((a) << 24 | (r) << 16 | (g) << 8 | (b))

#define MAX_PATH_LENGTH 1024
#define MAX_FILENAME_LENGTH 256
#define MAX_FILE_FILTER_LENGTH 32

static inline void safe_strncpy(char *dest, const char *src, size_t size) {
    if (!dest || size == 0) return;
    if (!src) {
        dest[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i < size - 1 && src[i] != '\0') {
        dest[i] = src[i];
        i++;
    }
    dest[i] = '\0';
}

#define safe_strncat(dest, src, dest_size) do { \
    size_t dest_len = strlen(dest); \
    if (dest_size > 0 && dest_len < dest_size - 1) { \
        size_t remaining = dest_size - dest_len - 1; \
        size_t copy_len = strlen(src); \
        if (copy_len > remaining) copy_len = remaining; \
        memcpy(dest + dest_len, src, copy_len); \
        dest[dest_len + copy_len] = '\0'; \
    } \
} while(0)

static inline int safe_snprintf(char *buffer, size_t size, const char *format, ...) {
    if (!buffer || size == 0) return -1;

    va_list args;
    va_start(args, format);
    int result = vsnprintf(buffer, size, format, args);
    va_end(args);

    return result;
}

static inline int is_safe_path(const char *path) {
    return safetyPathIsValid(path);
}

typedef enum {
    SORT_BY_NAME = 0,
    SORT_BY_SIZE = 1
} SortMode;

extern const char *TEMP_PATHS[];
extern const size_t TEMP_PATHS_COUNT;

typedef struct {
    char path[MAX_PATH_LENGTH];
    unsigned long long size;
    unsigned char selected;
} FileInfo;

typedef struct {
    FileInfo *files;
    int count;
    int capacity;
    unsigned long long totalSize;
    unsigned long long *hashes;
    int hashCapacity;
} FileList;

typedef struct {
    char titleId[48];
    char appName[64];
    unsigned long long tempSize;
    int isDataPort;
} AppInfo;

typedef struct {
    AppInfo *apps;
    int count;
    int capacity;
} AppList;

extern int g_deletedFilesCount;
extern int g_quarantinedFilesCount;

extern int g_emergencyStop;
extern int g_operationInProgress;

extern unsigned long long g_cachedSpaceSize;
extern int g_spaceCalculationNeeded;
extern int g_lastCalculationFrame;

extern int g_scanProgress;
extern int g_totalScanItems;
extern int g_currentScanItem;

extern int excludePictureFolder;
extern int excludeVpkFiles;
extern int excludeVideoFolder;

extern int cleanSystem;
extern int cleanHomebrewCaches;
extern int cleanAllAppsTempFiles;
extern int cleanCrashDumps;
extern int cleanEmptyDirs;
extern int cleanOrphanedData;
extern int cleanOrphanedDLC;
extern int cleanEmptyLiveareaBubbles;

extern int quarantineMode;
extern int dryRunMode;

int loadCleanupCounter();
void saveCleanupCounter(int count);

void normalizeVitaPath(const char *src, char *dst, size_t dstSize);
int isTempFileExtension(const char *filename);
int isDryRunEnabled();
int isQuarantineEnabled();
int isPathVolumeMounted(const char *path);
void refreshMountedVolumesCache();
int safeRemoveOrQuarantineFile(const char *path, unsigned long long size, const char *titleId, int orphanApproved, int allowQuarantine, int *outQuarantined);
int safeRemoveOrQuarantineDir(const char *path, unsigned long long size, const char *titleId, int orphanApproved, int *outQuarantined);

unsigned long long calculateTempSize();
unsigned long long calculateTempSizeOptimized();
unsigned long long calculateTempSizeRecursive(const char *path);
unsigned long long cleanTemporaryFiles();
unsigned long long cleanSelectedPreviewFiles(FileList *list);
unsigned long long cleanFilteredPreviewFiles(FileList *list, const char *fileFilter, const char *searchQuery);
void invalidateSpaceCache();
void updateSpaceCacheIfNeeded(int currentFrame);
int getDeletedFilesCount();
void resetDeletedFilesCount();
void incrementDeletedFilesCount();
int getQuarantinedFilesCount();
void resetQuarantinedFilesCount();
void incrementQuarantinedFilesCount();
void deleteRecursive(const char *path);
unsigned long long forceDeleteDumpFiles();
unsigned long long aggressiveDumpCleanup();
void clearScanCache();

void getInstalledAppsList(char ***apps, int *count);
void getAllCleanableAppTargets(char ***targets, int *count);
int isAppBinaryInstalled(const char *titleId);
int hasAppMetaBubble(const char *titleId);
int isAppInstalled(const char *title_id);
int isTitleIdInstalled(const char *titleId);
int isSystemDataDirName(const char *dirName);
int isOlderThanDays(const SceDateTime *mtime, int days);
unsigned long long findOrphanedDataDirectories();
unsigned long long findOrphanedLicenseDirectories();
unsigned long long findOrphanedPatchDirectories();
unsigned long long calculateOrphanedDataSize();

unsigned long long calculateAllAppsTempFilesSize();
unsigned long long cleanAllAppsTempFilesData();
void scanAppTempFilesForPreview(FileList *list, const char *titleId);

AppList* createAppList();
void freeAppList(AppList *list);
void populateAppListWithSizes(AppList *list);
void sortAppList(AppList *list, SortMode sortMode);
unsigned long long calculateSingleAppTempFilesSize(const char *titleId);
unsigned long long cleanSingleAppTempFiles(const char *titleId);
int shouldCleanPath(const char *path);

unsigned long long calculateOrphanedDLCDataSize();
unsigned long long findOrphanedDLCData();
unsigned long long calculateOrphanedAddcontSize();
unsigned long long findOrphanedAddcont();
unsigned long long calculateOrphanedLicenseFilesSize();
unsigned long long calculateOrphanedLicenseDirsSize();
unsigned long long calculateOrphanedPatchDirsSize();
unsigned long long findOrphanedLicenseFiles();
unsigned long long calculateEmptyLiveareaBubblesSize();
unsigned long long removeEmptyLiveareaBubbles();
unsigned long long cleanEmptyTempAndDataDirs();

FileList* createFileList();
void freeFileList(FileList *list);
void addFileToList(FileList *list, const char *path, unsigned long long size);
void scanFilesForPreview(FileList *list);
void sortFileList(FileList *list, SortMode sortMode);
int matchesFileFilter(const char *filename, const char *filter);
int matchesFileSearch(const char *path, const char *searchQuery);
void filterAndSortFileList(FileList *list, SortMode sortMode, const char *fileFilter, unsigned long long *totalVisibleSize);
int deleteSingleFileFromList(FileList *list, int index);

void initEmergencyStop();
void startOperation();
void endOperation();
void requestEmergencyStop();
int isEmergencyStopRequested();
int isOperationInProgress();
void cleanupAfterEmergencyStop();

void initScanProgress(int totalItems);
void updateScanProgress(int currentItem);
int getScanProgress();
int getLastProgressPercent();
void resetScanProgress();

typedef void (*ProgressCallback)(int percent);
extern ProgressCallback g_progressCallback;

typedef enum {
    BG_TASK_IDLE = 0,
    BG_TASK_CALC_SIZE = 1,
    BG_TASK_SCAN_PREVIEW = 2,
    BG_TASK_SCAN_APPS = 3,
    BG_TASK_CLEAN = 4,
    BG_TASK_CLEAN_APP = 5,
    BG_TASK_ANALYZE_VOLUME = 6,
    BG_TASK_SMART_SCAN = 7,
    BG_TASK_SMART_CLEAN = 8,
    BG_TASK_ORPHAN_SCAN = 9,
    BG_TASK_ORPHAN_DELETE = 10,
    BG_TASK_ANALYZE_DIR = 11,
    BG_TASK_LARGE_SCAN = 12,
    BG_TASK_LARGE_DELETE = 13,
    BG_TASK_TAI_AUDIT = 14,
    BG_TASK_BACKUP_SAVE = 15,
    BG_TASK_BACKUP_DELETE_SAVE = 16,
    BG_TASK_CLEAN_PREVIEW_SUBSET = 17,
    BG_TASK_QUARANTINE_LIST = 18,
    BG_TASK_QUARANTINE_RESTORE = 19,
    BG_TASK_QUARANTINE_DELETE = 20,
    BG_TASK_QUARANTINE_EMPTY = 21,
    BG_TASK_BACKUP_ALL_SAVES = 22,
    BG_TASK_SYSDIAG = 23,
    BG_TASK_TAI_FIX_BROKEN = 24,
    BG_TASK_ANALYZE_VOLUME_FORCE = 25,
    BG_TASK_UPDATE_CHECK = 26,
    BG_TASK_UPDATE_INSTALL = 27
} BgTask;

extern volatile int g_bgTask;
extern volatile int g_bgTaskDone;
extern FileList *g_bgPreviewList;
extern AppList *g_bgAppList;
extern char g_bgCleanAppTitleId[64];
extern volatile unsigned long long g_bgSpaceFreed;
extern SortMode g_bgSortMode;
extern char g_bgFileFilter[MAX_FILE_FILTER_LENGTH];
extern char g_bgSearchQuery[64];
extern int g_bgCleanSubsetMode;
extern unsigned long long g_bgVisibleSize;
extern char g_bgTargetPath[MAX_PATH_LENGTH];
extern char g_bgTargetTitleId[16];
extern int g_bgTargetIndex;
extern int g_bgLargeMinMB;
extern int g_bgLastActionOk;
extern char g_bgLastActionMsg[128];
extern char g_bgActiveModeLabel[32];
extern volatile int g_bgQuarantinedCount;
extern volatile int g_bgDryRunWasActive;

void loadSettings();
void saveSettings();

void startBgWorker();
void stopBgWorker();
void requestBgTask(BgTask task);
int isBgBusy();
void waitBgIdle();

#define ANALYZER_MAX_VOLUMES 4
#define ANALYZER_MAX_CATEGORIES 9
#define ANALYZER_TOP_DIRS 16
#define ANALYZER_DIR_ENTRIES 256
#define ANALYZER_MAX_DEPTH 8
#define ORPHAN_MAX_ITEMS 192

typedef struct {
    char name[16];
    unsigned long long size;
} AnalyzerCategory;

typedef struct {
    char name[48];
    unsigned long long size;
} AnalyzerTopDir;

typedef struct {
    char name[128];
    char fullPath[MAX_PATH_LENGTH];
    unsigned long long size;
    int isDir;
    int deletable;
} AnalyzerDirEntry;

typedef struct {
    char volume[8];
    int available;
    int scanned;
    int partial;
    unsigned long long totalSize;
    unsigned long long freeSize;
    unsigned long long usedSize;
    int usedPercent;
    int categoryCount;
    AnalyzerCategory categories[ANALYZER_MAX_CATEGORIES];
    int topDirCount;
    AnalyzerTopDir topDirs[ANALYZER_TOP_DIRS];
} AnalyzerVolumeState;

extern AnalyzerVolumeState g_analyzerVolumes[ANALYZER_MAX_VOLUMES];
extern volatile int g_analyzerVolumeCount;
extern volatile int g_analyzerActiveVolume;
extern char g_analyzerBrowsePath[MAX_PATH_LENGTH];
extern int g_analyzerPathDepth;
extern AnalyzerDirEntry g_analyzerDirEntries[ANALYZER_DIR_ENTRIES];
extern volatile int g_analyzerDirEntryCount;
extern volatile int g_analyzerDirTruncated;

void analyzerPrepare();
void analyzerInvalidateCache();
void analyzerScanVolume(int index);

extern SmartCleanPlan g_smartCleanPlan;
extern CleanScanStats g_smartCleanStats;
extern CleanReport g_cleanReport;

void smartCleanReset();
void smartCleanScan();
void smartCleanRun();

extern SafetyItem g_orphanItems[ORPHAN_MAX_ITEMS];
extern volatile int g_orphanItemCount;
extern volatile int g_orphanTruncated;
extern volatile int g_orphanSkipped;
extern volatile int g_orphanProtected;

void orphanScanRun();
void orphanDeleteSelected();

void maintenanceInit();

#define MAX_LANGUAGES 7
#define LANGUAGE_AUTO -1
#define LANGUAGE_EN 0
#define LANGUAGE_IT 1
#define LANGUAGE_ES 2
#define LANGUAGE_FR 3
#define LANGUAGE_DE 4
#define LANGUAGE_PT 5
#define LANGUAGE_JP 6

#define MAX_THEMES 4

typedef enum {
    THEME_DARK = 0,
    THEME_LIGHT = 1,
    THEME_OLED = 2,
    THEME_VITA = 3
} AppTheme;

typedef struct {
    int bg_primary;
    int bg_secondary;
    int bg_glow1;
    int bg_glow2;
    int card;
    int card_solid;
    int card_dark;
    int text_primary;
    int text_secondary;
    int text_faint;
    int accent;
    int accent_dim;
    int accent_soft;
    int success;
    int danger;
    int warning;
    int border;
    int row_alt;
    int selected;
} ThemeColors;

extern int currentLanguage;
extern int languageMode;
extern AppTheme currentTheme;

extern ThemeColors themes[MAX_THEMES];

void detectSystemLanguage();
void setLanguageMode(int mode);
const char* getLanguageName(int lang);
void setTheme(AppTheme theme);
const char* getThemeName(AppTheme theme);
void applyThemeColors(ThemeColors* colors);

#endif
