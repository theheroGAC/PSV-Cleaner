#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include "psv_cleaner_safety.h"

static const char *const *g_curatedPaths = NULL;
static size_t g_curatedPathCount = 0;
static int g_userConfirmed = 0;
static SafetyWhitelistFn g_whitelistFn = NULL;

static const struct {
    const char *prefix;
    const char *reason;
} SAFETY_PROTECTED_PREFIXES[] = {
    {"ux0:app/", "system application data"},
    {"ux0:appmeta/", "system application metadata"},
    {"ux0:patch/", "game patch data"},
    {"ux0:addcont/", "game dlc data"},
    {"ux0:license/", "license data"},
    {"ux0:system/", "system data"},
    {"ux0:shell/", "shell data"},
    {"ux0:user/", "user data"},
    {"ux0:kd/", "system data"},
    {"ux0:mms/", "system data"},
    {"ux0:resource/", "system data"},
    {"ux0:saverom/", "system data"},
    {"ux0:registry/", "system registry"},
    {"ux0:config/", "system configuration"},
    {"ux0:tai/", "kernel plugin configuration"},
    {"ux0:ac/", "system data"},
    {"ux0:bd/", "system data"},
    {"ux0:rePatch/", "game mod data"},
    {"ux0:reAddcont/", "game mod dlc data"},
    {"ux0:data/PSV_Cleaner/", "cleaner configuration and backups"},
    {"ur0:app/", "system application data"},
    {"ur0:config/", "system configuration"},
    {"ur0:shell/", "shell data"},
    {"ur0:user/", "user data"},
    {"ur0:tai/", "kernel plugin configuration"},
    {"ur0:license/", "license data"},
    {"ur0:appmeta/", "system application metadata"},
    {"ur0:data/", "system data"},
    {"uma0:app/", "system application data"},
    {"uma0:appmeta/", "system application metadata"},
    {"uma0:patch/", "game patch data"},
    {"uma0:addcont/", "game dlc data"},
    {"uma0:license/", "license data"},
    {"uma0:user/", "user data"},
    {"uma0:tai/", "kernel plugin configuration"},
    {"uma0:PSV_Cleaner_Backups/", "savedata backups"},
    {"imc0:app/", "system application data"},
    {"imc0:appmeta/", "system application metadata"},
    {"imc0:patch/", "game patch data"},
    {"imc0:addcont/", "game dlc data"},
    {"imc0:license/", "license data"},
    {"imc0:user/", "user data"},
    {"imc0:tai/", "kernel plugin configuration"},
    {"vs0:", "system partition"},
    {"os0:", "system partition"},
    {"sa0:", "system partition"},
    {"vd0:", "system partition"},
    {"pd0:", "system partition"},
    {"tm0:", "system partition"},
    {"ud0:", "system partition"},
    {"gro0:", "cartridge partition"},
    {"grw0:", "cartridge save partition"},
    {"sd0:", "system partition"},
    {"xmc0:", "memory card partition"}
};

static const char *SAFETY_PROTECTED_EXACT[] = {
    "ux0:app",
    "ux0:appmeta",
    "ux0:patch",
    "ux0:addcont",
    "ux0:license",
    "ux0:data",
    "ux0:data/PSV_Cleaner",
    "ux0:data/PSV_Cleaner/quarantine",
    "ux0:data/PSV_Cleaner/saves_backup",
    "ux0:picture",
    "ux0:picture/SCREENSHOT",
    "ux0:video",
    "ux0:music",
    "ux0:photo",
    "ux0:download",
    "ux0:downloads",
    "ux0:user",
    "ux0:user/00",
    "ux0:user/00/savedata",
    "ux0:system",
    "ux0:temp",
    "ux0:cache",
    "ux0:log",
    "ux0:ptmp",
    "ux0:bgdl",
    "ux0:bgdl/t",
    "ux0:bgdl/w",
    "ux0:tai",
    "ux0:rePatch",
    "ux0:reAddcont",
    "ux0:pspemu",
    "ur0:app",
    "ur0:data",
    "ur0:user",
    "ur0:temp",
    "ur0:tai",
    "ur0:shell",
    "uma0:app",
    "uma0:data",
    "uma0:user",
    "uma0:temp",
    "uma0:cache",
    "uma0:log",
    "uma0:ptmp",
    "uma0:tai",
    "uma0:PSV_Cleaner_Backups",
    "imc0:app",
    "imc0:data",
    "imc0:user",
    "imc0:temp",
    "imc0:cache",
    "imc0:log",
    "imc0:ptmp",
    "imc0:tai"
};

