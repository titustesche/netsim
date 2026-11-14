# Packet Tracer Export — Phase 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Open a Packet Tracer 9.x `.pkt` in NetSim, edit existing devices and cables, delete devices, and save back to the same `.pkt` so that Packet Tracer 9.0.1 opens it with every NetSim edit and every untouched part intact.

**Architecture:** The importer keeps the file's XML as a mutable tree (`PktDocument`) plus a snapshot of every NetSim-owned value as imported. On save, the writer recomputes the owned values from the topology, compares them item by item with the snapshot and patches only the differences into a copy of the tree, which is then encoded and written atomically. The device catalog is regenerated from Packet Tracer's own files so that NetSim's models, modules and port names are Packet Tracer's, one to one.

**Tech Stack:** C++17, Qt 6.11 (QtCore in `src/core`, Quick in the app), Qt Test, CMake/Ninja (`./bt.sh` builds and runs all tests), Python 3 for the catalog generator.

**Spec:** `docs/superpowers/specs/2026-11-14-pkt-export-design.md` (read it first; this plan cites its sections as §n).

## Global Constraints

- Target format: Packet Tracer **9.0.1** (`<VERSION>9.0.1.xxxx`, root `PACKETTRACER5`). Files whose `VERSION` major is below 9 are never written as `.pkt` (§6).
- Ownership rule (§2): the writer writes exactly what the importer reads, and only values that differ from the imported snapshot; operational state (DHCP leases, link state, tables) is never written.
- Nothing the user did not delete may be lost (anti-goal). When in doubt, leave XML untouched.
- One to one with Packet Tracer (§1): every catalog model and module carries a Packet Tracer id and Packet Tracer's port names. `Router-Generic`, `NIC-FE`, `NIC-WLAN`, `HWIC-1FE`, `NIM-1GE-SFP` disappear (migrated, Task 5). New networks default to `2911`.
- Import position scale stays `1.5` (`kPositionScale` in `pktimport.cpp`); written positions are `x / 1.5`, `y / 1.5`.
- Real files (the user's OneDrive files, Packet Tracer's bundled samples) are **never committed**. Tests reach them only through environment variables: `PKT_SAMPLE` (one file, exists today) and `PKT_SAMPLES_DIR` (a directory of decoded `*.xml`, new).
- `.netsim.json` becomes file version **3** (`kFileVersion = 3`); versions 1 and 2 still load (migrated).
- Phase 1 refuses, with a message naming the devices, to save as `.pkt`: devices placed in NetSim (no Packet Tracer counterpart in the document) and module changes on imported devices (§4). Annotations are dropped with a warning.
- Commit after every task; messages end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **A no-edit save of a real 9.x file must not change it semantically.** Any drift (positions reformatted, config lines regenerated, PORT fields rewritten) is the most likely bug. Pinned by the `PKT_SAMPLES_DIR` idempotence test in Task 15 and a fixture test in Task 10.
2. **Device names with spaces, umlauts, `&`, `<` or duplicates** ("ISP ROUTER", "Büro & Lager", two "PC") must survive import and save unchanged. Test added in Task 6.
3. **A DHCP computer that received a lease** saves without the leased address (configured vs operational). Test added in Task 10.
4. **Saving over the opened file when the write fails** (disk full, read-only file) leaves the original intact and reports the error. Test added in Task 14.
5. **Deleting a device that has cables NetSim does not show** (console cable, a cable to an IoT placeholder) leaves no `LINK` referring to it. Test added in Task 12.

---

## File Structure

| File | Responsibility |
|---|---|
| `src/core/ptxml.h/.cpp` (new) | Mutable XML tree: tolerant parse, Packet Tracer-style write, structural diff. Replaces the importer's private `Node`. |
| `tools/pt/extract_catalog.py` (new) | Reads a directory of decoded Packet Tracer XML, writes `src/core/ptcatalog_generated.cpp`: model and module layouts with Packet Tracer port names. |
| `src/core/ptcatalog_generated.cpp` (generated, committed) | Layout data only. |
| `src/core/ptcatalog.h` (new) | Layout types (`PtModelLayout`, `PtModuleLayout`) and accessors. |
| `src/core/catalog.h/.cpp` | Builds `DeviceModel`/`ModuleSpec` from the layouts plus a small hand table (descriptions, icons, hostname prefixes). |
| `src/core/placeholder.h/.cpp` (new) | `PlaceholderDevice`: Packet Tracer device NetSim does not simulate. |
| `src/core/runningconfig.h/.cpp` (new) | Generates the owned running-config lines of a router/switch (moved out of `IosSession::showRunningConfig`). |
| `src/core/pktdocument.h/.cpp` (new) | `PktDocument`: the kept XML tree, NetSim↔XML references, owned-value snapshot. |
| `src/core/pktports.h/.cpp` (new) | Maps a device's `MODULE` tree to Packet Tracer port names and back. |
| `src/core/pktimport.cpp` | Uses `ptxml`, `pktports`; fills `PktDocument`; creates placeholders; keeps unknown config. |
| `src/core/pktexport.h/.cpp` (new) | The writer: owned fields, config merge, cables, deletions, refusals. |
| `src/core/serializer.cpp` | File version 3: name + hostname, placeholders, placeholder cables, unknown config; v1/v2 migration. |
| `src/app/topologycontroller.cpp/.h`, `src/app/main.cpp`, `src/app/devtools.cpp`, `qml/Main.qml` | Save back to `.pkt`, Save As format choice, atomic writes, warnings; `--pkt-decode` / `--pkt-diff`. |
| `tests/tst_ptxml.cpp`, `tests/tst_ptcatalog.cpp`, `tests/tst_pktexport.cpp` (new); `tst_pkt`, `tst_serializer`, `tst_bridge`, `tst_ios`, `tst_vlan` updated | Tests. |

---

### Task 1: Mutable XML tree (`ptxml`)

