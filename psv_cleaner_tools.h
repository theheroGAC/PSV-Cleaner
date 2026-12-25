#ifndef PSV_CLEANER_TOOLS_H
#define PSV_CLEANER_TOOLS_H

#include <stddef.h>
#include "psv_cleaner_core.h"

#define WHITELIST_MAX_ITEMS 128
#define HISTORY_MAX_ENTRIES 100
#define TAI_MAX_ITEMS 128
#define LARGE_MAX_ITEMS 192
#define QUARANTINE_MAX_ITEMS 128
#define QUARANTINE_MAX_ITEM_BYTES (64ULL * 1024ULL * 1024ULL)
#define SESSION_LOG_MAX_LINES 160

typedef struct {
    char timestamp[24];
    char mode[32];
    int deleted;
    int failed;
    int interrupted;
    unsigned long long bytesFreed;
} HistoryEntry;

typedef struct {
    unsigned int totalCleanups;
    unsigned long long totalFilesDeleted;
    unsigned long long totalBytesFreed;
} LifetimeStats;

typedef enum {
    TAI_OK = 0,
    TAI_UNUSED = 1,
    TAI_BROKEN = 2,
    TAI_DUPLICATE = 3,
    TAI_BACKUP = 4,
    TAI_CONFLICT = 5
} TaiStatus;

typedef struct {
    char path[MAX_PATH_LENGTH];
    char section[32];
    TaiStatus status;
    unsigned long long size;
    unsigned char userSelected;
    unsigned char isCritical;
} TaiAuditEntry;

typedef struct {
    int hasUx0Tai;
    int hasUr0Tai;
    int hasUx0Config;
    int hasUr0Config;
    int conflictDetected;
    char activeConfig[64];
    int entryCount;
    int unusedCount;
    int brokenCount;
    int duplicateCount;
    TaiAuditEntry entries[TAI_MAX_ITEMS];
} TaiAuditState;

typedef enum {
    LARGE_KIND_SIZE = 0,
    LARGE_KIND_VPK = 1,
    LARGE_KIND_PKG = 2,
    LARGE_KIND_ARCHIVE = 3
} LargeFileKind;

typedef enum {
    LARGE_FILTER_ALL = 0,
    LARGE_FILTER_PACKAGES = 1,
    LARGE_FILTER_ARCHIVES = 2
} LargeFilterMode;

typedef struct {
    char path[MAX_PATH_LENGTH];
    unsigned long long size;
    LargeFileKind kind;
    unsigned char selected;
} LargeFileItem;

typedef struct {
    char id[24];
    char timestamp[24];
    char origPath[MAX_PATH_LENGTH];
    char storePath[MAX_PATH_LENGTH];
    unsigned long long size;
    int isDir;
    unsigned char selected;
} QuarantineItem;

typedef struct {
    char name[8];
    int mounted;
    unsigned long long totalSize;
    unsigned long long freeSize;
    unsigned long long usedSize;
    int usedPercent;
} SysDiagVolume;

typedef struct {
    int model;
    int isPstv;
    int enterButton;
    char username[32];
    int batPercent;
    int batCharging;
    int batTempC;
    int batVoltMv;
    int batSoh;
    int batCycles;
    int armClk;
    int busClk;
    int gpuClk;
    unsigned int freeUserMem;
    unsigned int freeCdram;
    unsigned int freePhycont;
    int ur0LowSpace;
    int volumeCount;
    SysDiagVolume volumes[8];
} SystemDiagInfo;

typedef struct {
    int hasChecked;
    int checking;
    int downloading;
    int netError;
    int updateAvailable;
    int installedDirect;
    int downloadPct;
    unsigned long long expectedSize;
    unsigned long long downloadedBytes;
    char currentVer[16];
    char latestVer[16];
    char downloadUrl[512];
    char releaseNotes[512];
    char savedVpkPath[MAX_PATH_LENGTH];
    char statusMsg[128];
} UpdateState;

extern TaiAuditState g_taiAudit;
extern LargeFileItem g_largeItems[LARGE_MAX_ITEMS];
extern volatile int g_largeItemCount;
extern volatile int g_largeTruncated;
extern int g_largeMinSizeMB;
extern LargeFilterMode g_largeFilterMode;
extern QuarantineItem g_quarantineItems[QUARANTINE_MAX_ITEMS];
extern volatile int g_quarantineCount;
extern SystemDiagInfo g_sysDiag;
extern UpdateState g_updateState;

void toolsInit();

int sfoReadTitle(const char *sfoPath, char *outTitle, size_t outSize);
void resolveTitleName(const char *titleId, char *outName, size_t outSize);
void clearTitleNameCache();

void whitelistLoad();
void whitelistSave();
int whitelistAdd(const char *entry);
int whitelistRemove(int index);
void whitelistClear();
int whitelistCheck(const char *path, const char *titleId);
int whitelistGetCount();
const char *whitelistGetItem(int index);

void historyLoad();
void historyAppend(const char *mode, int deleted, int failed, int interrupted, unsigned long long bytesFreed);
int historyGetCount();
const HistoryEntry *historyGetEntry(int index);
void historyGetLifetimeStats(LifetimeStats *outStats);
void historyClear();

void sessionLogBegin(const char *mode, int dryRun);
void sessionLogEntry(const char *action, const char *path, unsigned long long size, const char *note);
void sessionLogEnd(int deleted, int quarantined, int skipped, int failed, unsigned long long bytesRecovered);
int sessionLogReadLines(char lines[][160], int maxLines);

void quarantineLoad();
void quarantineBeginBatch();
void quarantineEndBatch();
int quarantineMoveItem(const char *path, unsigned long long size, int isDir);
int quarantineRestoreItem(int index);
int quarantineDeleteItem(int index);
void quarantineClearAll();
unsigned long long quarantineTotalBytes();

int backupDirToZip(const char *srcDir, const char *zipPath, unsigned long long *outUncompressed, unsigned long long *outCompressed);
int backupOrphanSaveZip(const char *titleId, const char *saveDir, int deleteAfterBackup, char *outZipPath, size_t outZipSize);
int backupAllOrphanSavesZip(int *outCount, char *outSummary, size_t outSize);

void taiAuditRun();
int taiBackupConfig(char *outBackupPath, size_t outSize);
int taiDisableBrokenAndDuplicates(char *outMsg, size_t outSize);
int taiDeleteUnusedSelected();

void largeFilesScanRun(int minSizeMB);
void largeFilesSelectAllPackages();
void largeFilesDeleteSelected();

void sysDiagGather();

int updateCompareVersions(const char *a, const char *b);
int updateParseReleaseJson(const char *json, char *outTag, size_t tagSize, char *outUrl, size_t urlSize, unsigned long long *outAssetSize, char *outNotes, size_t notesSize);
void updateCheckRun();
void updateDownloadAndInstall();

void analyzerBrowseDir(const char *dirPath);
int analyzerDeleteEntry(const char *path);

#endif