static const char *SAFETY_PROTECTED_CONTAINER_DIRS[] = {
    "ux0:temp",
    "ux0:data/temp",
    "ux0:cache",
    "ux0:log",
    "ux0:ptmp",
    "ux0:data",
    "ux0:download",
    "ux0:download/temp",
    "ux0:downloads",
    "ux0:downloads/temp",
    "ux0:bgdl",
    "ux0:bgdl/t",
    "ux0:bgdl/w",
    "ux0:picture",
    "ux0:picture/.thumbnails",
    "ux0:picture/SCREENSHOT",
    "ux0:video",
    "ux0:video/.thumbnails",
    "ux0:music",
    "ux0:music/.cache",
    "ux0:photo",
    "ux0:photo/cache",
    "ux0:VitaShell/trash",
    "ux0:VitaShell/cache",
    "ux0:VitaShell/temp",
    "ux0:VitaShell/log",
    "ux0:data/VitaDB",
    "ux0:data/PSV_Cleaner",
    "ux0:data/PSV_Cleaner/quarantine",
    "ux0:data/PSV_Cleaner/saves_backup",
    "ux0:notification",
    "ur0:temp",
    "ur0:temp/sqlite",
    "ur0:data",
    "ur0:shell",
    "ur0:shell/temp",
    "uma0:temp",
    "uma0:cache",
    "uma0:log",
    "uma0:ptmp",
    "uma0:data",
    "uma0:bgdl/t",
    "uma0:bgdl/w",
    "imc0:temp",
    "imc0:cache",
    "imc0:log",
    "imc0:ptmp",
    "imc0:data",
    "imc0:bgdl/w"
};

static int safetyCharUpper(int c) {
    if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
    return c;
}

static void safetyCopy(char *dst, size_t size, const char *src) {
    if (!dst || size == 0) return;
    dst[0] = '\0';
    if (!src) return;
    snprintf(dst, size, "%s", src);
}

static const char *safetyBaseName(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *colon = strrchr(path, ':');
    const char *base = path;
    if (slash) base = slash + 1;
    if (colon && colon + 1 > base) base = colon + 1;
    return base;
}

static void safetyNormalizePath(const char *src, char *dst, size_t size) {
    if (!dst || size == 0) return;
    dst[0] = '\0';
    if (!src) return;
    const char *colon = strchr(src, ':');
    if (colon && colon[1] == '/') {
        size_t prefixLen = (size_t)(colon - src) + 1;
        if (prefixLen < size) {
            memcpy(dst, src, prefixLen);
            snprintf(dst + prefixLen, size - prefixLen, "%s", colon + 2);
            return;
        }
    }
    snprintf(dst, size, "%s", src);
}

static int safetySamePath(const char *a, const char *b) {
    char na[SAFETY_MAX_PATH];
    char nb[SAFETY_MAX_PATH];
    safetyNormalizePath(a, na, sizeof(na));
    safetyNormalizePath(b, nb, sizeof(nb));
    size_t la = strlen(na);
    size_t lb = strlen(nb);
    if (la > 0 && na[la - 1] == '/') la--;
    if (lb > 0 && nb[lb - 1] == '/') lb--;
    if (la != lb) return 0;
    return strncasecmp(na, nb, la) == 0;
}