**Files:**
- Create: `src/core/ptxml.h`, `src/core/ptxml.cpp`
- Modify: `src/core/pktimport.cpp` (delete `struct Node` and `parseXml`, use `ptxml::Element`)
- Test: `tests/tst_ptxml.cpp`

**Interfaces:**
- Produces (namespace `sim::ptxml`):
  - `struct Element { QString name; QList<QPair<QString, QString>> attributes; QString text; std::vector<std::unique_ptr<Element>> children; Element *parent = nullptr; }` with members
    `Element *child(QStringView name) const`, `std::vector<Element *> all(QStringView name) const`, `QString textOf(QStringView name) const` (trimmed), `Element *find(QStringView name) const` (depth first), `QString attribute(QStringView name) const`, `void setAttribute(const QString &name, const QString &value)`, `Element &append(const QString &name, const QString &text = {})`, `Element &insert(int index, std::unique_ptr<Element> child)`, `int indexOf(const Element *child) const`, `void remove(Element *child)`, `void setChildText(const QString &name, const QString &text)` (creates the child at the end if missing), `std::unique_ptr<Element> clone() const`, `QString path() const` (e.g. `PACKETTRACER5/NETWORK/DEVICES/DEVICE[3]/ENGINE/NAME`).
  - `std::unique_ptr<Element> parse(const QByteArray &xml, QString *error)` — returns the root element (not a synthetic wrapper).
  - `QByteArray write(const Element &root)` — Packet Tracer style.
  - `QStringList diff(const Element &a, const Element &b)` — one line per difference, `"<path>: <what>"`.

- [ ] **Step 1: Write the failing tests** in `tests/tst_ptxml.cpp` (link `simcore`, the default in `tests/CMakeLists.txt`):
  - `roundTripsPacketTracerFormat`: input `"<PACKETTRACER5>\n <VERSION>9.0.1.0858</VERSION>\n <PIXMAPBANK/>\n <NETWORK>\n  <TYPE customModel=\"\" model=\"PC-PT\">Pc</TYPE>\n  <NAME translate=\"true\">A &amp; B &lt;1&gt;</NAME>\n </NETWORK>\n</PACKETTRACER5>\n"`; `QCOMPARE(write(*parse(in)), in)` except that `&gt;` may be written as `>` (compare after replacing `&gt;` with `>` in both).
  - `keepsAttributeOrder`: `<T b="1" a="2"/>` writes back with `b` before `a`.
  - `toleratesControlCharacters`: `"<A><LINE>banner motd \x03 hi \x03</LINE></A>\n"` parses (no error) and writes back byte-identical.
  - `editsAndClones`: `setChildText("X","1")` on an element without `X` appends it; `clone()` is deep and independent; `remove` drops a child; `path()` of the second `DEVICE` reads `…/DEVICES/DEVICE[1]` (zero-based index among same-named siblings).
  - `diffReportsChanges`: diff of identical trees is empty; changed text gives exactly one line containing the path and `old` → `new`; a removed child gives one line containing `removed`.
- [ ] **Step 2: Run** `./bt.sh -R ptxml` — expected FAIL (does not compile).
- [ ] **Step 3: Implement.** Parse with `QXmlStreamReader` after replacing each byte in 0x01–0x08, 0x0B, 0x0C, 0x0E–0x1F by the private-use character U+E000+byte, and map them back in `text`/attribute values; ignore whitespace-only character data between elements; keep non-whitespace text as `text`. Write by hand (not `QXmlStreamWriter`): no XML declaration, one space of indent per depth, `<X/>` when an element has no text and no children, text and children never mixed, escape `&`→`&amp;`, `<`→`&lt;` in text and additionally `"`→`&quot;` in attributes, write control characters raw, end with `\n`.
- [ ] **Step 4: Switch `pktimport.cpp` to `ptxml`**: replace `Node`/`parseXml` uses one for one (`child`, `all`, `textOf`, `find` keep their meaning). Run `./bt.sh` — all suites pass, including `pkt`.
- [ ] **Step 5: Commit** `feat(core): mutable XML tree for Packet Tracer documents`.

### Task 2: Developer options `--pkt-decode` and `--pkt-diff`

**Files:**
- Modify: `src/app/main.cpp`, `src/app/devtools.h/.cpp`
- Test: `tests/tst_ptxml.cpp` (diff of two encoded files through a helper)

**Interfaces:**
- Consumes: `ptxml::parse/diff/write`, `decodePktFile`.
- Produces: `int runPktTool(const QStringList &args)` in `devtools.h` (returns process exit code); `QString diffPktFiles(const QByteArray &a, const QByteArray &b, QString *error)` in `src/core/ptxml.h` (decodes `.pkt` or accepts raw XML, returns the diff lines joined by `\n`).

- [ ] **Step 1: Test** `diffsEncodedFiles`: `diffPktFiles(encodePktFile(x), encodePktFile(x))` is empty; with one `NAME` changed it contains `ENGINE/NAME`.
- [ ] **Step 2: Run, expect FAIL.**
- [ ] **Step 3: Implement** `diffPktFiles`; in `main.cpp`, before creating the window: `apppackettracer --pkt-decode IN.pkt OUT.xml` writes the XML (exit 0, or 1 with the error on stderr); `apppackettracer --pkt-diff A B` prints the diff (exit 0 when equal, 1 when different). Both never open a window.
- [ ] **Step 4: Run** the test, then `build/dev/apppackettracer.app/Contents/MacOS/apppackettracer --pkt-diff "$PKT_SAMPLE" "$PKT_SAMPLE"` on any `.pkt` — prints nothing, exit 0.
- [ ] **Step 5: Commit** `feat(app): developer options to decode and diff Packet Tracer files`.

### Task 3: Catalog generator from Packet Tracer files

**Files:**
- Create: `tools/pt/extract_catalog.py`, `tools/pt/README.md`, `src/core/ptcatalog.h`, `src/core/ptcatalog_generated.cpp`
- Test: `tests/tst_ptcatalog.cpp`

