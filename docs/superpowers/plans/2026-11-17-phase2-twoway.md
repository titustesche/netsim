# Phase 2 Step 2 — Full Two-Way `.pkt` Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** NetSim adds devices to `.pkt` files, changes their modules, saves networks it built itself as `.pkt`, and uses `.pkt` as its only file format, so that Packet Tracer 9.0.1 opens every file NetSim writes as if Packet Tracer had made it.

**Architecture:** A runtime template library (`resources/pt-library/`: the user's own Packet Tracer 9.0.1 files, stripped of personal data by a developer option and gated by a privacy test) is the only source of devices, modules and the blank base document. New devices are clones of the library device Packet Tracer created (`PtTemplateCloner`, ids from a seeded `PtIds`, placed as Packet Tracer stacks), module changes are library module subtrees (`PtModuleSwapper`); both re-snapshot what they touch, and phase 1's writers then write NetSim's values as differences. A consistency check guards every save; anything without a template is left out with a warning, never refused. The compiled catalog is regenerated from the same library, and the UI offers only what the library holds.

**Tech Stack:** C++17, Qt 6.11 (QtCore in `src/core`, Quick/QML in the app), Qt Test, CMake/Ninja (`./bt.sh` builds and runs every suite), Python 3 for the catalog generator.

**Spec:** `docs/superpowers/specs/2026-11-17-phase2-twoway-design.md` (read it first; this plan cites it as §n). Research: `build/pt-rounds/templates/2026-11-17-template-analysis.md` (cited as "research §n"; §7 = `missing_devices.pkt`, §8 = `1841.pkt`). Phase 1 design `docs/superpowers/specs/2026-11-14-pkt-export-design.md` still applies except its `.netsim.json` parts and its §5.

## Global Constraints

- **Principle (user): as Packet Tracer-like as possible.** Every rule copies what Packet Tracer wrote in the library files; where the files do not show it, the code carries a `// UNVERIFIED (design §n)` comment. No invented reconciliations: no copying modules from the open document, no upgrading or synthesizing pre-9 subtrees.
- C++17, Qt 6.11 / QML, no new third-party libraries. Reuse `pktfile` (container), `ptxml` (`clone`, `insert`, `remove`), `pktports`, `pktimport`, `pktexport` (`DeviceWriter`, `CableWriter`, `mergeRunningConfig`), `QSaveFile`.
- Build and test with `./bt.sh` (new `tests/tst_*.cpp` files are picked up by the glob in `tests/CMakeLists.txt`; new `src/core/*.cpp` by the glob in `src/core/CMakeLists.txt`). Tests on the user's own labs run only through environment variables (`PKT_SAMPLE`, `PKT_SAMPLES_DIR`, `PKT_AB11`, `PKT_GREIFSWALD`, `PKT_ROUND4_OUT`); the lab paths are listed in `docs/superpowers/handover/2026-11-17-handover.md` ("Files and locations") — never copy them into code, commits or this repository's files.
- **No dependency on Packet Tracer (user)** — neither an installation nor its `.ptd` files. **No hardcoded device data (user):** improving or adding a device means replacing a `.pkt` in the library (§13).
- **§13 guarantee:** whether a component can be saved is decided by data only. No code names the components that have no template (no exclusion list, no special case, no id filter in the generator; `kVouched`, `kPortNames`, `handSuppliedModules`, `kNotSimulated` are never used to exclude a template). Warning texts are built from the model or module id. Reviewers grep for `IE-9320-26S2C`, `NM-4A/S`, `NM-2E2W`, `WIC-1ENET` in `src/` and `tools/` (outside `ptcatalog_generated.cpp`): no hits.
- **Library files.** Raw sources (read-only, never committed, never modified): `~/Desktop/NetSim Packet Tracer check/{Network Devices,End Devices,modules,missing_devices,1841}.pkt`; decoded copies in `build/pt-rounds/templates/`. Only stripped copies written by `apppackettracer --pkt-library-build` enter the repository, in `resources/pt-library/` (same names, plus the generated `base.pkt`). The privacy test runs in every `./bt.sh`. The optional deny-list named by `NETSIM_PRIVATE_STRINGS` lives at `build/private-strings.txt` (gitignored by `/build*/`) — never in a tracked file.
- **Library location:** `NETSIM_PT_LIBRARY` overrides (tests set it to `resources/pt-library` through `tests/CMakeLists.txt`); macOS `NetSim.app/Contents/Resources/pt-library/` (CMake `MACOSX_PACKAGE_LOCATION`, also for `build/dev`); Windows `pt-library\` next to the `.exe`; Linux `../share/netsim/pt-library/` relative to the binary, else `pt-library/` next to it. Nothing assumes a file name other than `base.pkt`.
- **Phase-1 fidelity:** an opened file saved without edits stays identical apart from whitespace; an edit changes only what was edited; the library is not even loaded when nothing new is added (`PtTemplateLibrary::loaded()` stays false).
- **All or nothing:** a failed save writes nothing and leaves `m_source` unchanged; `QSaveFile` protects the target. Leaving components out is not a failure.
- **`.pkt` is the only format (user).** `.netsim.json` is unreachable from the app: no Save As, no open, no migration texts. `src/core/serializer.*` stays only for existing tests (no new work, no version bump).
- **All random values** come from one injectable `PtIds` generator; tests seed it, and a fixed seed gives byte-identical output.
- **User-facing texts, verbatim** (`<…>` = filled in; device = display name, model in brackets):
  - "Switch3 (IE-9320-26S2C) and its 2 cables were left out of the saved file: NetSim has no Packet Tracer 9.0.1 template for this model yet." (1 cable: "and its 1 cable were left out"; no cable: "Switch3 (IE-9320-26S2C) was left out of the saved file: …")
  - "Router2: the NM-4A/S in slot 1 and its 1 cable were left out of the saved file (the slot is empty there): NetSim has no Packet Tracer 9.0.1 copy of this module yet." (slot = the slot's label; no cable: "Router2: the NM-4A/S in slot 1 was left out of the saved file (the slot is empty there): …")
  - "Cloud0 (Cloud-PT) and its cables were left out of the saved file: NetSim cannot create this device in Packet Tracer files yet."
  - "NetSim's device templates are missing (looked in <folder>); reinstalling NetSim restores them."
  - "Template file <name> could not be read and was skipped." (once per session)
  - "NetSim's blank Packet Tracer document is missing, so this network cannot be saved. Reinstalling NetSim restores it."
  - "NetSim could not build a valid Packet Tracer file (<first problem>). Nothing was saved. Please report this."
  - "3 boxes and text notes are not saved in Packet Tracer files yet; they will be missing when the file is opened again." (one note: "1 box or text note is not saved in Packet Tracer files yet; it will be missing when the file is opened again.")
  - "This file is from Packet Tracer 6.0. NetSim saves it as a new Packet Tracer 9 file; Save asks for a name. Parts NetSim cannot create are left out and listed when you save." (version = first two parts of `VERSION`)
  - "This is not a Packet Tracer file." · dialogs "Packet Tracer files (*.pkt *.pka)" + "All files (*)" / "Packet Tracer (*.pkt)" · command line "Packet Tracer file to open (*.pkt)".
  - Wording rule: say what happened and what to do; never use XML element names.
- **Packet Tracer stops:** each slice ends in a STOP task. Files go to `~/Desktop/NetSim Packet Tracer check/round4/<n>-<name>/` (never the scratchpad) with a plain-language `README.txt`; execution pauses until the user reports back. The next slice starts only when the stop passes; rework stays inside the slice that caused it.
- **UI check scripts** use `build/dev/apppackettracer.app/Contents/MacOS/apppackettracer --input "<script>" --screenshot <png>` (commands in `src/app/devtools.h`), screenshots into `build/ui-checks/` (gitignored). They never leave the user's real per-user settings (QSettings org "NetSim") changed: the first command is `eval JSON.stringify(uiSettings.shortcuts)` (copy the printed map), and the last commands restore it (`eval uiSettings.restoreDefaultShortcuts()` then one `eval uiSettings.assignShortcut(key, model)` per non-default entry of the printed map); scripts that click config sub-tabs read `uiSettings.configTab(kind)` first and set it back at the end.
- Commits after every task; messages end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Never stage `.gitignore` or `.ignore`; never commit raw or decoded Packet Tracer files other than `resources/pt-library/*.pkt` and `examples/*.pkt`.

## Review Focus

1. **A new device whose template carries the name of a device already in the opened file** (the 2911 template is "Router6"; AB11-style files have a "Router6"): adding it must not rename that device's external-port contexts or anything else. Test `newDeviceLeavesOtherContextsAlone` in Task 10.
2. **Saving a NetSim-made network twice** (from scratch, then again): the second save is incremental — nothing is cloned twice, an unedited second save changes nothing, and anything left out is warned about again. Tests `secondSaveIsIncremental` (Task 8) and `untitledNetworkSavesAsPkt` (Task 19).
3. **Deleting a device NetSim added after it was saved once**, then saving: no `LINK`, `NODE` or PDU names it, and the file stays consistent. Test `deletingASavedNewDeviceLeavesNoTrace` in Task 10.
4. **New devices named with spaces, umlauts, `&`, `<`, or two with the same name**: `ENGINE/NAME` and the `NODE` name are exactly the display name, and the file is consistent. Test `newDeviceNamesSurvive` in Task 8.
5. **Library folders and file names with spaces or umlauts, and other files in the folder** (the raw source folder also holds `README.txt`, lab copies and `round*/` folders): only the named sources are built, non-`.pkt` files are ignored without a warning. Tests `buildsFromSpacedFolders` (Task 3) and `ignoresOtherFilesAndSpaces` (Task 4); Task 3 stages exactly the five named sources.

---

## File Structure

| File | Responsibility |
|---|---|
| `src/core/pktcheck.h/.cpp` (new) | `ptPrivacyProblems`, `ptPrivateStrings`, `ptStripPersonalData`, `ptConsistencyProblems`. |
| `src/core/pktlibrary.h/.cpp` (new) | `PtTemplateLibrary` (folders, lazy load, gate, index, §2 pick, module lookup, rack heights, container kinds, rack template, `baseDocument`), `ptMakeBaseDocument`, `ptBuildLibrary`. |
| `src/core/pktclone.h/.cpp` (new) | `PtIds`, `ptRegenerateDevice`, `PtTemplateCloner` (§3, §4), `PtModuleSwapper` (§6). |
| `src/core/pktimport.h/.cpp` | `snapshotPtDevice` (one DEVICE alone). |
| `src/core/pktexport.h/.cpp` | Library parameter, structural pass, from-scratch export, left-out list, consistency gate, `insertInterfaceBlocks`/`removeInterfaceBlocks`, new box text. |
| `src/core/pktdocument.cpp`, `src/core/device.h/.cpp`, `src/core/topology.cpp` | `OwnedState::modules` = `Device::slotContent`; unsimulated slots changeable (§7). |
| `src/core/ptcatalog.h`, `src/core/ptcatalog_generated.cpp`, `tools/pt/extract_catalog.py`, `tools/pt/README.md` | `inLibrary` flags; generator `--library`; library workflow docs. |
| `src/core/catalog.h/.cpp` | `inPtLibrary`, `offeredModulesFor`, smaller hand tables. |
| `src/app/devtools.h/.cpp`, `src/app/main.cpp` | `--pkt-library-build`; command-line text. |
| `src/app/topologycontroller.h/.cpp`, `src/app/deviceobject.cpp`, `src/app/uisettings.cpp` | Library held; `.pkt`-only save/load; offered items only. |
| `qml/Main.qml`, `qml/ConfigTab.qml` | Dialogs and texts; changeable unsimulated slots. |
| `resources/pt-library/*.pkt` (new, committed) | Stripped library + `base.pkt`. |
| `examples/three-routers.pkt` (replaces `.netsim.json`) | Example network. |
| `CMakeLists.txt`, `tests/CMakeLists.txt`, `bt.sh` | Library in the bundle; `NETSIM_PT_LIBRARY` for tests; deny-list for the privacy test. |
| `tests/tst_pktcheck.cpp`, `tests/tst_pktlibrary.cpp`, `tests/tst_pktclone.cpp` (new); `tst_pktexport`, `tst_ptcatalog`, `tst_catalog`, `tst_bridge`, `tst_uisettings`, `tst_serializer` updated | Tests and the gated `prepareStop1`…`prepareStop5` helpers (in `tst_pktexport`). |

---

# Slice 1 — Library and base

### Task 1: Privacy gate and personal-data strip

**Files:**
- Create: `src/core/pktcheck.h`, `src/core/pktcheck.cpp`
- Test: `tests/tst_pktcheck.cpp` (links `simcore`, the default)

**Interfaces:**
- Produces (namespace `sim`):
  ```cpp
  // One line per problem, "<element path>: <what>" (Element::path()); empty = clean.
  QStringList ptPrivacyProblems(const ptxml::Element &root, const QStringList &privateStrings = {});
  // Lines of the file NETSIM_PRIVATE_STRINGS names (trimmed; blank lines and lines starting with # skipped); empty when unset or unreadable.
  QStringList ptPrivateStrings();
  // Empties or resets the §1.3 strip list in place.
  void ptStripPersonalData(ptxml::Element &root);
  ```

Gate (§1.3): non-empty `OPTIONS/RECENT_FILES` (any child), `COMMAND_LOGS` (any child), any `PHYSICALWORKSPACE` `NOTES` text, `NETWORK/DESCRIPTION`; `LAST_LOGON_TIME` other than "" or "0"; `LAST_LOGIN_SERVER` non-empty; `USER_PROFILE` other than `NAME` "Guest" with empty `EMAIL` and `ADDITIONAL_INFO`; in any text or attribute: drive-letter paths (`[A-Za-z]:[\\/]` followed by a path character), UNC paths (`\\host\share`: two backslashes, a host name, a backslash, a share name — `\\s`, `\\/g` and other regex escapes do not match), `/Users/<name>`, `/home/<name>`, `~/<x>`; any `privateStrings` entry (case-insensitive). Strip: `RECENT_FILES` children removed, `LAST_LOGON_TIME` "0", `LAST_LOGIN_SERVER` "", `COMMAND_LOGS` children removed, every `PHYSICALWORKSPACE` `NOTES` and `NETWORK/DESCRIPTION` emptied, `USER_PROFILE` = `NAME` Guest + empty `EMAIL`/`ADDITIONAL_INFO`, look-and-feel reset to one table `kFreshOptions` (UNVERIFIED until stop 1 — Packet Tracer's fresh values are not in any file): `APP_WIN_MAX` false, `APP_WIN_WIDTH` 1024, `APP_WIN_HEIGHT` 768, `DIALOG_MAX` false, `DIALOG_WIDTH` 700, `DIALOG_HEIGHT` 680, `COLORSCHEME` "", `ANSWER_TREE_SELECTED` 0, `ANSWER_TREE_CHECK_BOX` "". Elements a file lacks are not created.

- [ ] **Step 1: Write the failing tests** (`tst_pktcheck`, documents built as XML strings in the test):
  - `stripsPersonalData`: a document with three `RECENT_FILES/FILE` entries (`/Users/jane/Desktop/a.pkt`, `C:\Users\jane\b.pkt`, `\\nas\share\c.pkt`), `LAST_LOGON_TIME` 1789682520, `LAST_LOGIN_SERVER` CNL_Worldwide, one `COMMAND_LOGS` child, a `PHYSICALWORKSPACE` `NOTES` "my notes", `NETWORK/DESCRIPTION` "desc", `USER_PROFILE` `NAME` "Jane" `EMAIL` "j@x.org", `APP_WIN_WIDTH` 861 and two `DEVICE`s: before strip `ptPrivacyProblems` has ≥ 8 lines; after strip it is empty, `RECENT_FILES` has no children, `LAST_LOGON_TIME == "0"`, `USER_PROFILE/NAME == "Guest"`, `APP_WIN_WIDTH == "1024"`, still two `DEVICE`s.
  - `findsRealPathShapes` (`_data`): each of `C:\Users\a`, `C:/Temp/x`, `\\server\share`, `/Users/bob/x`, `/home/bob/x`, `~/lab.pkt` inside a `DEVICE` text gives exactly one problem whose text contains that element's path.
  - `passesScriptEscapes`: texts `var r = /\s+/;`, `s.replace(/\\/g, '/')`, `"\\s"` give no problem.
  - `usesTheDenyList`: `ptPrivacyProblems(doc, {"Acme School"})` flags a text "acme school lab"; with `NETSIM_PRIVATE_STRINGS` pointing at a temporary file `"# names\n\nAcme School\n"` `ptPrivateStrings() == {"Acme School"}`; unset → empty.
- [ ] **Step 2: Run** `./bt.sh -R pktcheck` — FAIL (does not compile).
- [ ] **Step 3: Implement** the three functions in `src/core/pktcheck.cpp`.
- [ ] **Step 4: Run** `./bt.sh -R pktcheck`, then `./bt.sh` — all pass.
- [ ] **Step 5: Commit** `feat(core): privacy gate and personal-data strip for Packet Tracer files`.

### Task 2: Consistency check

**Files:**
- Modify: `src/core/pktcheck.h/.cpp` (and `src/core/pktports.h/.cpp` only if a const `ptPortNames` overload is added)
- Test: `tests/tst_pktcheck.cpp`

**Interfaces:**
- Produces: `QStringList ptConsistencyProblems(const ptxml::Element &root);` — one plain sentence per problem (no XML names), naming devices by `ENGINE/NAME`, e.g. "two devices share the reference save-ref-id:5", "two devices share the memory address 3367", "the cable from R1 GigabitEthernet0/9 names a port R1 does not have", "the cable from R1 GigabitEthernet0/0 names a device that does not exist", "R1's place in the physical view points nowhere", "R1 is called Router6 in the physical view", "R1 is in a cluster that does not exist", "the port settings of a device named Ghost name a device that does not exist", "R1's serial number does not match its license line", "PC0's DHCP settings name a port it does not have", "the home rack points nowhere", "a line in the geographic view points nowhere", "the cable from R1 GigabitEthernet0/0 gives a wrong memory address for PC0", "R1's place in the physical view does not match its container".
- `ptPortNames(ptxml::Element &)` (pktports.h:23) is non-const: call it from the const check through a `const_cast` with a comment that it only reads, or add a const overload in `pktports` — nothing else changes there.

Checks (§10, research §3.5): `SAVE_REF_ID` and `DEV_ADDR` unique; every `LINK/CABLE` `FROM`, `TO`, `DCEDEV` names a device, each `PORT` (and `DCEPORT`) is one of that device's `ptPortNames` (skip devices whose ports cannot all be named), `FROM_DEVICE_MEM_ADDR`/`TO_DEVICE_MEM_ADDR` equal the ends' `DEV_ADDR`; `WORKSPACE/PHYSICAL` resolves to a `NODE` chain, `PHYSICAL_CPUR/PARENT_PATH` and `CONTAINER_ID` agree with it; `PHYSICALWORKSPACE/HOMERACK` and every geographic `Path`/`PhysicalObject1/2` resolve; every device `NODE` name equals its `ENGINE/NAME`; `DEVCLUSTERID` exists in `CLUSTERS`; every `EXT_PORT_MGR` `DEV_NAME` names a device; a `license udi … sn X` line matches `ENGINE/SERIALNUMBER`; host `DHCP_CLIENT/PORT_DATA_MAP/PORT_DATA_ENTRY/PORT`, `DHCPV6_MAIN/ENABLED_PORTS/PORT/PORT_NAME`, Server `DHCP_SERVERS/…/ASSOCIATED_PORT/NAME` and `NDV6/…/PORT_NAME` name ports the device has.

- [ ] **Step 1: Write the failing tests:** a helper `consistentDocument()` in the test builds a small valid document (location tree Intercity → Home City → Corporate Office → Main Wiring Closet → Rack with `HOMERACK`, root cluster, an 1841 `R1` with `license udi … sn FTX1524EKVV-` and matching `SERIALNUMBER`, a PC-PT `PC0` with `DHCP_CLIENT` naming `FastEthernet0`, one cable between them, one `EXT_PORT_MGR` context, matching `NODE`s). `consistentDocumentPasses`: no problems. `findsEachProblem` (`_data`, one mutation per row, each giving exactly one problem equal to the sentence above): duplicate `SAVE_REF_ID`, duplicate `DEV_ADDR` (PC0 takes R1's `DEV_ADDR` and the cable's `TO_DEVICE_MEM_ADDR` is updated with it, so only the duplicate is reported), cable `TO` unknown, cable `PORT` `GigabitEthernet0/9`, wrong `TO_DEVICE_MEM_ADDR`, `PHYSICAL` last uuid unknown, `PARENT_PATH` of another container, node name `Router6`, unknown `DEVCLUSTERID`, `EXT_PORT_MGR` `DEV_NAME` "Ghost", serial changed, `DHCP_CLIENT` port `Wireless0`, `HOMERACK` unknown, a geographic `Path` naming an unknown uuid (`consistentDocument()` holds one geographic line for this row).
- [ ] **Step 2: Run** `./bt.sh -R pktcheck` — FAIL.
- [ ] **Step 3: Implement** `ptConsistencyProblems`.
- [ ] **Step 4: Run** `./bt.sh` — all pass.
- [ ] **Step 5: Commit** `feat(core): consistency check for Packet Tracer documents`.

### Task 3: `--pkt-library-build`, the base document and the shipped library

**Files:**
- Create: `resources/pt-library/{Network Devices,End Devices,modules,missing_devices,1841,base}.pkt` (generated), `tests/tst_pktlibrary.cpp`
- Modify: `src/core/pktlibrary.h/.cpp` (create with the two functions below), `src/app/devtools.h/.cpp` (`runPktTool`), `src/app/main.cpp` (the tool list before `QGuiApplication`), `bt.sh`, `tools/pt/README.md`, `tests/tst_pktcheck.cpp`

**Interfaces:**
- Consumes: `ptStripPersonalData`, `ptPrivacyProblems`, `ptPrivateStrings`, `ptConsistencyProblems` (Tasks 1–2); `decodePktFile`, `encodePktFile`.
- Produces:
  ```cpp
  // base.pkt's document (§5) from a stripped Packet Tracer 9 document.
  std::unique_ptr<ptxml::Element> ptMakeBaseDocument(const ptxml::Element &stripped);
  // Strips every *.pkt directly in sourceDir into outDir under the same name and writes outDir/base.pkt
  // from sourceDir/baseSource. Fails (writing nothing) if any result fails the privacy gate (with
  // ptPrivateStrings()) or base.pkt fails the consistency check. `log` gets one line per file written.
  Result ptBuildLibrary(const QString &sourceDir, const QString &outDir, const QString &baseSource, QStringList *log);
  ```
  CLI: `apppackettracer --pkt-library-build SOURCE_DIR OUT_DIR --base missing_devices.pkt` (exit 0, or 1 with the error on stderr; no window).

Base (§5): remove every `DEVICE` except the Power Distribution Device in the `HOMERACK` rack, all `LINK`s and scenario `PDU`s, device `NODE`s other than that PDD's, racks other than the `HOMERACK` one, tables and industrial control panels with their items, `GEOVIEW_GRAPHICSITEMS` connection items, `EXT_PORT_MGR` contexts, clusters other than the root, drawings (`LINES`, `RECTANGLES`, `ELLIPSES`, `POLYGONS` children); set every environment `TIME_IN_SECONDS` to 0 (keyframe values stay — they are Packet Tracer's defaults). Keep the location tree with its environments, `HOMERACK`, `SCRIPT_MODULE_MANAGER`, `IPC_MANAGER`, `USER_APP_MANAGER`, `FILTERS`, `SCRIPT_MODULE`, `MULTIUSER`, `VERSION`. No device is removed from a library file.

- [ ] **Step 1: Write the failing tests:**
  - `tst_pktlibrary::buildsFromSpacedFolders` (Review Focus 5): a `QTemporaryDir` subfolder `Lab Bibliothek ü/` with two encoded synthetic documents (one with the personal fields of Task 1, both with a rack, a PDD and one device), a `README.txt` and a `round3/` folder → `ptBuildLibrary(src, out, "a b.pkt", &log)` ok; `out` holds exactly the two `.pkt` names plus `base.pkt`; each decodes and passes `ptPrivacyProblems`; device counts of the copies unchanged.
  - `tst_pktlibrary::makesTheBase`: a synthetic document with two racks, three devices, a `LINK`, a `PDU`, a drawing and an `EXT_PORT_MGR` context → `ptMakeBaseDocument` leaves one `DEVICE` (`ENGINE/TYPE` "Power Distribution Device"), no `LINK`/`PDU`/drawing/context, one rack `NODE`, `ptConsistencyProblems` empty.
  - `tst_pktlibrary::shippedBaseIsBlank`: `resources/pt-library/base.pkt` (via `NETSIM_SOURCE_DIR`) decodes; one `DEVICE`, the PDD; `PHYSICALWORKSPACE` has exactly one `NODE` of `TYPE` 4; consistency and privacy problems empty; `importPacketTracerXml` succeeds with 0 devices; file size < 60 KB.
  - `tst_pktcheck::shippedFilesArePrivate`: every `*.pkt` in `resources/pt-library/` (at least 2, and `base.pkt` among them) and in `examples/` passes `ptPrivacyProblems(root, ptPrivateStrings())`.
- [ ] **Step 2: Run** `./bt.sh -R "pktlibrary|pktcheck"` — FAIL.
- [ ] **Step 3: Implement** `ptMakeBaseDocument`, `ptBuildLibrary` and the CLI option.
- [ ] **Step 4: Build the shipped library.**
  1. Stage exactly the five named sources (never the folder's other files): `mkdir -p build/pt-library-src && for f in "Network Devices" "End Devices" modules missing_devices 1841; do cp "$HOME/Desktop/NetSim Packet Tracer check/$f.pkt" build/pt-library-src/; done`.
  2. Write `build/private-strings.txt` (gitignored): the user's name, OneDrive tenant and school folder names exactly as they appear in the sources' recent-file paths (read them from `build/pt-rounds/templates/*.xml` `RECENT_FILES`), one per line. Do not echo them into commits, the plan or the chat.
  3. `bt.sh`: before ctest, `[ -f build/private-strings.txt ] && export NETSIM_PRIVATE_STRINGS="$PWD/build/private-strings.txt"`.
  4. `build/dev/apppackettracer.app/Contents/MacOS/apppackettracer --pkt-library-build build/pt-library-src resources/pt-library --base missing_devices.pkt` — exit 0, six files.
- [ ] **Step 5: Run** `./bt.sh` — all pass, including `shippedFilesArePrivate` with the deny-list.
- [ ] **Step 6: Document** in `tools/pt/README.md`: the library workflow (raw sources → stage → `--pkt-library-build` → commit `resources/pt-library/` → decode → regenerate the catalog, Task 11), the written exception to "Packet Tracer files are never committed" (only `--pkt-library-build` output in `resources/pt-library/`, and `examples/*.pkt` written by NetSim), and the deny-list file.
- [ ] **Step 7: Commit** code, `bt.sh`, README and `resources/pt-library/` (`git add` the paths by name) — `feat: Packet Tracer template library built from the user's own files, stripped and gated`.

### Task 4: `PtTemplateLibrary`

**Files:**
- Modify: `src/core/pktlibrary.h/.cpp`, `CMakeLists.txt` (bundle), `tests/CMakeLists.txt` (`NETSIM_PT_LIBRARY`)
- Test: `tests/tst_pktlibrary.cpp`

**Interfaces:**
- Produces:
  ```cpp
  enum class PtContainerKind { Rack, Office, Own };
  struct PtDeviceTemplate {
      const ptxml::Element *device = nullptr;    // its DEVICE
      const ptxml::Element *node = nullptr;      // its physical NODE (last uuid of WORKSPACE/PHYSICAL)
      const ptxml::Element *container = nullptr; // the NODE holding it
      PtContainerKind containerKind = PtContainerKind::Rack;
      QString file;                              // "Network Devices.pkt"
  };
  struct PtRackTemplate { const ptxml::Element *rack = nullptr, *pddDevice = nullptr, *pddNode = nullptr; };
  class PtTemplateLibrary {
  public:
      explicit PtTemplateLibrary(QStringList folders);   // reads nothing yet
      static QStringList defaultFolders();               // NETSIM_PT_LIBRARY (split on QDir::listSeparator()), else the platform location
      const QStringList &folders() const;
      bool loaded() const;                               // whether ensureLoaded() has run
      bool ensureLoaded();                               // once (std::call_once, thread-safe); true if ≥ 1 template file is usable
      QStringList takeProblems();                        // the "Template file <name> could not be read and was skipped." lines, each returned once
      std::optional<PtDeviceTemplate> deviceTemplate(const QString &ptType, const QString &model); // §2 pick; loads
      const ptxml::Element *moduleTemplate(const QString &moduleId);  // a MODULE element; loads
      std::optional<PtRackTemplate> rackTemplate();      // a second rack with its PDD (§4); loads
      int rackHeight(const QString &model);              // learnt X step; the most common step (4) if never seen
      int rackCapacity();                                // highest rack top seen (X + height)
      std::unique_ptr<PktDocument> baseDocument();       // base.pkt (deviceRef empty, majorVersion 9); null if missing or failing a gate
  };
  ```

Loading (§1.2): every `*.pkt` directly in each folder except `base.pkt`; decode, parse, require `VERSION` major ≥ 9 and no `ptPrivacyProblems(root, ptPrivateStrings())` — otherwise skip and record the problem line. Other files are ignored silently. Index devices by `ENGINE/TYPE` text + `model` attribute, modules by `MODULE/MODEL` (any device, powered or not). §2 pick: candidates match type and model; usable = `ENGINE/POWER` true, `CURRENT_COMMAND_SET` not `rom`, and for `Router`/`Switch`/`MultiLayerSwitch` a `RUNNINGCONFIG` with ≥ 1 line. Folder order comes first (§1.4: earlier folders win per model): only the first folder that holds a usable candidate is considered. Within it, prefer the fewest fitted modules that have ≥ 1 `PORT` and sit in a slot whose `TYPE` is not `eSfpModule` (`ptFittedModules` order); then the fewest fitted modules of any kind (so `Network Devices.pkt`'s bare PT8200 "Router0" beats the powered `modules.pkt` PT8200s that carry an SFP); then file name (case-insensitive), then document order. Container kind: `Rack` = container `NODE` `TYPE` 4; `Own` = a container holding only this device that is not part of the location tree (e.g. industrial control panel, `TYPE` 13); else `Office`. Rack heights: in every rack, sort device `NODE`s by `X`; a model's height is its most common step to the next device.

- [ ] **Step 1: Write the failing tests** (library from `NETSIM_SOURCE_DIR "/resources/pt-library"`):
  - `picksPacketTracersDevices` (`_data`): (MultiLayerSwitch, 3650-24PS) → `missing_devices.pkt` "Multilayer Switch0"; (MultiLayerSwitch, IE-9320) → `missing_devices.pkt` "Multilayer Switch1"; (Router, 1841/1941/2911/ISR4331) → `Network Devices.pkt` "Router14"/"Router4"/"Router6"/"Router1"; (Laptop, Laptop-PT) → `End Devices.pkt` "Laptop0"; (Router, PT8200) → `Network Devices.pkt` "Router0"; (MultiLayerSwitch, IE-9320-26S2C) → nullopt.
  - `knowsModulesHeightsAndContainers`: `moduleTemplate` non-null for WIC-2T, WIC-1T, HWIC-2T, HWIC-1GE-SFP, NIM-2T, PT-LAPTOP-NM-1W, PT-HOST-NM-1CGE; null for NM-4A/S, NM-2E2W, WIC-1ENET; `rackHeight("1941") == 7`, `("2911") == 7`, `("2960-24TT") == 4`, `("no-such") == 4`; `rackCapacity()` in [124, 140]; IE-3400 kind `Own`, PC-PT `Office`, 2911 `Rack`; `rackTemplate()` has all three elements.
  - `loadsLazily`: a new library has `loaded() == false`; after `deviceTemplate(...)` it is true.
  - `earlierFoldersWin`: folders {temp dir holding only a copy of `missing_devices.pkt`, shipped} → 1941 comes from `missing_devices.pkt` "Router0".
  - `ignoresOtherFilesAndSpaces` (Review Focus 5): folder `Vorlagen ü x/` with copies of `1841.pkt`, `base.pkt`, a `broken.pkt` (random bytes), a `leaky.pkt` (a decoded copy of `1841.pkt` with one `RECENT_FILES/FILE` `/Users/x/a.pkt`, re-encoded), `README.txt`, `.DS_Store` → `takeProblems() == {"Template file broken.pkt could not be read and was skipped.", "Template file leaky.pkt could not be read and was skipped."}`, a second call is empty; the 1841 template is found; `baseDocument()` non-null.
  - `missingFolder`: `PtTemplateLibrary({"/nonexistent"}).ensureLoaded() == false`, `baseDocument() == nullptr`; `defaultFolders()` with `NETSIM_PT_LIBRARY` set returns it.
  - `measuresLoadTime`: `qInfo()` the milliseconds of `ensureLoaded()` on the shipped library, and `QVERIFY` that `ensureLoaded()` returned true and `loaded()` is true.
- [ ] **Step 2: Run** `./bt.sh -R pktlibrary` — FAIL.
- [ ] **Step 3: Implement**; in `tests/CMakeLists.txt` add `set_tests_properties(${name} PROPERTIES ENVIRONMENT "NETSIM_PT_LIBRARY=${CMAKE_SOURCE_DIR}/resources/pt-library")` inside the loop; in `CMakeLists.txt` glob `resources/pt-library/*.pkt` into `apppackettracer`'s sources with `MACOSX_PACKAGE_LOCATION Resources/pt-library`, and on non-Apple platforms a post-build `copy_directory` to `$<TARGET_FILE_DIR:apppackettracer>/pt-library`.
- [ ] **Step 4: Run** `./bt.sh`; `ls build/dev/apppackettracer.app/Contents/Resources/pt-library/` lists the six files. Record the measured load time in the commit message (Task 19 uses it).
- [ ] **Step 5: Commit** `feat(core): template library with Packet Tracer's own device choice`.

### Task 5: STOP 1 — `base.pkt` alone (Packet Tracer check by the user)

**Files:**
- Modify: `tests/tst_pktexport.cpp` (gated `prepareStop1`)

- [ ] **Step 1: Write `prepareStop1`** (skips unless `PKT_ROUND4_OUT` is set): copies `resources/pt-library/base.pkt` to `$PKT_ROUND4_OUT/1-base/base.pkt` and writes `README.txt`:
  ```
  Stop 1 — NetSim's blank Packet Tracer file

  Open base.pkt in Packet Tracer 9.0.1.
  Check:
   1. It opens without any error or "repaired" message.
   2. Logical view: empty — no devices, no cables.
   3. Physical view: one rack in the wiring closet, holding only the power strip (Power Distribution Device).
  Pass = all three are true.
  Then File > Save As "base-pt.pkt" in this folder and tell Claude "stop 1 passed" (or what you saw).
  ```
- [ ] **Step 2: Run** `PKT_ROUND4_OUT="$HOME/Desktop/NetSim Packet Tracer check/round4" build/dev/tests/tst_pktexport prepareStop1`; check both files exist.
- [ ] **Step 3: Commit** `test: Packet Tracer stop 1 files`.
- [ ] **Step 4: STOP — Packet Tracer check by the user.** Report the folder and the README to the user. **Execution pauses here until the user reports back.**
- [ ] **Step 5: After the report:** `build/dev/apppackettracer.app/Contents/MacOS/apppackettracer --pkt-diff "$PKT_ROUND4_OUT/1-base/base.pkt" "$PKT_ROUND4_OUT/1-base/base-pt.pkt"`. Differences outside runtime fields (`*_MEM_ADDR`, `STARTTIME`, `MEM_ADDR`, `DEV_ADDR`, `COMMAND_LOGS`) and the `kFreshOptions` values become fix tasks in this slice (failing test first), then this stop is repeated. A wrong source file is fixed by the user re-capturing it, then Task 3 Step 4.

# Slice 2 — Clone and placement

### Task 6: `PtIds` and regenerated device fields

**Files:**
- Create: `src/core/pktclone.h`, `src/core/pktclone.cpp`
- Test: `tests/tst_pktclone.cpp`

**Interfaces:**
- Produces:
  ```cpp
  class PtIds {
  public:
      explicit PtIds(quint64 seed);
      static quint64 randomSeed();                 // QRandomGenerator::system()
      void reserve(const ptxml::Element &root);    // remembers every id, address, MAC, serial and uuid already in the document
      QString saveRefId();                         // "save-ref-id:" + random u64, decimal
      QString memoryAddress();                     // decimal, multiple of 8, in [30000000000, 34000000000)
      QString uuid();                              // "{8-4-4-4-12}", lower-case hex
      QString mac();                               // "00D0.58EC.D1A7": OUI from research §2's list, rest random
      QString macBlock();                          // "00D0.58EC.D1": 5 bytes; callers append "01", "02", …
      QString serial(const QString &templateSerial); // same 3-letter prefix, 4 digits, 4 of [0-9A-Z], trailing "-" if the template has one; "" stays ""
      QString hexGroups(int bytes, QChar separator, bool trailing); // PARTIAL_DUID "77-11-22-38-" shape
      static QString linkLocal(const QString &mac);  // "FE80::" + EUI-64, upper case, no leading zeros
      static QString ptpClockId(const QString &mac); // EUI-64 of the MAC's first 5 bytes + 00, no U/L flip: "0x00:E0:A3:FF:FE:37:EB:00"
  };
  // Gives a cloned DEVICE and its NODE new values for every field of design §3's table except
  // placement and name: SAVE_REF_ID, DEV_ADDR, MEM_ADDR, port MACs/BIA/link-locals, BUILD_IN_ADDR,
  // Bluetooth MACs, BEACON_UUID, PTP_CLOCK_ID, PARTIAL_DUID, IAID, SERIALNUMBER with its license udi
  // line, NODE UUID_STR and ORIGINAL_DEVICE_UUID. Every value is new in `ids`.
  void ptRegenerateDevice(ptxml::Element &device, ptxml::Element &node, PtIds &ids);
  ```

MAC rules (§3): each `MODULE` (built-in and each card) with ≥ 2 MAC-bearing non-serial ports is one block (`macBlock()` + `01`, `02`, … in port document order); one such port → `mac()`; serial ports (`eSerial`, `eSmartSerial`) take the first MAC of the device's built-in module (else the first non-serial port in document order); `BIA` = MAC; `IPV6_DEFAULT_LINK_LOCAL` and, where present, `IPV6_LINK_LOCAL` = `linkLocal(MAC)`. `PTP_CLOCK_ID` is rewritten only when it is non-empty and not the host value `0xff:FF:FF:FF:FE:FF:FF:F0`. Timestamps, `CUSTOM_VARS`, `LICENSE_MANAGER`, `FILE_MANAGER`, `SIG_IPSPROCESS` are copied unchanged (UNVERIFIED). Design §3's reset of a wireless host template's APIPA address and DHCPv6 counters needs no code here: the §2 pick gives every host model a wired template (End Devices "Laptop0" has PT-LAPTOP-NM-1CFE), and a host made wireless gets that state through Task 14's swap.

- [ ] **Step 1: Write the failing tests** (`tst_pktclone`):
  - `sameSeedSameValues`: two `PtIds(42)` give identical sequences of each generator; `PtIds(43)` differs.
  - `formats`: regexes `^save-ref-id:\d{1,20}$`, `^\{[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}\}$`, `^[0-9A-F]{4}\.[0-9A-F]{4}\.[0-9A-F]{4}$`, `^[0-9A-F]{4}\.[0-9A-F]{4}\.[0-9A-F]{2}$`; `memoryAddress()` in range and `% 8 == 0`; `serial("FTX1524EKVV-")` matches `^FTX\d{4}[0-9A-Z]{4}-$`; `serial("CAT1010U6VK")` has no `-`.
  - `derivedValues`: `linkLocal("00D0.9779.0DA6") == "FE80::2D0:97FF:FE79:DA6"`; `ptpClockId("00E0.A337.EB01") == "0x00:E0:A3:FF:FE:37:EB:00"`.
  - `regeneratedDevicesShareNothing` (`_data` over 2911, 1941, 2960-24TT, PC-PT, Server-PT, Laptop-PT; templates from the shipped library): two clones regenerated with one `PtIds` share no `SAVE_REF_ID`, `DEV_ADDR`, `MEM_ADDR`, MAC, `BUILD_IN_ADDR`, serial, uuid, `PARTIAL_DUID` or `IAID` with each other or with the template; `BIA == MACADDRESS` on every port; link-locals equal `linkLocal(MAC)`; on the 2960 `PTP_CLOCK_ID == ptpClockId(first port MAC)`.
  - `licenseFollowsSerial` (`_data` 1941, 2901, 2911, 2811): the `license udi … sn <x>` line's `<x>` equals the new `SERIALNUMBER`.
  - `serialPortsTakeTheFirstEthernetMac`: the 1941 "Router0" of `resources/pt-library/missing_devices.pkt` (decoded directly; it has HWIC-2T fitted), cloned and regenerated: both serial MACs equal `GigabitEthernet0/0`'s MAC.
- [ ] **Step 2: Run** `./bt.sh -R pktclone` — FAIL.
- [ ] **Step 3: Implement** in `src/core/pktclone.cpp`.
- [ ] **Step 4: Run** `./bt.sh` — all pass.
- [ ] **Step 5: Commit** `feat(core): seeded ids and regenerated fields for cloned Packet Tracer devices`.

### Task 7: `PtTemplateCloner` and physical placement

**Files:**
- Modify: `src/core/pktclone.h/.cpp`
- Test: `tests/tst_pktclone.cpp`

**Interfaces:**
- Consumes: `PtTemplateLibrary::deviceTemplate/rackHeight/rackCapacity/rackTemplate` (Task 4), `ptRegenerateDevice` (Task 6), `ptConsistencyProblems`.
- Produces:
  ```cpp
  class PtTemplateCloner {
  public:
      PtTemplateCloner(PtTemplateLibrary &library, PtIds &ids);
      // Clones the library's template for (ptType, model) into the document under `root`: the DEVICE is
      // appended to NETWORK/DEVICES, its NODE placed as design §4 says, ids regenerated, and ENGINE/NAME
      // and the NODE name set to `name`. Returns the new DEVICE; null (document unchanged) without a template.
      ptxml::Element *addDevice(ptxml::Element &root, const QString &ptType, const QString &model, const QString &name);
  };
  ```

The cloner sets the name itself (design §3 lets `DeviceWriter` do it; the value is the same, and it keeps `DeviceWriter`'s rename map (pktexport.cpp:188–190, 1100–1105) from renaming the contexts of an existing device that shares the template's name — Review Focus 1; accepted at pre-flight). Placement (§4, research §3.3, §8): container kind follows the template. **Rack:** the last rack (document order) holding a rack-kind device, else the `HOMERACK` rack; `X` = highest `X` in it + `rackHeight` of the device at that `X`; if `X + rackHeight(model) > rackCapacity()`, clone `rackTemplate()`'s rack `NODE` (new uuid, empty children) after the full rack in the same parent, add a clone of its PDD (`DEVICE` + `NODE`, regenerated, named "Power Distribution Device<n>" with the first free n) at `X` 0, and place the device at `X` = PDD height. **Office:** the container of the document's existing desk-kind devices, else the office whose name path (from the `PHYSICALWORKSPACE` root) equals the template container's; `X` = 86·n at the first free n ≥ 1, `Y` = 215. **Own:** clone the template's container `NODE` with its items (new uuids; `ICP_ITEM` `PO_UUID`/`ID` follow) into the parent with the same name path, at (0, 0). `PHYSICAL` = container path + new uuid; `PARENT_PATH`, `CONTAINER_ID` from the container; `X_PN`/`Y_PN` per research §3.3; `COORD_SETTINGS` copied from a sibling device in the container (the template's when none); `DEVCLUSTERID` = the root cluster's id.

- [ ] **Step 1: Write the failing tests** (each on `library.baseDocument()->root`):
  - `clonesEveryModelConsistently`: for each `deviceModels()` entry with a `deviceTemplate`, clone into a fresh base as `"N " + id` → `ptConsistencyProblems` empty, one more device (plus a PDD only if a rack was added), `ENGINE/NAME == NODE NAME == "N " + id`.
  - `stacksRackDevices`: 2911, 1941, 2960-24TT in a row → `X` 4, 11, 18 in the `HOMERACK` rack (PDD at 0, height 4; 2911 height 7; 1941 height 7).
  - `fullRackStartsANewOne`: 2960-24TT clones until one lands in a second rack → two `TYPE` 4 nodes under the same parent, the new rack holds a new PDD at `X` 0 and the 2960 at `X` 4, consistency empty.
  - `hostsGoInTheOfficeRow`: PC-PT, Laptop-PT, PC-PT → `NODE` (X, Y) = (86, 215), (172, 215), (258, 215) in "Corporate Office"; after removing the second `NODE` and its `DEVICE`, the next PC gets 172.
  - `ownContainerDevices`: IE-3400 → in a new container `NODE` of the template container's `TYPE` at (0, 0) holding only it; consistency empty.
  - `coordSettingsComeFromASibling`: a second 2911's `COORD_SETTINGS` equals the first's.
- [ ] **Step 2: Run** `./bt.sh -R pktclone` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `./bt.sh` — all pass.
- [ ] **Step 5: Commit** `feat(core): clone Packet Tracer devices from the library and place them as Packet Tracer does`.

### Task 8: Saving new devices and networks built in NetSim

**Files:**
- Modify: `src/core/pktimport.h/.cpp`, `src/core/pktexport.h/.cpp`
- Test: `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: Tasks 2, 4, 6, 7.
- Produces:
  ```cpp
  // pktimport.h — imports one DEVICE element alone, as importPacketTracerXml would inside a version
  // `majorVersion` file; what NetSim owns of it, or nullopt when it would import as a placeholder.
  std::optional<OwnedState> snapshotPtDevice(ptxml::Element &device, int majorVersion = 9);
  // pktexport.h
  PktExport exportPacketTracer(const Topology &topology, const PktDocument &source, int annotationCount = 0,
                               PtTemplateLibrary *library = nullptr, PtIds *ids = nullptr); // ids null = random seed
  // A network without a source document: exported into library->baseDocument(); every device is new.
  PktExport exportPacketTracerFromScratch(const Topology &topology, int annotationCount,
                                          PtTemplateLibrary *library, PtIds *ids = nullptr);
  ```

Export steps (§9.1): (1) find the components to leave out and build their warnings; (2) delete devices removed in NetSim, as today; (3) structural pass — for each device without `deviceRef`: a placeholder is left out ("Cloud0 (Cloud-PT) and its cables …", model = its Packet Tracer model, else its type); otherwise `library->ensureLoaded()` once, then `PtTemplateCloner::addDevice(root, model.ptType, model.id, dev.name)`; null → left out ("… no Packet Tracer 9.0.1 template for this model yet."); else `ids.reserve` the document first, `snapshotPtDevice` the clone, register `deviceRef`/`snapshot` under the NetSim id; a new device whose modules differ from the clone's `ptFittedModules` is refused with phase 1's text "<name>: module changes cannot be saved to Packet Tracer files yet" (Task 15 replaces this); (4) value pass as today (`DeviceWriter`, `CableWriter`, `EXT_PORT_MGR` renames); cables touching a left-out device are skipped silently (counted in its warning; the `CableWriter::add` early return at `pktexport.cpp:1002` becomes this rule); (5) append `library->takeProblems()`; with a library whose `ensureLoaded()` was needed and failed, add the "templates are missing (looked in <folder>)" warning (`<folder>` = `QDir::toNativeSeparators(folders().join(", "))`); (6) consistency gate: problems of the result not in `ptConsistencyProblems(source root)` refuse the save with the §10 text and the first new problem. The phase-1 refusal "was added in NetSim" at `pktexport.cpp:1063` is gone. From scratch without `baseDocument()` fails with the base text and empty `xml`.

- [ ] **Step 1: Write the failing tests** (library = `PtTemplateLibrary({NETSIM_SOURCE_DIR "/resources/pt-library"})`, `PtIds ids(7)`):
  - `fromScratchSavesNewDevices`: a `Topology` with PC-PT "PC-A" (10.0.0.10/24, gateway 10.0.0.1) and 2911 "R1" (hostname R1, `GigabitEthernet0/0` 10.0.0.1/24, no shutdown) → ok; consistency empty; three `DEVICE`s (PDD + 2); re-import: two devices, "R1" model 2911 with that address and hostname, "PC-A" with its address and gateway, positions equal; R1's `RUNNINGCONFIG` holds `hostname R1` and, under `interface GigabitEthernet0/0`, ` ip address 10.0.0.1 255.255.255.0`.
  - `fixedSeedIsByteIdentical`: two from-scratch exports with `PtIds(7)` → identical `xml`.
  - `everyModelSurvivesAReimport`: for each model whose template's `ptFittedModules` equal its `defaultModules`, a one-device network "N1" → ok, re-import gives that model, name and the catalog's port names; other models are listed with `qInfo` (expected: 3650-24PS, IE-9320 until Task 12).
  - `newDeviceNamesSurvive` (Review Focus 4): two PCs named `Büro & Lager <1>` and a 2911 `ISP ROUTER` → consistency empty; `ENGINE/NAME` and `NODE` names are those strings; re-import names identical.
  - `leavesOutWhatHasNoTemplate` (`_data` 0, 1, 2 cables): an IE-9320-26S2C "Switch3" cabled to that many PCs → ok, the one warning per Global Constraints wording, the PCs saved, no `LINK`.
  - `leavesOutPlaceholdersFromScratch`: `addPlaceholder("Cloud", "Cloud-PT")` named "Cloud0" with a placeholder cable to a PC → the placeholder warning; no `LINK`.
  - `secondSaveIsIncremental` (Review Focus 2): export from scratch, then `exportPacketTracer(topology, *first.document, 0, &lib)` → `ptxml::diff` of the two `xml` is empty and the `DEVICE` count unchanged; with "Switch3" (IE-9320-26S2C) present, both exports carry its warning.
  - `missingLibrary`: `PtTemplateLibrary({"/nonexistent"})`: from scratch fails with exactly the base text; the phase-1 `Opened` fixture plus a new PC "PC9" → ok, warnings == {"PC9 (PC-PT) was left out of the saved file: NetSim has no Packet Tracer 9.0.1 template for this model yet.", "NetSim's device templates are missing (looked in /nonexistent); reinstalling NetSim restores them."}.
  - `unchangedSaveDoesNotLoadTheLibrary`: `Opened o`, a rename, export with `&lib` → ok and `!lib.loaded()`.
  - `refusesAnInconsistentResult`: a temporary library folder = `base.pkt` + a decoded copy of `End Devices.pkt` whose PC0 `DHCP_CLIENT` port reads `Bogus0` (re-encoded) → from scratch with PC-PT "PC-A" fails with "NetSim could not build a valid Packet Tracer file (PC-A's DHCP settings name a port it does not have). Nothing was saved. Please report this." and empty `xml`; `existingProblemsDoNotBlock`: a fixture with a duplicate `DEV_ADDR` saves unedited.
  - Replace `refusesDevicesAddedInNetSim`; keep `refusesModuleChanges` for the imported router only.
- [ ] **Step 2: Run** `./bt.sh -R pktexport` — FAIL.
- [ ] **Step 3: Implement** `snapshotPtDevice` (a small public entry around `Importer::importDevice` on a scratch `Topology`) and the export changes.
- [ ] **Step 4: Run** `./bt.sh` — all pass, phase-1 suites unchanged.
- [ ] **Step 5: Commit** `feat(core): save devices added in NetSim and networks built in NetSim as .pkt`.

### Task 9: STOP 2 — one cloned PC-PT and one 2911 (Packet Tracer check by the user)

**Files:**
- Modify: `tests/tst_pktexport.cpp` (gated `prepareStop2`)

- [ ] **Step 1: Write `prepareStop2`** (skips without `PKT_ROUND4_OUT`; it runs outside ctest, so it builds its library as `PtTemplateLibrary({NETSIM_SOURCE_DIR "/resources/pt-library"})`, never from `defaultFolders()`): from scratch with `PtIds(2)`: 2911 named "R1" with hostname "R1", PC-PT named "PC-A"; asserts consistency; writes `$PKT_ROUND4_OUT/2-clone/pc-and-2911.pkt` and `README.txt`:
  ```
  Stop 2 — two devices made by NetSim

  Open pc-and-2911.pkt in Packet Tracer 9.0.1.
  Check:
   1. It opens without any error or "repaired" message.
   2. Logical view: a router "R1" and a PC "PC-A", both switched on.
   3. R1 > CLI: the prompt is R1>, and "enable" then "show running-config" shows "hostname R1".
   4. Physical view: R1 sits in the rack under the power strip; PC-A stands in the office in the first desk spot.
  Pass = all four are true.
  Then File > Save As "pc-and-2911-pt.pkt" in this folder and tell Claude "stop 2 passed" (or what you saw).
  ```
- [ ] **Step 2: Run** `PKT_ROUND4_OUT="$HOME/Desktop/NetSim Packet Tracer check/round4" build/dev/tests/tst_pktexport prepareStop2`; both files exist.
- [ ] **Step 3: Commit** `test: Packet Tracer stop 2 files`.
- [ ] **Step 4: STOP — Packet Tracer check by the user. Execution pauses here until the user reports back.**
- [ ] **Step 5: After the report:** `--pkt-diff` NetSim's file against `pc-and-2911-pt.pkt`; handle differences as in Task 5 Step 5.

# Slice 3 — Cables, new devices in opened files, catalog

### Task 10: New devices and cables in opened files

**Files:**
- Modify: `src/core/pktexport.cpp`
- Test: `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: Task 8.

The opened documents in these tests are realistic: a from-scratch export (Task 8) re-imported with `importPacketTracerXml`, so they have Packet Tracer's location tree.

- [ ] **Step 1: Write the failing tests:**
  - `addingADeviceChangesOnlyItsElements`: opened = R1 (2911) + PC-A cabled; add 2960-24TT "S1" and a cable R1 `GigabitEthernet0/1` – S1 `GigabitEthernet0/1` → `ptxml::diff(original, saved)` has exactly three lines, all additions: the `DEVICE`, its `NODE`, the `LINK`.
  - `cablesBetweenNewDevices`: from scratch PC-A – S1 – R1 cabled → two `LINK`s whose `FROM`/`TO` are the new `SAVE_REF_ID`s and `*_DEVICE_MEM_ADDR` the ends' `DEV_ADDR`; consistency empty; re-import gives the same two cables with the same ports and cable types.
  - `newDeviceLeavesOtherContextsAlone` (Review Focus 1): the opened document gets a device renamed "Router6" plus an `EXT_PORT_MGR` context with `DEV_NAME` "Router6" (edited into the XML before import); add a 2911 "R9" → the context still reads "Router6".
  - `deletingASavedNewDeviceLeavesNoTrace` (Review Focus 3): from scratch with S1 cabled to two PCs, re-open from `out.document`, remove S1, export → no `LINK`, `NODE` or `PDU` mentions its `SAVE_REF_ID` or uuid, one `DEVICE` fewer, consistency empty.
  - No new test for an unedited save without a library: the existing `noEditSaveIsIdentical`, `idempotentOnSamples` and `roundTripOnSamples` already call `exportPacketTracer` with the default `library = nullptr` and must stay green unchanged.
  - `realFileTakesNewDevices` (skips without `PKT_SAMPLE`): open the file, add a 2960-24TT and two PCs cabled to it → ok, no new consistency problems, the re-import has them.
- [ ] **Step 2: Run** `./bt.sh -R pktexport` — FAIL where behaviour is missing.
- [ ] **Step 3: Implement** what fails (cable writing for new ends, deletion of saved new devices).
- [ ] **Step 4: Run** `./bt.sh`, `PKT_SAMPLES_DIR=build/pt-rounds/samples ./bt.sh -R pktexport` and, for each of the user's three files, `PKT_SAMPLE=<file> ./bt.sh -R pktexport` — all pass.
- [ ] **Step 5: Commit** `feat(core): new devices and their cables in opened Packet Tracer files`.

### Task 11: Catalog generator reads the library

**Files:**
- Modify: `tools/pt/extract_catalog.py`, `src/core/ptcatalog.h`, `src/core/ptcatalog_generated.cpp` (regenerated), `tools/pt/README.md`
- Test: `tests/tst_ptcatalog.cpp`

**Interfaces:**
- Produces: `PtModelLayout::inLibrary` and `PtModuleLayout::inLibrary` (`bool`, last aggregate member, default `false`). CLI: `python3 tools/pt/extract_catalog.py --library DECODED_LIBRARY_DIR [SAMPLES_DIR] > src/core/ptcatalog_generated.cpp`.

Merge (§8): fact by fact per (model, slot, module); every fact the library shows (naming rule, built-in names, slot layout, a module's port names, verified fits, default modules) comes from the library; sample-only facts are kept. Defaults of a model with a usable library template = that template's fitted modules, picked by the same §2 rule as `PtTemplateLibrary` (written the same way: usable, fewest fitted modules with ports outside `eSfpModule` slots, then fewest fitted modules of any kind, file name case-insensitive, document order). `inLibrary`: a model has a usable template; a module appears in any library device. The header comment still promises layout facts only. No id is filtered by name.

- [ ] **Step 1: Write the failing tests:**
  - `libraryFactsWin`: `findPtModel("2950T-24")->builtIn` ends with `GigabitEthernet0/1`, `GigabitEthernet0/2`; 3650-24PS `defaultModules == {"", "", "", "", "AC-POWER-SUPPLY", "POWER-COVER-PLATE"}`; IE-9320 `defaultModules[0] == "9320-AC-POWER-SUPPLY"` and every other entry ""; IE-9320 `verifiedModules` contains GLC-TE; HWIC-1GE-SFP ports `{{"GigabitEthernet%1/0", "eFiberGigabitEthernet"}}`, NIM-2T ports `Serial%1/0`, `Serial%1/1` (`eSmartSerial`), both `portsKnown`; 1941 and 2911 verify HWIC-2T and HWIC-1GE-SFP; ISR4331 and PT8200 verify NIM-2T; 1841 verifies WIC-2T and WIC-1T; PT8200 `defaultModules` are all "" (its template is `Network Devices.pkt` "Router0", not a `modules.pkt` PT8200 with an SFP).
  - `libraryFlags`: `inLibrary` true for models 2911, 3650-24PS, IE-9320, IE-3400 and modules WIC-2T, WIC-1T, HWIC-2T, AC-POWER-SUPPLY; false for model IE-9320-26S2C and modules NM-4A/S, NM-2E2W, WIC-1ENET.
- [ ] **Step 2: Run** `./bt.sh -R ptcatalog` — FAIL.
- [ ] **Step 3: Implement**, then decode and regenerate (`APP=build/dev/apppackettracer.app/Contents/MacOS/apppackettracer`): `mkdir -p build/pt-rounds/library-xml && for f in resources/pt-library/*.pkt; do "$APP" --pkt-decode "$f" "build/pt-rounds/library-xml/$(basename "$f" .pkt).xml"; done` and `python3 tools/pt/extract_catalog.py --library build/pt-rounds/library-xml build/pt-rounds/samples > src/core/ptcatalog_generated.cpp`; running it twice gives no diff. Update `tools/pt/README.md`'s commands.
- [ ] **Step 4: Run** `./bt.sh` and `PKT_SAMPLES_DIR=build/pt-rounds/samples ./bt.sh -R ptcatalog` — pass (`tst_catalog` failures caused by the new defaults are fixed in Task 12; note them).
- [ ] **Step 5: Commit** `feat(tools): catalog generated from the template library, library facts first`.

### Task 12: Catalog follows the library

**Files:**
- Modify: `src/core/catalog.h/.cpp`
- Test: `tests/tst_catalog.cpp`, `tests/tst_pktlibrary.cpp`, `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: `inLibrary` (Task 11).
- Produces: `bool DeviceModel::inPtLibrary`, `bool ModuleSpec::inPtLibrary`; `std::vector<const ModuleSpec *> offeredModulesFor(const DeviceModel &model, int slotIndex);` = `modulesFor` restricted to `inPtLibrary` (`modulesFor` keeps its meaning, still empty for SFP slots). `moduleFits` must keep imports fitting what they fit (§8: imported IE-9320s with GLC-TEs behave as in phase 1): today it accepts an SFP-slot module only as the slot's default (catalog.cpp:400–408), and Task 11 removes GLC-TE from the IE-9320 defaults, so `moduleFits` additionally accepts a module the model's `verifiedModules` list whose `slotTypes` contain the slot's `TYPE` (SFP slots included) — decided by the generated data, no id named.

Hand tables shrink to what the library cannot show: drop each `kVouched` pair the regenerated `verifiedModules` covers, drop `handSuppliedModules` entries that now have layouts (and the function if it ends up empty), keep `kPortNames` (`Wireless%1`, confirmed by host DHCP entries the generator does not read). Port-less default modules (AC-POWER-SUPPLY, POWER-COVER-PLATE, 9320-AC-POWER-SUPPLY) are fitted but never offered.

- [ ] **Step 1: Write the failing tests:**
  - `tst_pktlibrary::defaultsMatchTheTemplates` (§2 guard, §13): for every `deviceModels()` entry, `inPtLibrary == deviceTemplate(ptType, id).has_value()`, and when true its `ptFittedModules` equal `defaultModules` (case-insensitive); for every `moduleSpecs()` entry, `inPtLibrary == (moduleTemplate(id) != nullptr)`.
  - `tst_catalog::followsTheLibrary`: a new 3650-24PS has `moduleInSlot(4) == "AC-POWER-SUPPLY"`, `moduleInSlot(5) == "POWER-COVER-PLATE"`; a new IE-9320 has no GLC-TE; `moduleFits(IE-9320, 4, GLC-TE)` true while `modulesFor(IE-9320, 4)` is empty; an IE-9320 with GLC-TEs in slots 4, 6 and 7 imported with `importPacketTracerXml` has `moduleInSlot(4) == "GLC-TE"` and no `unsimulatedModule(4)` (phase-1 behaviour); 2950T-24 ports end with `GigabitEthernet0/1`, `GigabitEthernet0/2`; `offeredModulesFor(1841, 0) == {HWIC-2T, WIC-1T, WIC-2T}`; `offeredModulesFor(2811, 4)` empty while `modulesFor(2811, 4) == {NM-2E2W, NM-4A/S}`; `findModel("IE-9320-26S2C")->inPtLibrary == false`.
  - Update `models`/`moduleOffers` expectations that the new layouts change (no `HWIC-1GE-SFP`/`NIM-2T` exception any more); in `tst_pktexport::everyModelSurvivesAReimport` drop the skip list (every `inPtLibrary` model passes).
- [ ] **Step 2: Run** `./bt.sh` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `./bt.sh` and `PKT_SAMPLES_DIR=build/pt-rounds/samples ./bt.sh -R "ptcatalog|pkt"` — all pass.
- [ ] **Step 5: Commit** `feat(core): catalog defaults and offers follow the template library`.

### Task 13: STOP 3 — cables and devices added to an opened lab (Packet Tracer check by the user)

**Files:**
- Modify: `tests/tst_pktexport.cpp` (gated `prepareStop3`)

- [ ] **Step 1: Write `prepareStop3`** (skips without `PKT_ROUND4_OUT` and `PKT_AB11`; it runs outside ctest, so it builds its library as `PtTemplateLibrary({NETSIM_SOURCE_DIR "/resources/pt-library"})`, never from `defaultFolders()`), `PtIds(3)`:
  - `3-cables/lab-2911-2960-pc.pkt` from scratch: 2911 "R1" (`GigabitEthernet0/0` 192.168.1.1/24, no shutdown), 2960-24TT "S1", PC-PT "PC0" (192.168.1.10/24, gateway 192.168.1.1); straight-through cables R1 `GigabitEthernet0/0` – S1 `GigabitEthernet0/1`, S1 `FastEthernet0/1` – PC0 `FastEthernet0`.
  - `3-cables/ab11-plus.pkt`: AB11 opened, plus 2960-24TT "S-New" and PC-PTs "PC-New1" (10.99.0.1/24) and "PC-New2" (10.99.0.2/24) cabled to S-New `FastEthernet0/1`, `0/2`.
  - Both consistent; `README.txt`:
  ```
  Stop 3 — cables, and devices added to your lab

  1. Open lab-2911-2960-pc.pkt. Check: opens without error or "repaired" message; R1, S1 and PC0 are on;
     after a few seconds all cable dots are green; PC0 > Desktop > Command Prompt: "ping 192.168.1.1" gets replies.
  2. Open ab11-plus.pkt. Check: opens without error or "repaired" message; your original devices and cables
     look as before; S-New, PC-New1 and PC-New2 are there and cabled; PC-New1: "ping 10.99.0.2" gets replies.
  Pass = everything above is true.
  Then Save As "lab-2911-2960-pc-pt.pkt" and "ab11-plus-pt.pkt" in this folder and tell Claude "stop 3 passed" (or what you saw).
  ```
- [ ] **Step 2: Run** with `PKT_ROUND4_OUT` and `PKT_AB11` set (AB11 path from the handover); the three files exist.
- [ ] **Step 3: Commit** `test: Packet Tracer stop 3 files`.
- [ ] **Step 4: STOP — Packet Tracer check by the user. Execution pauses here until the user reports back.**
- [ ] **Step 5: After the report:** `--pkt-diff` each file against its `-pt.pkt`; handle differences as in Task 5 Step 5.

# Slice 4 — Module changes

### Task 14: `PtModuleSwapper`

**Files:**
- Modify: `src/core/pktclone.h/.cpp`, `src/core/pktexport.h/.cpp` (two helpers)
- Test: `tests/tst_pktclone.cpp`, `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: `PtTemplateLibrary::moduleTemplate/deviceTemplate`, `PtIds`, `ptPortNames`, `ptFittedModules`.
- Produces:
  ```cpp
  // pktclone.h
  class PtModuleSwapper {
  public:
      // `library` may be null: emptying a slot (moduleId "") needs no template and never loads the library (§8a).
      PtModuleSwapper(PtTemplateLibrary *library, PtIds &ids);
      // Puts moduleId ("" = empty) into removable slot slotIndex (ptFittedModules order) of `device` in the
      // document under `root`, as design §6 says. False, with nothing changed, when the library (or a copy) is missing.
      bool swap(ptxml::Element &root, ptxml::Element &device, int slotIndex, const QString &moduleId);
  };
  // pktexport.h
  // Inserts interface blocks the file does not have where Packet Tracer puts them; portOrder = every
  // physical port of the device in layout (document) order.
  void insertInterfaceBlocks(ptxml::Element &runningConfig, const std::vector<ConfigBlock> &blocks, const QStringList &portOrder);
  // Removes `interface P` and `interface P.<n>` blocks (with their "!") for each port P.
  void removeInterfaceBlocks(ptxml::Element &runningConfig, const QStringList &ports);
  ```

Swap (§6): remove the old `MODULE` (its ports' blocks and sub-interface blocks leave `RUNNINGCONFIG`; any `LINK` naming one of its ports goes); insert a clone of the library module into the `SLOT` after its `TYPE`, nested `SLOT`s emptied; MACs by Task 6's rules; fresh-card state — `IP`, `SUBNET`, `UP_METHOD` empty, `POWER` = the `POWER` of the model's first built-in port in its library template — "built-in port" = the port named by the catalog's first `builtIn` entry, which for PT8200 and ISR4331 sits in the non-removable `*-BUILTIN` module (no template: false for `ENGINE/TYPE` Router, else true, with a `// UNVERIFIED (design §6)` comment; this gives false on 1841/1941/2911/ISR4331, true on PT8200 and switch modules without naming models), serial ports `CLOCKRATEFLAG` true; for IOS devices one block per new port: ` no ip address`, ` clock rate 2000000` (serial only), ` shutdown` (only when `POWER` is false) — UNVERIFIED for cards that come up powered (the library's only PT8200 with NIM-2T is powered off with an empty running config; stop 4 checks a PT8200 with NIM-2T); hosts: names in `DHCP_CLIENT/PORT_DATA_MAP/PORT_DATA_ENTRY/PORT`, `DHCPV6_MAIN/ENABLED_PORTS/PORT/PORT_NAME` and (Server-PT) `DHCP_SERVERS/…/ASSOCIATED_PORT/NAME`, `NDV6/…/PORT_NAME` follow the card; the rest of the host state stays the wired template's. Port-less modules are never swapped by NetSim.

- [ ] **Step 1: Write the failing tests** (devices cloned into the base with `PtTemplateCloner`, `PtIds(5)`):
  - `fitsCardsWithPacketTracerNames` (`_data`): 1941 slot 0 HWIC-1GE-SFP → `GigabitEthernet0/0/0`, slot 1 HWIC-2T → `Serial0/1/0`, `Serial0/1/1`; 2911 slot 2 HWIC-1GE-SFP → `GigabitEthernet0/2/0`, slot 3 HWIC-2T → `Serial0/3/0`, `Serial0/3/1`; ISR4331 slot index 2 NIM-2T → `Serial0/1/0`, `Serial0/1/1`; 1841 slot 0 WIC-2T → `Serial0/0/0`, `Serial0/0/1`, slot 1 WIC-1T → `Serial0/1/0`. Each: names in `ptPortNames`; the block `interface Serial…` has exactly ` no ip address`, ` clock rate 2000000`, ` shutdown`; serial MAC = first built-in Ethernet MAC; `CLOCKRATEFLAG` true; `POWER` false; consistency empty.
  - `freshCardPowerFollowsTheModel`: PT8200 slot with NIM-2T → `POWER` true, no ` shutdown` line.
  - `removingACardRemovesItsTraces`: 2911 with HWIC-1GE-SFP in slot 2, an injected block `interface GigabitEthernet0/2/0.10` and a `LINK` on `GigabitEthernet0/2/0` → `swap(…, 2, "")` → the `SLOT` keeps its `TYPE` and has no `MODULE`; no block or `LINK` names `GigabitEthernet0/2/0`; the same with a swapper built on a null library gives the same document.
  - `hostCardSwapRenamesDhcpEntries`: Laptop-PT → PT-LAPTOP-NM-1W: DHCP and DHCPv6 entries name `Wireless0`, no `169.254.` in the device, new MAC, consistency empty; PC-PT → PT-HOST-NM-1CGE names `GigabitEthernet0`; Server-PT → PT-HOST-NM-1CGE renames its DHCP server and NDv6 entries.
  - `nestedSlotsStayEmpty`: the fitted HWIC-1GE-SFP's `eSfpModule` `SLOT` has no `MODULE`.
  - `noLibraryCopyChangesNothing`: `swap(…, "NM-4A/S")` is false and the document diff is empty.
  - `tst_pktexport::insertsBlocksInPortOrder`: on a 1941 config (blocks GigabitEthernet0/0, GigabitEthernet0/1, Vlan1), blocks for `GigabitEthernet0/0/0`, `Serial0/1/0`, `Serial0/1/1` land in that order after `interface GigabitEthernet0/1`'s block and before `interface Vlan1` — as Packet Tracer wrote them in `missing_devices.pkt` "Router0".
- [ ] **Step 2: Run** `./bt.sh -R "pktclone|pktexport"` — FAIL.
- [ ] **Step 3: Implement** (the two helpers reuse `ConfigEditor`).
- [ ] **Step 4: Run** `./bt.sh` — all pass.
- [ ] **Step 5: Commit** `feat(core): fit and remove Packet Tracer modules from the library`.

### Task 15: Module changes are saved

**Files:**
- Modify: `src/core/device.h/.cpp`, `src/core/pktdocument.cpp`, `src/core/pktexport.cpp`
- Test: `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: `PtModuleSwapper` (Task 14), `snapshotPtDevice` (Task 8).
- Produces: `QString Device::slotContent(int slotIndex) const` — `moduleInSlot` if non-empty, else `unsimulatedModule` ("HWIC-4ESW", "module" or ""). `ownedState(...).modules` holds `slotContent` per slot.

A slot changed when its `slotContent` differs (case-insensitive) from the snapshot's and from the file's `ptFittedModules` (`modulesChanged`'s rule, per slot). Before the first swap of a save, `ids.reserve` the document (once per save, as Task 8's structural pass does for new devices) so a fitted card's MACs are unique. A slot NetSim emptied is removed with `PtModuleSwapper(library, ids).swap(…, "")` even when `library` is null, and never calls `ensureLoaded()` (§8a: emptying needs no template); only fitting a module loads the library. For every changed slot of every device (imported or new, after cloning): `swap`; without a library copy, `swap(…, "")` and leave the module out (§10 text with the slot label; its cables are skipped like a left-out device's and counted). Then re-snapshot the device with `snapshotPtDevice` and let `DeviceWriter` write. After the save, a left-out slot's snapshot records what the file holds, so every later save warns again. All module refusals go; the skip at `pktexport.cpp:236` stays only for ports of left-out modules.

- [ ] **Step 1: Write the failing tests:**
  - `everyModuleFitSurvivesAReimport` (`_data`: every `inPtLibrary` model × every slot × every `offeredModulesFor` module): a one-device network with that fit (from scratch) → ok; re-import's interface names equal NetSim's; serial MACs equal the first built-in Ethernet MAC; for IOS models a block per card port; consistency empty.
  - `importedRouterTakesACard`: `Opened o` (1841 "Gateway"), `setModule(0, "WIC-1T")` → ok; re-import has `Serial0/0/0`; replaces `refusesModuleChanges`.
  - `removingAModuleRemovesItsBlocksAndCables`: an opened 2911 with a cabled HWIC-2T emptied → no `MODULE`, block or `LINK` for `Serial0/3/0`; exported once with `library = nullptr` and once with a library that ends with `!loaded()`, same `xml`.
  - `fittedCardsGetUniqueMacs`: two opened 2911s (from a from-scratch export) each fitted with HWIC-1GE-SFP in one save → the two cards' MACs differ from each other and from every MAC already in the document.
  - `hostCardFollows`: an opened Laptop-PT switched to PT-LAPTOP-NM-1W → DHCP entries name `Wireless0`.
  - `moduleWithoutTemplateIsLeftOut`: 2811 "Router2" with NM-4A/S in the slot labelled 1 and one serial cable on it → ok, the warning exactly as in Global Constraints, that slot empty in the file, no `LINK`; a second export warns again.
- [ ] **Step 2: Run** `./bt.sh -R pktexport` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `./bt.sh` and the `PKT_SAMPLES_DIR`/`PKT_SAMPLE` runs of Task 10 Step 4 — all pass.
- [ ] **Step 5: Commit** `feat(core): save module changes to Packet Tracer files`.

### Task 16: Unsimulated modules are removable and replaceable (§7)

**Files:**
- Modify: `src/core/topology.cpp`, `src/core/device.h/.cpp`, `src/app/deviceobject.h/.cpp`, `qml/ConfigTab.qml`
- Test: `tests/tst_bridge.cpp`, `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: `offeredModulesFor` (Task 12), `slotContent` (Task 15).
- Produces: `DeviceObject::moduleSlots()` entries `{slot, label, module, moduleLabel, options, required, unsimulated}`: options = `offeredModulesFor`; an unsimulated slot has `unsimulated: true`, `module` its id ("" if unknown) and `moduleLabel` "HWIC-4ESW (not simulated)" / "A module NetSim does not simulate"; a fitted module that is not offered is listed as an extra option with description "kept from the opened file"; a slot is omitted only when it is empty, not unsimulated and has no options.

`Topology::setModule` drops the lock: it returns early only when `moduleInSlot == moduleId` and the slot has no unsimulated content; otherwise it unplugs every cable on the slot's ports (Other ports included), removes the slot's `unsimulatedModules` entry and calls `setModuleUncabled`. `ConfigTab.qml`: the module box is always enabled; choices = Empty (unless required) + the current unsimulated module (`{id, label: moduleLabel, kept: true}`) + options; `onActivated` ignores a `kept` choice.

- [ ] **Step 1: Write the failing tests:**
  - `tst_bridge::unsimulatedModuleCanBeReplaced` (replaces `unsimulatedModuleOccupiesItsSlot`): slot 1 with HWIC-4ESW lists `unsimulated` true, `moduleLabel` "HWIC-4ESW (not simulated)", options {HWIC-1GE-SFP, HWIC-2T}; `setModule(1, "")` returns ""; `FastEthernet0/1/0` is gone and `unsimulatedModule(1)` is ""; `setModule(2, "HWIC-2T")` on the unknown-module slot returns "" and `Serial0/2/0` exists.
  - `tst_pktexport::emptyingAnUnsimulatedSlot` (replaces the lock part of `unsimulatedModulesAreNoChange`): the 1841 fixture with a cabled HWIC-4ESW, `setModule(1, "")` → exported with `library = nullptr`: ok, saved slot 1 has no `MODULE`, no `LINK` names `FastEthernet0/1/0`, one `LINK` fewer, no new consistency problems; exported with a library instead: same `xml` and `!lib.loaded()`; an unedited save is still identical.
  - `tst_pktexport::simulatedModuleWithKeptOtherPort`: WIC-2T in slot 0 plus `addOtherPort("Console0/0/9", "eSerial", 0)` → `setModule(0, "WIC-1T")` ok and saved.
- [ ] **Step 2: Run** `./bt.sh -R "bridge|pktexport"` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `./bt.sh`; UI check: open `~/Desktop/NetSim Packet Tracer check/round3/greifswald-netsim.pkt` (read-only) with `--input` that saves the shortcuts (Global Constraints), selects "Rügen-R1" (`eval app.setSelection([id],[])`), clicks the General sub-tab, screenshots `build/ui-checks/unsimulated-slot.png`, restores settings; the HWIC-4ESW slot shows "HWIC-4ESW (not simulated)" in an enabled box.
- [ ] **Step 5: Commit** `feat: modules NetSim does not simulate can be removed and replaced`.

### Task 17: Adding a component later needs no code change (§13)

**Files:**
- Test: `tests/tst_pktexport.cpp`

- [ ] **Step 1: Write the tests:**
  - `addingAModuleLaterNeedsNoCode`: copy the shipped library without `1841.pkt` to a temporary folder; from scratch, 1841 "R1" with WIC-2T in slot 0 (`PtIds(9)`) → ok, warnings == {"R1: the WIC-2T in slot 0/0 was left out of the saved file (the slot is empty there): NetSim has no Packet Tracer 9.0.1 copy of this module yet."}, slot 0 empty in the file; copy `1841.pkt` in, a new library, same network, `PtIds(9)` → no warnings, WIC-2T in slot 0, and every `ptxml::diff` line between the two outputs lies in that slot or in the `Serial0/0/*` blocks.
  - `addingAModelLaterNeedsNoCode`: the same without `missing_devices.pkt` and a 3650-24PS "MLS1" → "MLS1 (3650-24PS) was left out of the saved file: NetSim has no Packet Tracer 9.0.1 template for this model yet."; with it → saved.
- [ ] **Step 2: Run** `./bt.sh -R pktexport` — PASS (if not, fix the owning task's code).
- [ ] **Step 3: Check** `grep -rnE "IE-9320-26S2C|NM-4A/S|NM-2E2W|WIC-1ENET" src tools --exclude=ptcatalog_generated.cpp` — no output.
- [ ] **Step 4: Commit** `test: components join the library without code changes`.

### Task 18: STOP 4 — module fits by NetSim (Packet Tracer check by the user)

**Files:**
- Modify: `tests/tst_pktexport.cpp` (gated `prepareStop4`)

- [ ] **Step 1: Write `prepareStop4`** (skips without `PKT_ROUND4_OUT` and `PKT_GREIFSWALD`; it runs outside ctest, so it builds its library as `PtTemplateLibrary({NETSIM_SOURCE_DIR "/resources/pt-library"})`, never from `defaultFolders()`), `PtIds(4)`:
  - `4-modules/module-fits.pkt` from scratch: 1941 "R1941" (slot 0 HWIC-1GE-SFP, slot 1 HWIC-2T), 2911 "R2911" (slot 2 HWIC-1GE-SFP, slot 3 HWIC-2T), ISR4331 "R4331" (NIM-2T in slot index 2), PT8200 "R8200" (NIM-2T in slot index 2, label 0/1: `Serial0/1/0`, `Serial0/1/1`; the powered fresh card without ` shutdown` is UNVERIFIED and checked here), 1841 "R1841" (WIC-2T slot 0, WIC-1T slot 1), Laptop-PT "Laptop1" with PT-LAPTOP-NM-1W, PC-PT "PC1" with PT-HOST-NM-1CGE; a serial cable R1841 `Serial0/0/0` (DCE, clock rate 64000) – R1941 `Serial0/1/0`, 10.0.0.1/30 and 10.0.0.2/30, both no shutdown.
  - `4-modules/greifswald-one-esw-removed.pkt`: Greifswald opened, Router3's HWIC-4ESW slot emptied, saved.
  - `README.txt`:
  ```
  Stop 4 — modules fitted by NetSim

  1. Open module-fits.pkt. Check: opens without error or "repaired" message; every device is on.
     In each router's Physical tab the cards are in these slots: R1941 HWIC-1GE-SFP + HWIC-2T; R2911 cards in
     slots 2 and 3; R4331 NIM-2T; R8200 NIM-2T; R1841 WIC-2T + WIC-1T. Laptop1 has the wireless card, PC1 the gigabit card.
     "show ip interface brief" on each router lists the card ports (Serial0/1/0, GigabitEthernet0/0/0, ...).
     R8200: note whether Serial0/1/0 and Serial0/1/1 show "administratively down" or not (either is fine; tell Claude which).
     The serial cable R1841–R1941 turns green; R1841: "ping 10.0.0.2" gets replies.
  2. Open greifswald-one-esw-removed.pkt. Check: opens without error; Router3 (Rügen-R1) has an empty slot
     where the HWIC-4ESW was; the other routers keep theirs; nothing else changed.
  Pass = everything above is true and Packet Tracer repaired nothing (no card missing, no port renamed).
  Then Save As "module-fits-pt.pkt" and "greifswald-one-esw-removed-pt.pkt" here and tell Claude "stop 4 passed" (or what you saw).
  ```
- [ ] **Step 2: Run** with the variables set; files exist and are consistent.
- [ ] **Step 3: Commit** `test: Packet Tracer stop 4 files`.
- [ ] **Step 4: STOP — Packet Tracer check by the user. Execution pauses here until the user reports back.**
- [ ] **Step 5: After the report:** `--pkt-diff` each pair; handle differences as in Task 5 Step 5.

# Slice 5 — Format and UI

### Task 19: The controller saves and opens `.pkt` only

**Files:**
- Modify: `src/app/topologycontroller.h/.cpp`, `src/app/annotationobject.h/.cpp` (JSON helpers deleted), `src/core/pktexport.cpp` (box text), `examples/` (convert), `tests/tst_serializer.cpp`
- Test: `tests/tst_bridge.cpp`, `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: `exportPacketTracer`, `exportPacketTracerFromScratch`, `PtTemplateLibrary`.
- Produces: `TopologyController` holds `std::unique_ptr<sim::PtTemplateLibrary> m_library` (`defaultFolders()`, loaded lazily, kept for the session); `Q_PROPERTY(bool needsNewName READ needsNewName NOTIFY fileChanged)` — true after opening a pre-9 file until it is saved; `fileFormat` stays until Task 20 removes its uses in `Main.qml` (lines 365, 371, 396, 447), and now always returns "pkt" so `Main.qml`'s current save dialog picks the `.pkt` filter and Save keeps working between the two commits (`tst_bridge` asserts expecting "netsim" go with the JSON tests rewritten below); `save(url)` exports `m_source` incrementally, or from scratch when `m_source` is null, and refuses a name not ending in `.pkt` ("NetSim saves Packet Tracer files (.pkt)"); `load(url)` accepts `.pkt`/`.pka` only, anything else or an undecodable file fails with "This is not a Packet Tracer file." and leaves the open network unchanged.

Pre-9 (§9.3): import unchanged, `m_source` null, `needsNewName` true, the import notice (Global Constraints) first in `importWarnings`. The annotation warning in `exportPacketTracer` becomes the §9.4 text; boxes and notes stay on the canvas. If Task 4 measured more than 1000 ms, start `m_library->ensureLoaded()` on a `QThread::create` worker 2 s after construction (it is `std::call_once`-safe); otherwise nothing. JSON leaves the controller (no `serializer.h` include); the serializer stays in core for its tests. `AnnotationObject::toJson`, `isValid` and `fromJson` (annotationobject.h:42–45) lose their only caller and are deleted (no new JSON work, §9.2).

- [ ] **Step 1: Write the failing tests** (`tst_bridge`, files in a `QTemporaryDir`):
  - `untitledNetworkSavesAsPkt` (Review Focus 2): 2911 + PC cabled; `save(lab.pkt)` "" → decodes, `fileName() == "lab.pkt"`, not dirty; rename the PC, save → every `ptxml::diff` line to the first file mentions `NAME`; save again unedited → identical bytes after decoding.
  - `onlyPacketTracerFilesOpen`: `load(x.json)` holding valid JSON and `load(y.pkt)` holding random bytes both return "This is not a Packet Tracer file." and keep the open network.
  - `preNineFileSavesAsNewPkt`: the existing 7.x fixture with a placeholder → `importWarnings()[0]` is the notice with "7.x"'s first two parts; `needsNewName()` true; save to a new `.pkt` → `saveWarnings` contains the placeholder line; `needsNewName()` false; reopening shows the devices.
  - `annotationsWarnAndStay`: a box and a text note → `saveWarnings` contains "2 boxes and text notes are not saved in Packet Tracer files yet; they will be missing when the file is opened again."; both annotations still exist.
  - `missingBaseRefuses`: `NETSIM_PT_LIBRARY` set to an empty temporary folder before constructing the controller → saving an untitled network returns the base text and creates no file.
  - `examplesOpen`: `examples/three-routers.pkt` opens with three routers.
  - Rewrite the JSON-based bridge tests (`n.json`, `notes.netsim.json`, `odd.json`, `lab.netsim.json`, `old.netsim.json`, `placeholder.netsim.json`) to `.pkt` or drop the ones that only tested JSON/migration; update `tst_pktexport::warnsAboutAnnotations` to the new text.
- [ ] **Step 2: Run** `./bt.sh -R "bridge|pktexport"` — FAIL.
- [ ] **Step 3: Implement the save side first** (library, from-scratch and incremental save, box text), leaving JSON loading in place for one more step.
- [ ] **Step 4: Convert the example** while JSON still loads (`APP=build/dev/apppackettracer.app/Contents/MacOS/apppackettracer`): `"$APP" --screenshot build/ui-checks/convert.png --eval 'topology.load(Qt.resolvedUrl("file://'"$PWD"'/examples/three-routers.netsim.json")); topology.save(Qt.resolvedUrl("file://'"$PWD"'/examples/three-routers.pkt"))'`; check that the `.pkt` opens; `git rm examples/three-routers.netsim.json`; `tst_serializer`'s example test builds its network in code (or is removed if it only tested the file).
- [ ] **Step 5: Implement the rest** (`.pkt`-only `load`, pre-9 notice, `needsNewName`, JSON out of the controller); run `./bt.sh` — all pass.
- [ ] **Step 6: Commit** `examples/three-routers.pkt` with the code — `feat(app)!: Packet Tracer files are NetSim's only format`.

### Task 20: Dialogs, texts and README

**Files:**
- Modify: `qml/Main.qml`, `src/app/main.cpp`, `README.md`, `src/app/topologycontroller.h` (remove `fileFormat`), `tests/tst_bridge.cpp` (drop remaining `fileFormat()` asserts)

**Interfaces:**
- Consumes: `topology.needsNewName` (Task 19). Removes: `TopologyController::fileFormat` (Task 19 kept it only for `Main.qml`).

`Main.qml`: open dialog `nameFilters: ["Packet Tracer files (*.pkt *.pka)", "All files (*)"]`; save dialog `["Packet Tracer (*.pkt)"]`; `pickSaveFormat` removed; `doSave` appends `.pkt` to any name not ending in `.pkt`; `saveFile` opens the dialog when `currentFile` is empty or `topology.needsNewName`; `doOpen` sets `currentFile = topology.needsNewName ? "" : url`; the import dialog keeps "Save writes your changes back to the Packet Tracer file." (when `!topology.needsNewName`) / "Save stores this network as a new file." (otherwise) — replacing its `topology.fileFormat === "pkt"` condition — and drops the "older version of NetSim" text; no `topology.fileFormat` use remains, and the property is removed from `topologycontroller.h`; About: "A network simulator for learning: build a topology, configure it, and watch the packets.\n\nOpens and saves Cisco Packet Tracer files (.pkt)." `main.cpp`: positional argument "Packet Tracer file to open (*.pkt)". `README.md`: Files = open and save `.pkt` (`.pka` opens), what is left out with a warning, `examples/three-routers.pkt`; remove the phase-1 limits and `.netsim.json` lines.

- [ ] **Step 1: Write the check script** `build/ui-checks/format.sh` (not committed; saves and restores shortcuts per Global Constraints): `eval openDialog.nameFilters`, `eval saveDialog.nameFilters`, `eval aboutDialog.informativeText`, `eval (topology.newFile(), app.saveFile(), saveDialog.visible)` (one command: the script splits commands on ';', devtools.cpp:183) (expected: the two filter lists above, the About text, `true`).
- [ ] **Step 2: Run it** — prints the old values.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the script (expected values) and `./bt.sh`; `apppackettracer --help` shows the new positional text.
- [ ] **Step 5: Commit** `feat(ui): open and save dialogs for Packet Tracer files only`.

### Task 21: The UI offers only what the library holds

**Files:**
- Modify: `src/app/topologycontroller.cpp`, `src/app/uisettings.cpp`
- Test: `tests/tst_bridge.cpp`, `tests/tst_uisettings.cpp`

**Interfaces:**
- Consumes: `DeviceModel::inPtLibrary` (Task 12).

`categories()`, `catalog()` and `quickAddOptions()` list only `inPtLibrary` models; `addDevice` and `quickAdd` return -1 / an error for others; `UiSettings::load` drops stored entries whose model is not offered (as it drops unknown ids), and `assignShortcut` refuses them. Module lists already come from `offeredModulesFor` (Task 16). The shortcuts dialog and quick-add popup read `topology.categories`, so they follow.

- [ ] **Step 1: Write the failing tests:**
  - `tst_bridge::offersOnlyLibraryModels`: no category or `catalog` family lists IE-9320-26S2C; categories list 3650-24PS, IE-9320 and 2811; `addDevice("IE-9320-26S2C", 0, 0) == -1`; `quickAddOptions(pc, "auto")["models"]` has no IE-9320-26S2C.
  - `tst_uisettings::dropsModelsNotOffered`: stored `IE-9320-26S2C = R` is dropped; `assignShortcut("R", "IE-9320-26S2C")` returns a non-empty error.
- [ ] **Step 2: Run** `./bt.sh -R "bridge|uisettings"` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `./bt.sh`; UI check with shortcuts saved and restored: open the Layer 3 switches flyout and screenshot `build/ui-checks/offered.png` (3650-24PS and IE-9320 listed, IE-9320-26S2C absent).
- [ ] **Step 5: Commit** `feat(ui): offer only devices and modules NetSim can create in Packet Tracer files`.

### Task 22: STOP 5 — a NetSim-made lab and the open phase-1 checks (Packet Tracer check by the user)

**Files:**
- Modify: `tests/tst_pktexport.cpp` (gated `prepareStop5`)

- [ ] **Step 1: Write `prepareStop5`** (skips without `PKT_ROUND4_OUT`, `PKT_AB11`, `PKT_GREIFSWALD`; it runs outside ctest, so it builds its library as `PtTemplateLibrary({NETSIM_SOURCE_DIR "/resources/pt-library"})`, never from `defaultFolders()`), `PtIds(5)`:
  - `5-lab/netsim-lab.pkt` from scratch: every `inPtLibrary` model at least once, named after its model; at least 16 rack devices (so a second rack appears); a 3650-24PS; an IE-9320; an IE-3400; a Hub-PT with PT-REPEATER-NM-1CFE added in slot index 6; an AccessPoint-PT with SSID "NetSimLab" and WPA2 key "lab12345" and a Laptop-PT with PT-LAPTOP-NM-1W joined to it with the same settings; a 2911 – 2960-24TT – PC-PT chain addressed in 192.168.50.0/24. Asserts a second rack with its own PDD and consistency.
  - `5-lab/netsim-lab-wireless-changed.pkt`: `netsim-lab.pkt` re-opened in NetSim, SSID "NetSimLab2" and key "lab67890" on the access point and the laptop, saved (the phase-1 wireless write path).
  - `5-lab/greifswald-esw-kept.pkt` and `5-lab/ab11-dhcp-to-static.pkt`: the same edits `prepareRoundThree` makes, written here (reuse its code).
  - `README.txt`:
  ```
  Stop 5 — a lab built entirely in NetSim, plus three older checks

  1. netsim-lab.pkt: opens without error or "repaired" message; every device is on (the 3650 too); Physical
     view: two racks, each with its own power strip; the IE-3400 in its own cabinet; the hub shows 7 ports;
     Laptop1 connects to the access point (NetSimLab); the PC pings 192.168.50.1.
  2. netsim-lab-wireless-changed.pkt: the access point and laptop use "NetSimLab2" with key "lab67890"
     and the laptop connects.
  3. greifswald-esw-kept.pkt: the HWIC-4ESW cards are still in every router; the edits listed in round 3 are there.
  4. ab11-dhcp-to-static.pkt: PC1 shows Static, 172.16.0.130 / 255.255.255.224, gateway 172.16.0.129, and pings it.
  Pass = everything above is true and Packet Tracer repaired nothing.
  Then Save As each file with "-pt" added to its name, in this folder, and tell Claude "stop 5 passed" (or what you saw).
  ```
- [ ] **Step 2: Run** with the variables set; all files exist and are consistent.
- [ ] **Step 3: Commit** `test: Packet Tracer stop 5 files`.
- [ ] **Step 4: STOP — Packet Tracer check by the user. Execution pauses here until the user reports back.**
- [ ] **Step 5: After the report:** `--pkt-diff` each pair. Step 2 is done when all five stops passed: the files open without errors or repairs, NetSim's values survive Packet Tracer's re-save, and the differences are limited to runtime fields (`*_MEM_ADDR`, `STARTTIME`, `MEM_ADDR`, `DEV_ADDR`, `COMMAND_LOGS`) or ones recorded as acceptable.

---

## Self-review notes

- **Spec coverage:** §1.1–1.3 (Tasks 1, 3, 4), §1.4 folder order (Task 4), §2 (Tasks 4, 11, 12), §3 (Tasks 6, 7, 8), §4 (Task 7), §5 (Task 3), §6 (Task 14, 15), §7 (Task 16), §8 and §8a (Tasks 11, 12, 21; left-out rows 8, 15), §9.1 (Tasks 8, 10, 15), §9.2 (Tasks 19, 20), §9.3 (Tasks 8, 19), §9.4 (Task 19), §10 texts and the consistency check (Tasks 2, 8, 15, 19), §11 code shape (File Structure), §12 slices and stops (Tasks 5, 9, 13, 18, 22), §13 (Task 17 + the Global Constraints grep), Goals 1–6, non-goals untouched (no SFP changes, no power switch, no drawings).
- **Clarifications made here (plan's calls, each small):** the cloner writes the new device's name itself (Review Focus 1); fresh-card `POWER` comes from the model's library template instead of a model list (No hardcoded device data); ` shutdown` only on cards that come up off; `kFreshOptions` values and `LAST_LOGON_TIME` "0" are UNVERIFIED until stop 1; environment keyframe values stay in the base (only `TIME_IN_SECONDS` resets); singular and zero-cable warning forms; non-`.pkt` names in the controller are refused while the dialog appends `.pkt`; `addDevice` refuses models that are not offered; JSON stays in core only for tests; the example becomes `examples/three-routers.pkt`.
- **Interim behaviour:** between Task 8 and Task 15, a new device whose modules differ from its template is refused with phase 1's module text; between Task 8 and Task 12, `everyModelSurvivesAReimport` skips models whose defaults differ from their template (3650-24PS, IE-9320).