static int safetyHasComponent(const char *path, const char *name) {
    size_t nameLen = strlen(name);
    const char *p = path;

    while (*p) {
        while (*p == '/' || *p == ':') p++;
        const char *start = p;
        while (*p && *p != '/' && *p != ':') p++;

        size_t len = (size_t)(p - start);
        if (len == nameLen && len > 0 && strncasecmp(start, name, len) == 0) return 1;
    }

    return 0;
}

static int safetyHasExtension(const char *path, const char *ext) {
    const char *base = safetyBaseName(path);
    size_t baseLen = strlen(base);
    size_t extLen = strlen(ext);

    if (baseLen <= extLen) return 0;
    if (base[baseLen - extLen - 1] != '.') return 0;
    return strncasecmp(base + baseLen - extLen, ext, extLen) == 0;
}

static int safetyIsHardSystemPath(const char *path) {
    char normPath[SAFETY_MAX_PATH];
    safetyNormalizePath(path, normPath, sizeof(normPath));
    static const char *HARD_PREFIXES[] = {
        "os0:", "vs0:", "sa0:", "vd0:", "pd0:", "tm0:", "ud0:", "gro0:", "grw0:", "sd0:", "xmc0:",
        "ux0:app/", "ur0:app/", "uma0:app/", "imc0:app/",
        "ux0:user/", "ur0:user/", "uma0:user/", "imc0:user/",
        "ux0:tai/", "ur0:tai/", "uma0:tai/", "imc0:tai/",
        "ux0:system/", "ux0:shell/", "ux0:kd/", "ux0:mms/", "ux0:resource/", "ux0:saverom/",
        "ux0:registry/", "ux0:config/", "ux0:ac/", "ux0:bd/",
        "ur0:config/", "ur0:shell/", "ur0:data/",
        "ux0:data/PSV_Cleaner/"
    };
    for (size_t i = 0; i < sizeof(HARD_PREFIXES) / sizeof(HARD_PREFIXES[0]); i++) {
        size_t len = strlen(HARD_PREFIXES[i]);
        if (strncasecmp(normPath, HARD_PREFIXES[i], len) == 0) return 1;
    }
    return 0;
}

static const char *safetyProtectedReason(const char *path) {
    char normPath[SAFETY_MAX_PATH];
    safetyNormalizePath(path, normPath, sizeof(normPath));
    for (size_t i = 0; i < sizeof(SAFETY_PROTECTED_PREFIXES) / sizeof(SAFETY_PROTECTED_PREFIXES[0]); i++) {
        size_t len = strlen(SAFETY_PROTECTED_PREFIXES[i].prefix);
        if (strncasecmp(normPath, SAFETY_PROTECTED_PREFIXES[i].prefix, len) == 0) {
            return SAFETY_PROTECTED_PREFIXES[i].reason;
        }
    }
    return NULL;
}

int safetyMatchWildcard(const char *pattern, const char *text) {
    if (!pattern || !text) return 0;
    const char *p = pattern;
    const char *t = text;
    const char *star = NULL;
    const char *starText = NULL;

    while (*t) {
        if (*p == '*') {
            star = p++;
            starText = t;
        } else if (*p == '?' || safetyCharUpper((unsigned char)*p) == safetyCharUpper((unsigned char)*t)) {
            p++;
            t++;
        } else if (star) {
            p = star + 1;
            t = ++starText;
        } else {
            return 0;
        }
    }

    while (*p == '*') p++;
    return *p == '\0';
}

void safetyInit(const char *const *tempPaths, size_t count) {
    g_curatedPaths = tempPaths;
    g_curatedPathCount = count;
}

void safetySetWhitelistCallback(SafetyWhitelistFn fn) {
    g_whitelistFn = fn;
}

void safetySetUserConfirmed(int confirmed) {
    g_userConfirmed = confirmed ? 1 : 0;
}

int safetyUserConfirmed(void) {
    return g_userConfirmed;
}

int safetyPathIsValid(const char *path) {
    if (!path) return 0;

    size_t len = strlen(path);
    if (len == 0 || len >= SAFETY_MAX_PATH) return 0;
    if (strstr(path, "..") != NULL) return 0;
    if (strstr(path, "//") != NULL) return 0;

    const char *colon = strchr(path, ':');
    if (!colon || colon == path) return 0;
    if ((size_t)(colon - path) > 8) return 0;
    if (strrchr(path, ':') != colon) return 0;

    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c < 0x20 || c == 0x7f) return 0;
        if (c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') return 0;
    }

    return 1;
}