**Interfaces:**
- Produces (`src/core/ptcatalog.h`, namespace `sim`):
  ```cpp
  struct PtPortLayout { QString name; QString ptType; };          // name may contain %1 (slot label) in modules
  struct PtSlotLayout { QString ptType; QString label; };          // label = "0/0", "1", "" for the only host slot
  struct PtModelLayout {
      QString id;            // ENGINE/TYPE@model, e.g. "1841"
      QString ptType;        // ENGINE/TYPE text, e.g. "Router"
      std::vector<PtPortLayout> builtIn;   // in document order of the MODULE tree
      std::vector<PtSlotLayout> slots;     // removable slots, document order
      std::vector<QString> defaultModules; // per slot, "" if empty by default
      bool namesComplete = false;          // every built-in and card port name is known
  };
  struct PtModuleLayout { QString id; QString ptType; std::vector<PtPortLayout> ports; std::vector<QString> slotTypes; };
  const std::vector<PtModelLayout> &ptModelLayouts();
  const std::vector<PtModuleLayout> &ptModuleLayouts();
  const PtModelLayout *findPtModel(const QString &id);
  const PtModuleLayout *findPtModule(const QString &id);
  ```
- Generator CLI: `python3 tools/pt/extract_catalog.py DECODED_XML_DIR > src/core/ptcatalog_generated.cpp`. Decoded XML comes from `--pkt-decode` (Task 2) over the user's files and `/Applications/Cisco Packet Tracer 9.0.1/Cisco Packet Tracer 9.0.1.app/Contents/saves/**/*.pk?` and `.../templates/*.ptd`.

Facts the generator must respect (verified in the samples): `PORT` elements have no name; card slots come before built-in ports in document order on routers (1841: `WIC-2T` ports, `WIC-1T` port, then `Fa0/0`, `Fa0/1`); switch built-ins start at `0/1`, router built-ins at `0/0`; empty slots count for numbering; slot types `eNonRemovableModule` and `eNonRemovableInterfaceCard` belong to the built-in layout; `eTrs35` slots carry no ports. Names come from `RUNNINGCONFIG` `interface` lines (IOS devices list every physical interface) and `LINK/CABLE/PORT` values; a module port's name pattern is learnt from occurrences across slots (replace the slot label by `%1`). Models whose names cannot all be determined are emitted with `namesComplete = false`.

