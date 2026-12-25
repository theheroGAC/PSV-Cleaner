# PSV Cleaner Changelog

## Version 1.19

### Major Upgrades
- **GitHub Self-Updater**: Checks `https://api.github.com/repos/theheroGAC/PSV-Cleaner/releases/latest` for newer versions, displays release notes, downloads the `.vpk` with progress & emergency stop, verifies ZIP CRC-32 across all entries, and safely installs or stages the verified VPK.
- **Performance & 60 FPS Engine**: Batched `quarantine.idx` writes (`quarantineBeginBatch`/`EndBatch`), buffered 4 KB RAM `last_session.log` writes, atomic fast-path whitelist check when empty, mounted-volume cache skipping unmounted `uma0:`/`imc0:`, iterative stack sizing with zero per-file `malloc`, and removed extra UI sleep & periodic 360-frame full scans.
- **Redesigned Vita UI**: Layered shadow/highlight cards, rounded gradient progress bars, animated vector battery glyph + charging bolt, beveled `L`/`R` shoulder triggers, oval `START`/`SELECT` pills, and vector icons across Tools and Modes.
- **Universal App, Game & Port Cleaner**: Dynamically discovers and safely cleans temporary/cache/shader/log folders across ALL PS Vita Title IDs AND non-TitleID homebrew/port data directories (`ux0:data/*`, `uma0:data/*`, `imc0:data/*`), without hardcoding individual titles and without touching game assets, configs, patches, DLCs, or savedata.
- **Quarantine Safe Bin (Undo / Restore)**: Eligible `ux0:` items (`<= 64 MB`) can be safely moved instantaneously via metadata rename to `ux0:data/PSV_Cleaner/quarantine/` with one-button Restore or Purge inside the new Quarantine Restore Bin tool.
- **Dry-Run Simulation Mode**: Simulate any cleanup profile, Smart Clean, Preview Clean, Orphan Clean, Large File Clean, or TaiHEN Clean with full safety verification and session logging while modifying zero files.
- **System & Health Diagnostics**: Real-time hardware monitor displaying PS Vita model, username, confirm button layout, battery health (`SOH %`), cycle count, temperature, voltage, ARM/BUS/GPU clock speeds, free User/CDRAM/PhyCont RAM, mounted partition utilization, and `ur0:` low-space alerts.
- **Interactive Smart Clean & Session Audit Log**: Toggle individual cleanup groups directly on the Smart Clean preview screen, and inspect per-file audit actions (`DELETE`, `QUARANTINE`, `SKIP`, `DRY-RUN`, `FAIL`) in `last_session.log` from History.
- **Dashboard 2.0 & Header Telemetry**: Live storage health bars for all mounted partitions (`ux0:`, `ur0:`, `uma0:`, `imc0:`), Quarantine Bin summary, 1-press `[R]` Smart Clean shortcut, live battery %, and active `[DRY-RUN]` / `[SAFE-BIN]` status badges.
- **TaiHEN Auditor v2**: Marks critical CFW/storage plugins (`[CRIT]`) to prevent accidental removal and adds one-click safe auto-commenting of broken or duplicate `config.txt` lines (with automatic `config.txt.bak` creation).
- **Orphan Scanner & Save ZIP Backup v2**: Physical-cartridge-aware `appmeta/` detection (marks unverified bubbles as `REVIEW` instead of hiding or auto-deleting), multi-volume savedata ZIP backup (`ux0:`, `uma0:`, `imc0:`) with EOCD integrity verification, and batch ZIP backup for all orphan saves.
- **Full 7-Language Localization**: Translated all 52 Advanced Options names/descriptions and all new tools across EN, IT, ES, FR, DE, PT, and JP.

### Safety & Reliability Fixes
- **Zero-False-Positive Temp Extension Matching**: Fixed `isTempFile` so filenames containing substrings like `log` or `temp` (e.g. `dialogue.bin`, `catalog.dat`, `template.xml`) are never falsely matched, and removed `patch/`, `addcont/`, `rePatch/`, `reAddcont/` from per-app temp scanning.
- **Container Directory Protection (`safetyCanRemoveDir`)**: Preserves essential top-level directories (`ux0:temp`, `ux0:cache`, `ux0:data`, `ux0:download`, `ux0:picture`, `ux0:data/PSV_Cleaner`, etc.) and system files (`id.dat`, `app.db`, `iconlayout.ini`, `sce_pfs/`, `config.txt`).
- **Dynamic Heap `ScanWalker`**: Replaced fixed 512-slot static stack with dynamically growing heap stack (up to 16384 slots), preventing silent subtree skips on large storages.
- **Preview Deduplication & Accurate Byte Accounting**: Added O(1) normalized-path hash deduplication in Preview, removed overlapping `TEMP_PATHS` and user `download/` root auto-wiping, enabled incremental `ScanCache` updates, and tracked exact bytes across all cleanup stages.
- **Thread-Safe Atomics & Mutexes**: Protected shared counters, progress, whitelist, history/stats, quarantine index, title cache, and session logs with atomic operations and `SceKernelLwMutexWork` locks.