int safetyIsVolumeRoot(const char *path) {
    if (!path) return 0;
    size_t len = strlen(path);
    if (len < 4) return 0;

    const char *colon = strchr(path, ':');
    if (!colon) return 0;
    size_t prefixLen = (size_t)(colon - path);
    if (prefixLen < 3 || prefixLen > 4) return 0;

    for (size_t i = 0; i < prefixLen; i++) {
        int c = safetyCharUpper((unsigned char)path[i]);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
    }

    if (len == prefixLen + 1) return 1;
    if (len == prefixLen + 2 && path[prefixLen + 1] == '/') return 1;
    return 0;
}

int safetyIsProtectedSystemFile(const char *path) {
    if (!path) return 1;
    char normPath[SAFETY_MAX_PATH];
    safetyNormalizePath(path, normPath, sizeof(normPath));
    const char *base = safetyBaseName(normPath);
    if (!base || base[0] == '\0') return 0;

    if (strcasecmp(base, "id.dat") == 0) return 1;
    if (strcasecmp(base, "app.db") == 0) return 1;
    if (strcasecmp(base, "iconlayout.ini") == 0) return 1;
    if (strcasecmp(base, "boot_config.txt") == 0) return 1;
    if (strcasecmp(base, "config.txt") == 0 && safetyHasComponent(normPath, "tai")) return 1;
    if (safetyHasComponent(normPath, "sce_pfs")) return 1;
    if (safetyHasComponent(normPath, "app") && strcasecmp(base, "eboot.bin") == 0) return 1;
    if (strncasecmp(normPath, "ux0:data/PSV_Cleaner/", 21) == 0 &&
        strncasecmp(normPath, "ux0:data/PSV_Cleaner/quarantine/", 32) != 0) {
        return 1;
    }
    return 0;
}

int safetyPathIsProtected(const char *path) {
    if (!safetyPathIsValid(path)) return 1;
    if (safetyIsVolumeRoot(path)) return 1;
    if (safetyIsProtectedSystemFile(path)) return 1;

    for (size_t i = 0; i < sizeof(SAFETY_PROTECTED_EXACT) / sizeof(SAFETY_PROTECTED_EXACT[0]); i++) {
        if (safetySamePath(path, SAFETY_PROTECTED_EXACT[i])) return 1;
    }

    if (safetyProtectedReason(path) != NULL) return 1;
    return 0;
}

int safetyCanRemoveDir(const char *path) {
    if (!safetyPathIsValid(path)) return 0;
    if (safetyIsVolumeRoot(path)) return 0;

    for (size_t i = 0; i < sizeof(SAFETY_PROTECTED_EXACT) / sizeof(SAFETY_PROTECTED_EXACT[0]); i++) {
        if (safetySamePath(path, SAFETY_PROTECTED_EXACT[i])) return 0;
    }

    for (size_t i = 0; i < sizeof(SAFETY_PROTECTED_CONTAINER_DIRS) / sizeof(SAFETY_PROTECTED_CONTAINER_DIRS[0]); i++) {
        if (safetySamePath(path, SAFETY_PROTECTED_CONTAINER_DIRS[i])) return 0;
    }

    if (g_whitelistFn && g_whitelistFn(path, NULL)) return 0;
    return 1;
}