- [ ] **Step 1: Tests** in `tests/tst_ptcatalog.cpp`:
  - `knowsTheUsersModels`: `findPtModel("1841")` exists, `ptType == "Router"`, `namesComplete`, built-ins `{"FastEthernet0/0","FastEthernet0/1"}` with `ptType "eCopperFastEthernet"`, two slots of type `eInterfaceCard` with labels `"0/0"`,`"0/1"`; `findPtModule("WIC-2T")->ports` names `{"Serial%1/0","Serial%1/1"}`; `findPtModel("2950-24")` has 24 built-ins `FastEthernet0/1…0/24`; `findPtModule("PT-HOST-NM-1CFE")` has port `FastEthernet%1` and `PC-PT` has a slot of type `ePtHostModule` with label `"0"` and default module `PT-HOST-NM-1CFE`.
  - `namesMatchSamples` (skipped unless `PKT_SAMPLES_DIR` is set): for every `DEVICE` of every 9.x XML file in the directory whose model has `namesComplete`, the names produced by walking its `MODULE` tree with the layouts (use Task 7's `ptPortNames` once it exists; until then a local helper in the test with the same rule) include every name used by its `interface` lines and cable ends.
- [ ] **Step 2: Run, expect FAIL.**
- [ ] **Step 3: Write the generator**, decode the files into a scratch directory (outside the repository), run it, commit the generated `.cpp` with a header comment naming the generator and that no Packet Tracer file is included. `tools/pt/README.md` documents the three commands.
- [ ] **Step 4: Run** `./bt.sh -R ptcatalog` and `PKT_SAMPLES_DIR=<scratch dir> ./bt.sh -R ptcatalog` — both PASS.
- [ ] **Step 5: Commit** `feat(core): Packet Tracer catalog layouts generated from Packet Tracer files`.

### Task 4: Catalog one to one with Packet Tracer

**Files:**
- Modify: `src/core/catalog.h/.cpp`, `src/core/device.cpp` (module port naming), `src/core/catalog` users that hard-code `NIC-FE`/`Router-Generic` (grep), `qml/DevicePalette.qml` if it lists model ids
- Test: `tests/tst_catalog.cpp`

**Interfaces:**
- Consumes: `ptModelLayouts()`, `ptModuleLayouts()`.
- Produces: `DeviceModel` gains `QString ptType;` and `std::vector<PtSlotLayout> slots;` (replacing `slotCount`/`firstSlot`/`slotType`; keep `int slotCount() const { return int(slots.size()); }`); `ModuleSpec` gains `QString ptType;` and `std::vector<QString> slotTypes;` (replacing `slotType`), port patterns use `%1` = slot **label**. `Device::setModuleUncabled(int slotIndex, …)` takes the slot **index** (0-based, document order). `modulesFor(model, slotIndex)` returns modules whose `slotTypes` contain that slot's type. `defaultModel(DeviceKind::Router)` returns `2911`.

Rules: a `DeviceModel` exists for every layout with `namesComplete` whose `ptType` is one of `Router`, `Switch`, `MultiLayerSwitch`, `Pc`, `Laptop`, `Server`, `Hub`, `AccessPoint` (families NetSim simulates; `Laptop`/`Server` map to `DeviceKind::Pc`). A hand table supplies `displayName`, `description`, `icon`, `hostnamePrefix` per family and overrides for the existing 15 entries' descriptions. The access point's `Wireless0/N` association ports stay NetSim-internal: they are added by the access point class, not the layout, and are flagged `Interface::internal = true` (new field; never written, hidden in inspector lists as today).

- [ ] **Step 1: Tests** (`tst_catalog`): `findModel("Router-Generic") == nullptr`; `findModule("NIC-FE") == nullptr`; `findModel("1841")->kind == DeviceKind::Router`; `defaultModel(DeviceKind::Router)->id == "2911"`; a new `PC-PT` has interface `FastEthernet0` from module `PT-HOST-NM-1CFE`; a new `Laptop-PT` gets `PT-LAPTOP-NM-1CFE`; fitting `WIC-2T` into slot index 1 of an 1841 creates `Serial0/1/0` and `Serial0/1/1`; every model id and module id in the catalog has a layout (`findPtModel`/`findPtModule` non-null).
- [ ] **Step 2: Run, expect FAIL.**
- [ ] **Step 3: Implement**, then fix callers until `./bt.sh` builds. Existing tests that name `Router-Generic`, `NIC-FE`, `HWIC-1FE`, `NIM-1GE-SFP` or `slotCount` change to the Packet Tracer names; where a test used `HWIC-1FE`, use the module the generator lists for that slot that has one copper port, else `HWIC-1GE-SFP`.
- [ ] **Step 4: Run** `./bt.sh` — all pass.
- [ ] **Step 5: Commit** `feat(core)!: device catalog maps one to one onto Packet Tracer`.

### Task 5: `.netsim.json` version 3 migration of models and modules

**Files:**
- Modify: `src/core/serializer.h` (`kFileVersion = 3`), `src/core/serializer.cpp`
- Test: `tests/tst_serializer.cpp`

**Interfaces:**
- Produces: `Result fromJson(const QJsonObject &json, Topology &target, QStringList *warnings = nullptr)` (new optional out-parameter; `TopologyController::load` shows the warnings like import warnings).

Migration table (applied when `version < 3`): model `Router-Generic` → `Router-PT`; its ports `GigabitEthernet0/0…0/3` map in order onto `Router-PT`'s copper Ethernet ports in layout order; modules `NIC-FE` → `PT-HOST-NM-1CFE` (`PT-LAPTOP-NM-1CFE` on `Laptop-PT`), `NIC-WLAN` → `PT-HOST-NM-1W` (`PT-LAPTOP-NM-1W` on `Laptop-PT`); `HWIC-1FE`, `NIM-1GE-SFP` → the replacement chosen in Task 4, or removed when none; slot numbers become slot indexes; interface names in `interfaces`, `links` and `routes` are renamed with the same map. A cable whose port no longer exists is dropped and reported as `"<device> <port>: cable removed, the port does not exist on <model>"`.

- [ ] **Step 1: Tests**: a version-2 JSON with a `Router-Generic` cabled on `GigabitEthernet0/3` and addressed on `GigabitEthernet0/1` loads as `Router-PT` with the address on the mapped port and the cable on the mapped port; a v2 PC with `NIC-WLAN` loads with `PT-HOST-NM-1W` and its SSID; a v2 `2911` with `HWIC-1FE` in slot 0 behaves per the Task 4 replacement and reports a warning if a cable was dropped; `toJson` writes `"version": 3`.
- [ ] **Step 2: Run, expect FAIL.**
- [ ] **Step 3: Implement** the migration as a pure function `QJsonObject migrateToV3(const QJsonObject &v2, QStringList *warnings)` applied before `build`.
- [ ] **Step 4: Run** `./bt.sh` — pass; `examples/three-routers.netsim.json` still loads (add a test that loads it) and is re-saved as v3 in the repository.
- [ ] **Step 5: Commit** `feat(core): file version 3 migrates NetSim-only models and modules`.

### Task 6: Display name and IOS hostname

**Files:**
- Modify: `src/core/device.h/.cpp` (`QString name;` display name, `QString hostname;` IOS hostname), `src/core/topology.cpp` (all messages use `name`), `src/core/serializer.cpp` (`"name"` and `"hostname"`; v1/v2: both from `hostname`), `src/core/pktimport.cpp` (drop `uniqueHostname` for the display name), `src/cli/iossession.cpp` (prompt, `hostname` command, running-config use `hostname`), `src/app/deviceobject.h/.cpp` (`name` property, `setName`), `src/app/topologycontroller.cpp`, `src/app/simulationcontroller.cpp`, `qml/DeviceItem.qml`, `qml/Inspector.qml`, `qml/Workspace.qml`
- Test: `tests/tst_ios.cpp`, `tests/tst_serializer.cpp`, `tests/tst_pkt.cpp`, `tests/tst_bridge.cpp`

**Interfaces:**
- Produces: `Device::name` (display; any non-empty text up to 64 characters, need not be unique), `Device::hostname` (IOS; validated as today by the console). New devices: `name` = `hostname` = `<prefix><n>` as today. `DeviceObject` property `name` replaces `hostname` in QML; `Q_INVOKABLE QString setName(const QString &)` rejects only empty/over-long text.

- [ ] **Step 1: Tests**: IOS `hostname R1` changes the prompt and `show running-config`, not `name`; `setName("ISP ROUTER")` keeps the prompt; serializer round-trips `name` "Büro & Lager" and `hostname` "R1"; a v2 file loads with `name == hostname`; **(Review Focus 2)** a Packet Tracer fixture with devices named `"ISP ROUTER"`, `"Büro & Lager"`, and two `"PC"` imports with exactly those names, and hostnames taken from their `hostname` lines (`"Router"`), PCs with `hostname` = name; event list rows and hints show `name`.
- [ ] **Step 2: Run, expect FAIL.**
- [ ] **Step 3: Implement**; hints and trace rows identify devices by `name`.
- [ ] **Step 4: Run** `./bt.sh` — pass; launch the app with the dev `--screenshot` option on a lab with a spaced name and check the label.
- [ ] **Step 5: Commit** `feat!: separate display name from IOS hostname`.

### Task 7: Packet Tracer port mapping

**Files:**
- Create: `src/core/pktports.h/.cpp`
- Test: `tests/tst_ptcatalog.cpp` (replace the local helper of Task 3 with this)

**Interfaces:**
- Consumes: `ptxml::Element`, `findPtModel/findPtModule`.
- Produces:
  ```cpp
  struct PtPortRef { ptxml::Element *port; QString name; QString ptType; int slotIndex; /* -1 built-in */ };
  // Walks ENGINE/MODULE in document order; names every PORT it can; unnamed ports get an empty name.
  std::vector<PtPortRef> ptPortNames(ptxml::Element &engine);
  // Slot index -> module id fitted in the file ("" = empty).
  std::vector<QString> ptFittedModules(const ptxml::Element &engine);
  ```
- [ ] **Step 1: Tests**: on an 1841 fixture tree (WIC-2T in slot 0, WIC-1T in slot 1) names are `Serial0/0/0, Serial0/0/1, Serial0/1/0, FastEthernet0/0, FastEthernet0/1` in that order and `ptFittedModules == {"WIC-2T","WIC-1T"}`; on a PC fixture the `ePtHostModule` port is `FastEthernet0`; `namesMatchSamples` now uses `ptPortNames`.
- [ ] **Step 2–4:** fail, implement, pass (`./bt.sh -R ptcatalog`, plus with `PKT_SAMPLES_DIR`).
- [ ] **Step 5: Commit** `feat(core): map Packet Tracer module trees to port names`.

### Task 8: Placeholder devices, placeholder cables, unknown configuration

**Files:**
- Create: `src/core/placeholder.h/.cpp`
- Modify: `src/core/catalog.h` (`DeviceKind::Placeholder`, `PortMedia::Other`), `src/core/device.h` (`CableType::Placeholder`; `Link::ptMedium`, `Link::ptCableType`; `Interface::ptType`, `Interface::internal`, `Interface::extraConfig` (QStringList); `Device::extraConfig` (QStringList)), `src/core/device.cpp` (`autoCable` never yields `Placeholder`; `compatible()` is true for it; frames never cross it), `src/core/topology.cpp` (`addPlaceholder(...)`, placeholder cables), `src/core/serializer.cpp` (v3 persists all of it), `src/core/runningconfig.*` not yet — IOS `show running-config` appends `extraConfig` lines (globals after owned globals, interface lines at the end of their block), `src/app/deviceobject.cpp`, `qml/DeviceIcon.qml` (generic icon), `qml/LinkItem.qml` (dashed grey line for placeholder cables), `qml/ConfigTab.qml` (placeholder: name and "Not simulated yet: <ptType> <model>" only)
- Test: `tests/tst_serializer.cpp`, `tests/tst_bridge.cpp`

**Interfaces:**
- Produces: `class PlaceholderDevice : public Device` with `QString ptType, ptModel;` `Interface &addPort(const QString &name, const QString &ptType)`; `receive()` drops with reason `"not simulated yet"`. `Topology::addPlaceholder(const QString &ptType, const QString &ptModel, int id = 0) -> PlaceholderDevice *`. `Topology::connectPlaceholder(Interface &a, Interface &b, const QString &ptMedium, const QString &ptCableType) -> Result` (any port media; both ports must be free).

- [ ] **Step 1: Tests**: a placeholder with ports `"Ethernet6"`, `"Console"` connects by placeholder cable to a router's new `Other`-media port `"Console"`; a ping across a placeholder cable fails with trace reason `"not simulated yet"` or no route (no frames crosses); a placeholder can be renamed, moved, deleted (its cables go too); serializer v3 round-trips placeholders (type, model, ports with `ptType`), placeholder cables (`ptMedium`, `ptCableType`) and `extraConfig` on devices and interfaces; IOS `show running-config` shows a router's `extraConfig` lines (`ip nat inside` under its interface).
- [ ] **Step 2–4:** fail, implement, pass.
- [ ] **Step 5: Commit** `feat: placeholder devices and cables for what NetSim does not simulate yet`.

### Task 9: Importer keeps the document

**Files:**
- Create: `src/core/pktdocument.h/.cpp`
- Modify: `src/core/pktimport.h/.cpp`
- Test: `tests/tst_pkt.cpp`

**Interfaces:**
- Consumes: Tasks 1, 4, 6, 7, 8.
- Produces:
  ```cpp
  struct PtLinkKey { QString fromRef, fromPort, toRef, toPort; bool operator==(const PtLinkKey &) const; };
  class PktDocument {
  public:
      std::unique_ptr<ptxml::Element> root;
      int majorVersion = 0;                         // from VERSION
      QHash<int, QString> deviceRef;                // NetSim device id -> SAVE_REF_ID
      QHash<int, PtLinkKey> linkKey;                // NetSim link id -> LINK identity
      QHash<int, OwnedState> snapshot;              // NetSim device id -> owned values as imported (Task 10)
      QHash<int, OwnedLink> linkSnapshot;           // NetSim link id -> owned cable values as imported
      ptxml::Element *device(const QString &ref) const;     // DEVICE element
      ptxml::Element *link(const PtLinkKey &key) const;     // LINK element
      std::unique_ptr<PktDocument> clone() const;
  };
  struct PktImport { Result result; QStringList warnings; QString packetTracerVersion; std::unique_ptr<PktDocument> document; };
  ```
  (`OwnedState`/`OwnedLink` are declared in `pktdocument.h` by this task as empty structs and filled in Task 10.)

Import changes: interfaces from `ptPortNames` + catalog model (`findModel(model)`) — if the model is unknown or `!namesComplete`, or its `ptType` is not a simulated family, the device becomes a placeholder with the named ports from the tree plus any extra port names its cables use; modules from `ptFittedModules`; `name` from `ENGINE/NAME` verbatim, `hostname` from the config's `hostname` line; configuration lines the importer does not apply go to `extraConfig` (device or interface, in order, including whole unknown interface blocks such as a router's `Vlan1`, stored on the device as `interface Vlan1` + its lines); every `LINK` whose ends map to NetSim ports becomes a cable (copper/fibre/serial as today, any other medium a placeholder cable); `Power Distribution Device` stays skipped without warning. Pre-9 files import as today but `document->majorVersion < 9`.

