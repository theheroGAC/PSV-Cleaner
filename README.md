# PSV Cleaner (v1.19)

**PSV Cleaner** is an advanced, safety-first maintenance utility, universal app/port cache cleaner, and hardware/storage diagnostics suite for PlayStation Vita and PlayStation TV (built upon the original [PSV-Cleaner](https://github.com/theheroGAC/PSV-Cleaner) by **theheroGAC**).

---

## What Makes v1.19 #1

- **Universal App, Game & Port Cleaner** – Automatically detects and safely cleans `cache/`, `temp/`, `tmp/`, `logs/`, `shader_cache/`, `dumps/` and strict temporary extensions across ALL installed Vita games (`ux0:app/`, `uma0:app/`, `imc0:app/`, `ur0:app/`) AND homebrew/port data folders (`ux0:data/*`, `uma0:data/*`, `imc0:data/*`) without touching game assets, configs, patches, DLCs, or savedata.
- **Quarantine Safe Bin (Undo / Restore)** – Moves eligible `ux0:` items (`<= 64 MB`) instantaneously into `ux0:data/PSV_Cleaner/quarantine/` so anything can be restored with one button press.
- **Dry-Run Simulation Mode** – Preview exact cleanup impact and full audit logs with zero modifications to storage.
- **Multi-Tier Safety Engine v2 (`psv_cleaner_safety`)** – Strictly protects `os0:`, `vs0:`, `sa0:`, `vd0:`, `gro0:`, `grw0:`, `tai/`, `savedata/`, `id.dat`, `app.db`, `sce_pfs/`, container directories, and user whitelists.
- **Dashboard & Live Partition Health** – Displays mounted partition usage bars (`ux0:`, `ur0:`, `uma0:`, `imc0:`), `ur0:` low-space alerts, Quarantine Bin summary, live battery icon & telemetry, and `[R]` instant Smart Clean.
- **11 Tools (`L` Trigger)**:
  1. **Storage Analyzer** – Cached partition switching, category breakdown, drill-down explorer, whitelist shortcut, safe delete/quarantine.
  2. **Smart Clean** – Interactive group checkboxes (`Temporary`, `Cache`, `Crash Dumps`, `Orphaned`) and detailed completion report.
  3. **Orphan Scanner** – Cartridge-aware orphan classification across `ux0:`, `uma0:`, `imc0:` plus single and batch ZIP backup of orphaned savedata.
  4. **Large File & Package Finder** – Size thresholds (`10/50/100/250 MB`), package/archive filters, and 1-press `Select All VPK/PKG`.
  5. **TaiHEN Plugin Auditor** – `ux0:tai/` vs `ur0:tai/` conflict detection, `[CRIT]` protection for core plugins, `config.txt.bak` backup, and safe auto-commenting of broken/duplicate lines.
  6. **Quarantine Restore Bin** – Restore moved files/directories back to their original paths or purge permanently.
  7. **System & Health Diagnostics** – Hardware model, battery SOH/cycles/temperature/voltage, CPU/BUS/GPU clocks, free RAM, and all mounted partitions.
  8. **History & Session Audit Log** – Lifetime recovered space plus full per-file audit log (`last_session.log`).
  9. **Whitelist Manager** – Persistent path and Title ID exclusions.
  10. **Check for Updates** – Checks GitHub Releases for newer PSV Cleaner versions, downloads & CRC-32 verifies the `.vpk`, and applies updates safely.
  11. **About & Controls** – Complete control legend and safety tier guide.
- **7 Full Languages** – `Auto`, `English`, `Italiano`, `Espanol`, `Francais`, `Deutsch`, `Portugues`, `Japanese` (all UI screens and all 52 Advanced Options localized).

---

## Building from Source

Requirements: [VitaSDK](https://vitasdk.org) and CMake + Ninja under MSYS2.

```bash
export VITASDK='C:/msys64/usr/local/vitasdk'
export TMP='C:/msys64/tmp' TEMP='C:/msys64/tmp' TMPDIR='C:/msys64/tmp'
export PATH="/c/msys64/mingw64/bin:/c/msys64/usr/local/vitasdk/bin:$PATH"

cd PSV-Cleaner-Pro
rm -rf build && mkdir build && cd build
cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE='C:/msys64/usr/local/vitasdk/share/vita.toolchain.cmake' ..
ninja
```

Also includes host-side safety invariant tests (`tests/test_safety_core.c`) runnable with MinGW GCC:

```bash
gcc -Wall -Wextra -Werror -I . tests/test_safety_core.c psv_cleaner_safety.c -o tests/test_safety_core.exe
./tests/test_safety_core.exe
```

---

## Credits

- **theheroGAC** – Original creator and lead developer of PSV Cleaner.
- **VitaSDK Team & Rinnegatamante** – VitaSDK toolchain and `vita2d`.
- **PS Vita Homebrew Community** – Testing and feedback.