int safetyPathIsCurated(const char *path) {
    if (!path) return 0;

    char normPath[SAFETY_MAX_PATH];
    safetyNormalizePath(path, normPath, sizeof(normPath));

    for (size_t i = 0; i < g_curatedPathCount; i++) {
        const char *entry = g_curatedPaths ? g_curatedPaths[i] : NULL;
        if (!entry || entry[0] == '\0') continue;

        char normEntry[SAFETY_MAX_PATH];
        safetyNormalizePath(entry, normEntry, sizeof(normEntry));

        if (strchr(normEntry, '*') != NULL) {
            if (safetyMatchWildcard(normEntry, normPath)) return 1;
            continue;
        }

        size_t entryLen = strlen(normEntry);
        if (strncasecmp(normPath, normEntry, entryLen) == 0) {
            if (normEntry[entryLen - 1] == '/' || normPath[entryLen] == '\0' || normPath[entryLen] == '/') {
                return 1;
            }
        }

        if (entryLen > 0 && normEntry[entryLen - 1] == '/') {
            if (strlen(normPath) == entryLen - 1 && strncasecmp(normPath, normEntry, entryLen - 1) == 0) return 1;
        }
    }

    return 0;
}

int safetyIsValidTitleId(const char *titleId) {
    if (!titleId) return 0;

    size_t len = strlen(titleId);
    if (len != 9) return 0;

    int hasLetter = 0;
    for (size_t i = 0; i < len; i++) {
        int c = (unsigned char)titleId[i];
        if (c >= 'a' && c <= 'z') return 0;
        if (c >= 'A' && c <= 'Z') {
            hasLetter = 1;
            continue;
        }
        if (c >= '0' && c <= '9') continue;
        return 0;
    }

    return hasLetter;
}

int safetyIsDumpFileName(const char *name) {
    if (!name || name[0] == '\0') return 0;

    if (strncasecmp(name, "psp2core", 8) == 0 || strncasecmp(name, "psp2dmp", 7) == 0) return 1;
    if (safetyHasExtension(name, "psp2core")) return 1;
    if (safetyHasExtension(name, "psp2dmp")) return 1;

    size_t len = strlen(name);
    if (len > 12 && strncasecmp(name + len - 12, ".psp2dmp.tmp", 12) == 0) return 1;

    return 0;
}

static int safetyIsCacheLike(const char *path) {
    if (safetyHasComponent(path, "cache")) return 1;
    if (safetyHasComponent(path, "caches")) return 1;
    if (safetyHasComponent(path, "thumbnails")) return 1;
    if (safetyHasComponent(path, ".thumbnails")) return 1;
    if (safetyHasComponent(path, ".cache")) return 1;
    if (safetyHasExtension(path, "cache")) return 1;
    return 0;
}

static int safetyIsCrashLike(const char *path) {
    if (safetyHasComponent(path, "crash")) return 1;
    if (safetyHasComponent(path, "dumps")) return 1;
    if (safetyHasComponent(path, "crash_dumps")) return 1;
    return 0;
}

static int safetyIsTempLike(const char *path) {
    if (safetyHasComponent(path, "temp")) return 1;
    if (safetyHasComponent(path, "tmp")) return 1;
    if (safetyHasComponent(path, "logs")) return 1;
    if (safetyHasComponent(path, "log")) return 1;
    if (safetyHasComponent(path, "trash")) return 1;
    if (safetyHasComponent(path, "recent")) return 1;
    if (safetyHasComponent(path, "shaderlog")) return 1;
    if (safetyHasComponent(path, "patch_temp")) return 1;
    if (safetyHasComponent(path, "update_temp")) return 1;
    if (safetyHasComponent(path, "ptmp")) return 1;

    if (safetyHasExtension(path, "tmp")) return 1;
    if (safetyHasExtension(path, "temp")) return 1;
    if (safetyHasExtension(path, "log")) return 1;
    if (safetyHasExtension(path, "bak")) return 1;
    if (safetyHasExtension(path, "old")) return 1;
    if (safetyHasExtension(path, "swp")) return 1;

    return 0;
}

static int safetyIsInstallerPackage(const char *path) {
    if (safetyHasExtension(path, "vpk")) return 1;
    if (safetyHasExtension(path, "pkg")) return 1;
    if (safetyHasExtension(path, "zip")) return 1;
    if (safetyHasExtension(path, "7z")) return 1;
    if (safetyHasExtension(path, "rar")) return 1;
    if (safetyHasExtension(path, "cso")) return 1;
    return 0;
}