- [ ] **Step 1: Tests** (fixtures built with the existing helpers in `tst_pkt.cpp`, extended with a `MODULE` tree argument): an 1841 with `WIC-2T` imports as model `1841`, keeps `Serial0/0/0` with its address and its cable to a 2950; `ip nat inside` lands in that interface's `extraConfig`; a `Cloud-PT` imports as a placeholder with its cabled port `Ethernet6` and the cable is a placeholder cable of medium `eCopper`; a console `LINK` becomes a placeholder cable between `"RS 232"` and `"Console"`; `document->deviceRef` holds every NetSim device; a 7.x fixture has `majorVersion == 7`; the existing `unsupportedContentIsReported` expectations are updated (NAT/OSPF/ACL lines are no longer "ignored" but kept — the warning text becomes `"<name> uses <feature>, which NetSim keeps but does not simulate yet"`).
- [ ] **Step 2–4:** fail, implement, pass (`./bt.sh`).
- [ ] **Step 5: Commit** `feat(core): Packet Tracer import keeps the document and everything in it`.

### Task 10: Owned state and the writer for scalar fields

**Files:**
- Create: `src/core/runningconfig.h/.cpp` (moved from `IosSession::showRunningConfig`; `IosSession` calls it), `src/core/pktexport.h/.cpp`
- Modify: `src/core/pktdocument.h/.cpp`, `src/cli/iossession.cpp`
- Test: `tests/tst_pktexport.cpp` (new, links `simcli` like `vlan`)