static void safetySet(SafetyItem *item, ItemCategory category, ItemGroup group, unsigned char certainty, const char *reason) {
    item->category = category;
    item->group = group;
    item->certainty = certainty;
    safetyCopy(item->reason, sizeof(item->reason), reason);
}

const char *safetyCategoryName(ItemCategory category) {
    switch (category) {
        case CAT_SAFE: return "SAFE";
        case CAT_REGENERABLE: return "REGENERABLE";
        case CAT_REVIEW: return "REVIEW";
        case CAT_PROTECTED: return "PROTECTED";
        case CAT_ORPHANED: return "ORPHANED";
    }
    return "UNKNOWN";
}

const char *safetyGroupLabel(ItemGroup group) {
    switch (group) {
        case GRP_TEMPORARY: return "Temporary";
        case GRP_CACHE: return "Cache";
        case GRP_CRASH: return "Crash dumps";
        case GRP_ORPHANED: return "Orphaned";
        case GRP_REVIEW: return "Review";
        case GRP_PROTECTED: return "Protected";
    }
    return "Unknown";
}

static void safetyClassify(SafetyItem *item, int orphanHint) {
    const char *path = item->path;

    if (!safetyPathIsValid(path)) {
        safetySet(item, CAT_PROTECTED, GRP_PROTECTED, SAFETY_CERTAINTY_NONE, "invalid path");
        return;
    }

    if (safetyIsVolumeRoot(path)) {
        safetySet(item, CAT_PROTECTED, GRP_PROTECTED, SAFETY_CERTAINTY_NONE, "volume root");
        return;
    }

    if (safetyIsProtectedSystemFile(path)) {
        safetySet(item, CAT_PROTECTED, GRP_PROTECTED, SAFETY_CERTAINTY_NONE, "critical system file");
        return;
    }

    if (g_whitelistFn && g_whitelistFn(path, item->titleId)) {
        safetySet(item, CAT_PROTECTED, GRP_PROTECTED, SAFETY_CERTAINTY_NONE, "whitelisted by user");
        return;
    }

    if (safetyIsDumpFileName(safetyBaseName(path))) {
        safetySet(item, CAT_SAFE, GRP_CRASH, SAFETY_CERTAINTY_PROBABLE, "crash dump file");
        return;
    }

    item->curated = (unsigned char)(safetyPathIsCurated(path) ? 1 : 0);

    if (orphanHint != SAFETY_ORPHAN_NONE) {
        if (!safetyIsValidTitleId(item->titleId)) {
            if (orphanHint == SAFETY_ORPHAN_CERTAIN) {
                safetySet(item, CAT_ORPHANED, GRP_ORPHANED, SAFETY_CERTAINTY_CERTAIN, "orphaned application data");
            } else {
                item->orphan_review = 1;
                safetySet(item, CAT_REVIEW, GRP_REVIEW, SAFETY_CERTAINTY_PROBABLE, "possible orphan data");
            }
            return;
        }

        if (orphanHint == SAFETY_ORPHAN_CERTAIN) {
            safetySet(item, CAT_ORPHANED, GRP_ORPHANED, SAFETY_CERTAINTY_CERTAIN, "data of an uninstalled application");
        } else {
            item->orphan_review = 1;
            safetySet(item, CAT_REVIEW, GRP_REVIEW, SAFETY_CERTAINTY_PROBABLE, "possible orphan, review recommended");
        }
        return;
    }

    if (safetyHasComponent(path, "SCREENSHOT")) {
        safetySet(item, CAT_REVIEW, GRP_REVIEW, SAFETY_CERTAINTY_PROBABLE, "user screenshots");
        return;
    }

    if (item->curated) {
        if (safetyIsCacheLike(path)) {
            safetySet(item, CAT_REGENERABLE, GRP_CACHE, SAFETY_CERTAINTY_PROBABLE, "regenerable cache");
        } else if (safetyIsCrashLike(path)) {
            safetySet(item, CAT_SAFE, GRP_CRASH, SAFETY_CERTAINTY_PROBABLE, "crash dump storage");
        } else {
            safetySet(item, CAT_SAFE, GRP_TEMPORARY, SAFETY_CERTAINTY_PROBABLE, "known temporary location");
        }
        return;
    }

    if (safetyPathIsProtected(path)) {
        const char *protection = safetyProtectedReason(path);
        if (protection != NULL) {
            char reason[SAFETY_MAX_REASON];
            snprintf(reason, sizeof(reason), "protected: %s", protection);
            safetySet(item, CAT_PROTECTED, GRP_PROTECTED, SAFETY_CERTAINTY_NONE, reason);
        } else {
            safetySet(item, CAT_PROTECTED, GRP_PROTECTED, SAFETY_CERTAINTY_NONE, "protected system path");
        }
        return;
    }

    if (safetyIsCacheLike(path)) {
        safetySet(item, CAT_REGENERABLE, GRP_CACHE, SAFETY_CERTAINTY_PROBABLE, "cache data");
        return;
    }

    if (safetyIsCrashLike(path)) {
        safetySet(item, CAT_SAFE, GRP_CRASH, SAFETY_CERTAINTY_PROBABLE, "crash dump storage");
        return;
    }

    if (safetyIsTempLike(path)) {
        safetySet(item, CAT_SAFE, GRP_TEMPORARY, SAFETY_CERTAINTY_PROBABLE, "temporary file");
        return;
    }

    if (safetyIsInstallerPackage(path)) {
        safetySet(item, CAT_REVIEW, GRP_REVIEW, SAFETY_CERTAINTY_PROBABLE, "installer package");
        return;
    }

    safetySet(item, CAT_REVIEW, GRP_REVIEW, SAFETY_CERTAINTY_PROBABLE, "not a known cleanup target");
}

void safetyItemInitWithTitle(SafetyItem *item, const char *path, unsigned long long size, int orphanHint, const char *titleId) {
    if (!item) return;

    memset(item, 0, sizeof(*item));
    safetyCopy(item->path, sizeof(item->path), path);
    if (titleId) safetyCopy(item->titleId, sizeof(item->titleId), titleId);
    item->size = size;
    item->certainty = SAFETY_CERTAINTY_PROBABLE;
    safetyClassify(item, orphanHint);
    safetyRecompute(item);
}

void safetyItemInit(SafetyItem *item, const char *path, unsigned long long size, int orphanHint) {
    safetyItemInitWithTitle(item, path, size, orphanHint, NULL);
}

void safetySetItemReason(SafetyItem *item, const char *reason) {
    if (!item) return;
    safetyCopy(item->reason, sizeof(item->reason), reason);
}

void safetyRecompute(SafetyItem *item) {
    int allowed = 0;

    if (!item) return;

    switch (item->category) {
        case CAT_SAFE:
        case CAT_REGENERABLE:
            allowed = 1;
            break;
        case CAT_ORPHANED:
            allowed = (item->certainty >= SAFETY_CERTAINTY_CERTAIN || item->user_selected);
            break;
        case CAT_REVIEW:
            allowed = (item->user_selected && item->certainty >= SAFETY_CERTAINTY_PROBABLE);
            break;
        default:
            allowed = 0;
            break;
    }

    item->deletion_allowed = (unsigned char)allowed;
}