**Interfaces:**
- Produces:
  ```cpp
  // runningconfig.h
  struct ConfigBlock { QString header; QStringList lines; };   // header "" = global lines
  std::vector<ConfigBlock> ownedRunningConfig(const Device &device); // owned lines only, IOS order
  QString runningConfigText(const Device &device);                  // owned + extraConfig, as `show running-config` prints
  // pktdocument.h
  struct OwnedPort { QString name; QString ip, subnet, gateway; bool dhcp = false; bool power = true; QString description; bool clockRateSet = false; quint32 clockRate = 0; };
  struct OwnedState { QString name, hostname; double x = 0, y = 0; std::vector<OwnedPort> ports; std::vector<ConfigBlock> config; QMap<int, QString> vlans; QString ssid, wirelessKey, wirelessAuth; };
  struct OwnedLink { PtLinkKey key; QString medium, cableType; };
  OwnedState ownedState(const Device &device);   // configured values only
  // pktexport.h
  struct PktExport { Result result; QByteArray xml; QStringList warnings; std::unique_ptr<PktDocument> document; /* updated copy */ };
  PktExport exportPacketTracer(const Topology &topology, const PktDocument &source);
  ```
`ownedState` takes configured values only: for a computer with `dhcpEnabled()`, `ip`/`subnet`/`gateway` are empty and `dhcp = true`; link state, leases and tables never appear. Positions are in NetSim coordinates; the writer divides by 1.5. The importer stores `ownedState(device)` for every device right after building it.

This task writes: `ENGINE/NAME`, the device's physical `NODE` name (find the `NODE` whose `UUID_STR` is the last element of `WORKSPACE/PHYSICAL`), `EXT_PORT_MGR/CONTEXT/DEV_NAME` entries equal to the old name; `ENGINE/SYS_NAME` with the hostname; `WORKSPACE/LOGICAL/X`,`Y` (skipped for devices whose `DEVCLUSTERID` is not the root cluster's, §2); per port `IP`, `SUBNET`, `PORT_GATEWAY`, `PORT_DHCP_ENABLE`, `POWER`, `DESCRIPTION`, `CLOCKRATEFLAG` (and `CLOCKRATE` only when a rate is set); `ENGINE/GATEWAY` for computers; `ENGINE/VLANS` entries (add/remove/rename `<VLAN number="n" rspan="0" name="…"/>`, never touching 1 and 1002–1005). Each only if the value differs from the snapshot. Configuration lines are Task 11.

- [ ] **Step 1: Tests** (fixture with an 1841, a 2950 and two PCs built as XML in the test):
  - `noEditSaveIsIdentical`: import → `exportPacketTracer` → `ptxml::diff(original, exported)` is empty (Review Focus 1).
  - `writesRenamesAndMoves`: rename PC to `"Büro & Lager"`, move it by (+30, −15) → `NAME`, physical `NODE` name and `X`/`Y` (+20, −10) change, nothing else in the diff.
  - `writesAddresses`: change a PC's address and gateway → `PORT/IP`, `PORT/SUBNET`, `PORT_GATEWAY`, `ENGINE/GATEWAY` change.
  - `doesNotWriteLeases` (Review Focus 3): a PC switched to DHCP that obtained `10.0.0.10` from the router: exported `PORT_DHCP_ENABLE` is `true`, `PORT/IP` keeps its old value, and no `10.0.0.10` appears in the XML.
  - `writesHostnameToSysName`: `hostname R1` → `SYS_NAME` is `R1`.
  - `writesVlanDatabase`: add VLAN 10 "Sales" on the 2950 → one `VLAN` element added, 1 and 1002–1005 untouched.
- [ ] **Step 2–4:** fail, implement, pass.
- [ ] **Step 5: Commit** `feat(core): write NetSim edits back into Packet Tracer documents`.

### Task 11: Running-config merge

**Files:**
- Modify: `src/core/pktexport.cpp`
- Test: `tests/tst_pktexport.cpp`

**Interfaces:**
- Consumes: `ownedRunningConfig`, snapshot `config`.
- Produces: `void mergeRunningConfig(ptxml::Element &runningConfig, const std::vector<ConfigBlock> &before, const std::vector<ConfigBlock> &after)` (in `pktexport.cpp`, exposed in `pktexport.h` for tests).

Rule (§3): compare `before` and `after` per block and per line using `configKey(line)` (trimmed, internal whitespace collapsed, case-insensitive, `dot1q` spelled `dot1Q`). Lines only in `before` are removed from the XML (found by key in their block); lines only in `after` are inserted after the last line of the same block that is in both, or at the start of the block's body; a block only in `after` is inserted before the first `interface` block whose port sorts after it (Packet Tracer order: physical ports in layout order, then subinterfaces, then `Vlan`), its lines followed by `!`; a block only in `before` with no remaining lines is removed with its `!` only if it is a virtual interface (§3); new global lines go after the last global line of the same first keyword (`ip route` after `ip route`, `ip dhcp` after `ip dhcp`), else before `end`/the first `line con`. `hostname` is a global owned line. Lines unknown to NetSim are never in `before` or `after`, so they stay. `ip dhcp pool X` sub-lines that NetSim does not know stay inside the pool.

- [ ] **Step 1: Tests**: add a static route → exactly one `LINE` inserted after the last `ip route`; change an interface address on a router whose interface also has `ip nat inside` → the address line changes, the NAT line stays at its position; delete a subinterface → its block disappears; add a subinterface `Fa0/0.20` → its block appears after `Fa0/0.10` and before `Serial…`/`Vlan1`; no-edit export leaves `RUNNINGCONFIG` byte-identical; `STARTUPCONFIG` is never touched.
- [ ] **Step 2–4:** fail, implement, pass.
- [ ] **Step 5: Commit** `feat(core): merge configuration edits into Packet Tracer running-config`.

### Task 12: Cables, deletions and refusals

**Files:**
- Modify: `src/core/pktexport.cpp`, `src/core/pktimport.cpp` (store `OwnedLink` snapshots)
- Test: `tests/tst_pktexport.cpp`

Writes (§2, §4):
- **Removed cable:** delete its `LINK`.
- **Changed cable type:** `LINK/TYPE` and `CABLE/TYPE`.
- **New cable between mapped devices:** a new `LINK` appended to `LINKS` with `TYPE` (`eCopper`/`eFiber`/`eSerial`), `CABLE` children in this order: `LENGTH` 1, `FUNCTIONAL` true, `FROM` (ref), `PORT`, `TO` (ref), `PORT`, `FROM_DEVICE_MEM_ADDR`/`TO_DEVICE_MEM_ADDR` copied from each end's `WORKSPACE/LOGICAL/DEV_ADDR`, `FROM_PORT_MEM_ADDR`/`TO_PORT_MEM_ADDR` `0`, `GEO_VIEW_COLOR` `#6ba72e`, `IS_MANAGED_IN_RACK_VIEW` false, `TYPE` (`eStraightThrough`, `eCrossOver`, fibre `eMultiMode`, serial `eSerialDCE`); serial cables also `DCEDEV` (the `FROM` ref) and `DCEPORT` (the `FROM` port). Whether Packet Tracer accepts `0` port addresses is checked in the user round (Task 15); if not, the round's resave shows the expected value.
- **Deleted device:** its `DEVICE`; every `LINK` whose `FROM`, `TO` or `DCEDEV` is its ref (mapped or not); its physical `NODE`; every `GEOCONNECTIONITEM` whose `PhysicalObject1` or `PhysicalObject2` equals its `WORKSPACE/PHYSICAL`; every `SCENARIOSET/SCENARIO/PDU` whose `SOURCE` or `DESTINATION@device` is its ref.
- **Refusals** (result fails, message names devices): devices without `deviceRef` ("<name> was added in NetSim; adding devices to Packet Tracer files comes in a later version"); devices whose fitted modules differ from the snapshot ("<name>: module changes cannot be saved to Packet Tracer files yet").
- **Warnings:** annotations present ("Boxes and text notes are not saved in Packet Tracer files").

- [ ] **Step 1: Tests**: remove a router–switch cable → one `LINK` fewer, nothing else; add a serial cable between two 1841s → `LINK` with `DCEDEV`/`DCEPORT` and `DEV_ADDR`-copied memory addresses; change straight to cross → `CABLE/TYPE` `eCrossOver`; **(Review Focus 5)** delete a router that has a console placeholder cable to a PC and appears in a scenario PDU → no `LINK`, `PDU` or `NODE` refers to it afterwards; adding a PC in NetSim → export fails naming it; swapping a module on the 1841 → export fails naming it.
- [ ] **Step 2–4:** fail, implement, pass.
- [ ] **Step 5: Commit** `feat(core): write cable changes and device deletions to Packet Tracer documents`.

### Task 13: Wireless settings both ways

**Files:**
- Modify: `src/core/pktimport.cpp`, `src/core/pktexport.cpp`, `src/core/pktdocument.cpp` (`ownedState` wireless fields)
- Test: `tests/tst_pkt.cpp`, `tests/tst_pktexport.cpp`

Fields (verified in samples): access point port of type `eAccessPointWireless*` holds `SSID`, `AUTHEN_TYPE`, `ENCRYPT_TYPE` and the key field; a computer's wireless settings are in `ENGINE/WIRELESS_CLIENT` (`PROFILES/WIRELESS_PROFILE` with `SSID`, `WEP_KEY`, WPA fields; `CURRENT_PROFILE`). Locate the WPA-PSK key field by decoding a sample access point configured with WPA2-PSK (search the decoded samples for `AUTHEN_TYPE` values other than `0`); record the field names in a comment. NetSim's open network = `AUTHEN_TYPE 0`; NetSim with a key = WPA2-PSK.