int safetyVerifyDelete(const SafetyItem *item, char *reasonOut, size_t reasonSize) {
    if (reasonOut && reasonSize > 0) reasonOut[0] = '\0';

    if (!item) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "missing item");
        return 0;
    }

    if (!safetyPathIsValid(item->path)) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "invalid path");
        return 0;
    }

    if (safetyIsVolumeRoot(item->path)) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "volume root");
        return 0;
    }

    if (safetyIsProtectedSystemFile(item->path)) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "critical system file");
        return 0;
    }

    if (g_whitelistFn && g_whitelistFn(item->path, item->titleId)) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "whitelisted item");
        return 0;
    }

    if (item->category == CAT_PROTECTED) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "protected item");
        return 0;
    }

    if (!item->deletion_allowed) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "classification does not allow deletion");
        return 0;
    }

    if (safetyHasComponent(item->path, "SCREENSHOT") && !item->user_selected) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "screenshots require explicit selection");
        return 0;
    }

    if (safetyPathIsProtected(item->path)) {
        int exempt = 0;
        if (safetyPathIsCurated(item->path)) {
            exempt = 1;
        } else if (safetyIsDumpFileName(safetyBaseName(item->path))) {
            exempt = 1;
        } else if (!safetyIsHardSystemPath(item->path)) {
            if (item->category == CAT_ORPHANED && item->certainty >= SAFETY_CERTAINTY_CERTAIN) {
                exempt = 1;
            } else if (item->category == CAT_REVIEW && item->orphan_review && item->user_selected && item->certainty >= SAFETY_CERTAINTY_PROBABLE) {
                exempt = 1;
            }
        }

        if (!exempt) {
            if (reasonOut) safetyCopy(reasonOut, reasonSize, "protected system path");
            return 0;
        }
    }

    if (!safetyUserConfirmed() && !item->user_selected) {
        if (reasonOut) safetyCopy(reasonOut, reasonSize, "user confirmation required");
        return 0;
    }

    return 1;
}

void safetyPlanReset(SmartCleanPlan *plan) {
    if (!plan) return;
    memset(plan, 0, sizeof(*plan));
}

void safetyPlanResetDefaults(SmartCleanPlan *plan) {
    if (!plan) return;

    memset(plan, 0, sizeof(*plan));
    plan->enabled[GRP_TEMPORARY] = 1;
    plan->enabled[GRP_CACHE] = 1;
    plan->enabled[GRP_CRASH] = 1;
    plan->enabled[GRP_ORPHANED] = 1;
    plan->enabled[GRP_REVIEW] = 0;
    plan->enabled[GRP_PROTECTED] = 0;
}

void safetyPlanAdd(SmartCleanPlan *plan, const SafetyItem *item) {
    if (!plan || !item) return;
    if ((unsigned int)item->group > (unsigned int)GRP_PROTECTED) return;

    plan->files[item->group]++;
    plan->bytes[item->group] += item->size;
}

int safetyGroupDeletable(ItemGroup group, const SmartCleanPlan *plan) {
    if (!plan) return 0;
    if ((unsigned int)group > (unsigned int)GRP_PROTECTED) return 0;
    if (group == GRP_REVIEW || group == GRP_PROTECTED) return 0;
    return plan->enabled[group] ? 1 : 0;
}

unsigned long long safetyPlanPotentialBytes(const SmartCleanPlan *plan) {
    unsigned long long total = 0;

    if (!plan) return 0;

    for (ItemGroup group = GRP_TEMPORARY; group <= GRP_PROTECTED; group++) {
        if (safetyGroupDeletable(group, plan)) total += plan->bytes[group];
    }

    return total;
}

unsigned long long safetyPlanPotentialFiles(const SmartCleanPlan *plan) {
    unsigned long long total = 0;

    if (!plan) return 0;

    for (ItemGroup group = GRP_TEMPORARY; group <= GRP_PROTECTED; group++) {
        if (safetyGroupDeletable(group, plan)) total += plan->files[group];
    }

    return total;
}

void safetyStatsAdd(CleanScanStats *stats, const SafetyItem *item) {
    if (!stats || !item) return;

    stats->filesScanned++;

    switch (item->category) {
        case CAT_SAFE:
            stats->filesSafe++;
            stats->bytesSafe += item->size;
            break;
        case CAT_REGENERABLE:
            stats->filesRegenerable++;
            stats->bytesRegenerable += item->size;
            break;
        case CAT_ORPHANED:
            stats->filesOrphaned++;
            stats->bytesOrphaned += item->size;
            break;
        case CAT_REVIEW:
            stats->filesReview++;
            stats->bytesReview += item->size;
            break;
        default:
            stats->filesProtected++;
            stats->bytesProtected += item->size;
            break;
    }
}