- [ ] **Step 1: Tests**: an `AccessPoint-PT` fixture with SSID `Lab` and WPA2 key `secret123` imports with `ssid`/`wirelessKey`; a laptop with `PT-LAPTOP-NM-1W` and a profile for `Lab` imports with the same; changing the AP's SSID in NetSim writes only `SSID`; no-edit export identical.
- [ ] **Step 2–4:** fail, implement, pass.
- [ ] **Step 5: Commit** `feat(core): wireless settings in Packet Tracer import and export`.

### Task 14: Saving in the app

**Files:**
- Modify: `src/app/topologycontroller.h/.cpp`, `qml/Main.qml` (save dialog filters, Save As format), `src/app/simulationcontroller.cpp` if it reads `m_imported`
- Test: `tests/tst_bridge.cpp`

**Interfaces:**
- Consumes: `importPacketTracerFile` (now returns `document`), `exportPacketTracer`, `encodePktFile`, `fromJson(..., warnings)`.
- Produces: `TopologyController` holds `std::unique_ptr<PktDocument> m_source`; `Q_PROPERTY(QString fileFormat READ fileFormat NOTIFY fileChanged)` (`"netsim"` or `"pkt"`); `Q_INVOKABLE QString save(const QUrl &url)` chooses the format by suffix (`.pkt` → Packet Tracer, otherwise JSON); `Q_PROPERTY(QStringList saveWarnings ...)` shown like `importWarnings`.

Behaviour (§6): opening a 9.x `.pkt` sets the file name to the `.pkt` (no "(imported)") and `fileFormat "pkt"`; Save writes back to it; Save As to `.netsim.json` writes JSON, clears `m_source` and lists "Packet Tracer content not kept in .netsim.json: physical workspace, scenarios, clusters, options" in `saveWarnings`; Save As to `.pkt` from a network without a source is refused in phase 1 ("Exporting networks built in NetSim comes in a later version"); a pre-9 file opens with `fileFormat "netsim"` and an import warning "Packet Tracer <version> files can be opened but not saved back; use Save As .netsim.json". `.pka` behaves as today (import fails with the existing message). All writes use `QSaveFile` (temporary file + rename). After a successful `.pkt` save, `m_source` is replaced by the export's updated `document`, so the next save compares against what is on disk.

- [ ] **Step 1: Tests** (`tst_bridge`, writing encoded fixtures into a `QTemporaryDir`): open `.pkt` → rename a PC → `save(sameUrl)` → reopen → name is there and `dirty()` is false; a second save without edits produces a file whose decoded XML diff to the first is empty; Save As `.netsim.json` sets `fileFormat "netsim"` and fills `saveWarnings`; **(Review Focus 4)** saving to a path in a read-only directory returns an error and leaves the original file's bytes unchanged; saving after adding a device returns the Task 12 refusal and leaves the file unchanged; a 7.x fixture opens with the warning and refuses `.pkt` save.
- [ ] **Step 2–4:** fail, implement, pass; check the save dialog in the app with the `--screenshot` dev option.
- [ ] **Step 5: Commit** `feat(app): save Packet Tracer files back`.

### Task 15: Real-file verification and the Packet Tracer rounds

**Files:**
- Modify: `tests/tst_pktexport.cpp` (env-var tests), `README.md` (Packet Tracer section: two-way editing, limits of phase 1), `tools/pt/README.md`
- Test: `tests/tst_pktexport.cpp`

- [ ] **Step 1: Tests** (skipped unless the variable is set):
  - `idempotentOnSamples` (`PKT_SAMPLES_DIR`): for every decoded XML with `VERSION` major ≥ 9: import, export, `ptxml::diff` empty. Report the file name of the first failure.
  - `roundTripOnSamples` (`PKT_SAMPLES_DIR`): for each such file rename the first device, move it, change one address, remove one cable; re-import the export; the edits are present; the count of `DEVICE` and `LINK` elements is unchanged except the removed cable.
  - `userFile` (`PKT_SAMPLE`): the same two checks on the given `.pkt`.
- [ ] **Step 2: Run** `./bt.sh` (skips) and `PKT_SAMPLES_DIR=<dir> ./bt.sh -R pktexport` and, for each of the user's three files, `PKT_SAMPLE=<file> ./bt.sh -R pktexport` — all PASS. Fix what fails in the owning task's code.
- [ ] **Step 3: Prepare Packet Tracer round 1** (§Verification): in a scratch directory outside the repository, save (a) the user's `reference.pkt` opened and saved without edits, (b) `AB11 Routing.pkt` with a renamed and moved PC, a readdressed router interface on a router with extra config, a changed cable type, one cable removed and one switch deleted. Ask the user to open each in Packet Tracer 9.0.1, check, *Save As* `<name>-pt.pkt`, and return them. Run `--pkt-diff` between NetSim's file and Packet Tracer's resave; every difference outside runtime fields (`*_MEM_ADDR`, `STARTTIME`, `MEM_ADDR`, `DEV_ADDR`, `COMMAND_LOGS`) is a bug to fix with a test.
- [ ] **Step 4: Round 2** after fixes: VLAN, trunk, subinterface, DHCP pool and wireless edits on a 2960 + 1841 lab built from the user's file. Same procedure.
- [ ] **Step 5: Commit** `test: Packet Tracer round trips on real files; docs`.

---

## Self-review notes

- Spec coverage: §1 import (Tasks 3, 4, 6, 7, 8, 9), §2 ownership (10, 13), §3 merge (11), §4 cables/deletions/refusals (12), §5 is phase 2 (refusals in 12/14), §6 saving (14), Verification (10–15), one-to-one (4, 5), name split (6), placeholders and non-network ports (8, 9), wireless (13). Phase 3 roadmap is not part of this plan.
- Clarification of the spec in Task 9: a model of a simulated family whose port names are not fully known imports as a placeholder (ports from its tree) rather than with family behaviour, because unnamed ports cannot be configured; it becomes a full model once the generator knows its names.
