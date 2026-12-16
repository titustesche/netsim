# Phase 2, step 2: full two-way `.pkt`

Date: 2026-11-17. This revision folds in the builder check and the user's answers to it. It
refines and replaces §5 of `2026-11-14-pkt-export-design.md` ("Phase 2: new devices and
NetSim-made networks"). Everything in that document about `.netsim.json` is replaced by §9
here. Everything else in it still applies.

Who decided what:
- **(user)** — the user decided it.
- **(orchestrator's call)** / **(orchestrator's interpretation)** — decided while preparing this design. The user can still change it.
- **(designer's call)** — decided in this document.
- **UNVERIFIED** — an assumption that Packet Tracer has not confirmed yet. It comes from the template research (`build/pt-rounds/templates/2026-11-17-template-analysis.md`, cited as "research §n").

## Intent

NetSim is to replace Cisco Packet Tracer 9.0.1 in the user's vocational-school class: labs
built from scratch, files handed out by the teacher, and hand-ins **(user)**. Phase 1 opens,
edits and saves a 9.x `.pkt`, but it still refuses three things:

- devices added in NetSim (`pktexport.cpp:1063`);
- module changes on imported devices (`pktexport.cpp:1069`);
- saving a network built in NetSim as `.pkt` (`topologycontroller.cpp:507`).

Step 2 removes all three refusals and makes `.pkt` NetSim's only file format. Afterwards a
student can build any lab from the sidebar, or open a teacher's file and add to it. The
`.pkt` they hand in opens in Packet Tracer as if Packet Tracer had made it.

## Principle: as Packet Tracer-like as possible (user)

> NetSim is a more intuitive frontend that, under the hood, does what Packet Tracer does, so
> conflicts are avoided rather than handled.

Wherever this design needs a rule, it copies what Packet Tracer itself does, as shown by the
files Packet Tracer wrote. Where the files do not show it, the rule is marked UNVERIFIED.
Invented reconciliations are dropped. How the principle is applied:

| Area | What Packet Tracer does, and what NetSim does |
|---|---|
| New device | Packet Tracer creates a device from its own definition. NetSim clones the device Packet Tracer 9.0.1 created, from the library (§2, §3). |
| Device defaults | Packet Tracer's palette defaults are followed. The one deviation is a power supply on the 3650 and IE-9320, and it avoids a conflict: NetSim always simulates devices as on, while Packet Tracer's bare 3650 is off. The library holds those devices exactly as Packet Tracer saved them with the supply fitted (§2). |
| Modules | They come only from Packet Tracer's definitions, that is, the library. The earlier "copy from the open file" fallback is **dropped**: Packet Tracer never builds a module from a file's contents, and with `1841.pkt` the case that fallback was meant for is covered anyway. |
| Fresh-card port state | Exactly what Packet Tracer wrote for a freshly fitted card (§6). |
| Placement | Packet Tracer's own stacking: per-model rack heights, a new rack with a power distribution device when one is full, hosts in a grid in the office's left room (where the user placed them in Packet Tracer), own-container devices in their own container (§4). |
| Serial numbers, MACs | Each new device gets its own, in Packet Tracer's patterns (§3). |
| Unsimulated modules | Packet Tracer lets the user remove or replace any module, so NetSim does too (§7). The phase-1 lock is dropped. |
| Sidebar and module lists | Packet Tracer's palette offers exactly what it can create. NetSim offers exactly what its library holds (§8). |
| Module change while powered | Packet Tracer requires the device to be **off** to change modules. Powering it back on reloads it from its startup configuration, so an unsaved running configuration is lost. This is UNVERIFIED in files; it is known Packet Tracer behaviour. NetSim has no power switch and no startup configuration today; both are phase 3. Designer's call: a module change in NetSim keeps the rest of the configuration, as today. The file NetSim writes is a state Packet Tracer can reach itself (power off, fit, power on, configure), so Packet Tracer opens it without conflict. |

## Goals

1. **New devices in opened files.** Devices added to an opened 9.x `.pkt` are saved into it.
2. **Module changes.** Fitting, swapping and removing modules in a `.pkt` is saved. Unsimulated modules can be removed and replaced too (§7).
3. **NetSim-made networks.** These save as `.pkt`, starting from a blank base document.
4. **`.pkt` is the only file format (user).** It is used for both Open and Save. `.netsim.json` is gone (§9.2).
5. **Boxes and text (user).** They are left out of `.pkt` with a warning until step 3.
6. **2950T-24 uplink names.** They are fixed (`GigabitEthernet0/1-0/2`, not `1/1-1/2`) by regenerating the catalog from the library.

## Non-goals

- **User-defined device templates (user).** These are like Packet Tracer's Custom Made Devices and come in a later phase. The library design must not block them (§1.4).
- **Components NetSim does not offer yet (user).** That is 34 network devices, 15 end devices, and many cards and IoT. They come in phase 3. Placeholders are still only ever imported, never created.
- **A power switch and a startup configuration (designer's call).** Both are phase 3 (see the principle table).
- **SFP changes (orchestrator's call).** NetSim offers none (`modulesFor` is empty for SFP slots), so SFP host-port patching stays out of scope.
- **Drawings both ways.** That is step 3.
- **Older Packet Tracer files (orchestrator's interpretation of the user's answer).** `.pkt` and `.pka` files from versions before 9 keep importing exactly as today. Nothing is removed there, and no extra effort goes into it. Saving such a file goes through the same path as a NetSim-made network (§9.3).
- **Undo, file associations and installers.**

## Anti-goals

- **A broken or altered file.** Packet Tracer refuses a `.pkt` NetSim wrote, or silently repairs it into something other than what NetSim showed: a device powered off, ports renamed, a module dropped, a cable gone.
- **Leaking personal data.** The user's personal data ends up in NetSim's build, installer or output files. That covers recent-file paths with the user's name, employer or school, last-logon times and command logs.
- **Breaking phase-1 fidelity.** An opened file saved without edits must stay identical apart from whitespace. An edit changes only what was edited. The library is not even loaded when nothing new is added (§10).
- **A failed save that damages the file on disk.**
- **Losing something without saying so.** Anything left out of a saved file is listed by name.

## Constraints

- **Toolchain.** C++17, Qt 6.11 / QML, and no new third-party libraries. Reuse:
  - `pktfile` (the container);
  - `ptxml` (`clone`, `insert`, `remove`);
  - `pktports`;
  - `pktimport`;
  - `pktexport` (`DeviceWriter`, `CableWriter`, `mergeRunningConfig`);
  - `QSaveFile`.
- **Build and tests.** Use `./bt.sh`. Tests on the user's own labs run only through environment variables, as today.
- **No dependency on Packet Tracer (user).** NetSim needs neither Packet Tracer installed nor its `.ptd` files.
- **No hardcoded device data (user).** Improving or adding a device means replacing a `.pkt` in the library, not changing code (§13).
- **Files for the user.** Packet Tracer check files go to `~/Desktop/NetSim Packet Tracer check/`.

## Approaches

| | Approach | For | Against |
|---|---|---|---|
| A | **Templates compiled in as Qt resources.** Device subtrees are extracted once into the binary. | Self-contained, and nothing can go missing. | Cisco-made content sits in NetSim's code. Every template fix needs a rebuild. The extraction becomes a second source of truth. Custom devices would need another mechanism. |
| B | **A runtime template library of the user's own Packet Tracer files.** A folder of `.pkt` files ships with NetSim and is read when needed. **Chosen (user).** | Every field is exactly what Packet Tracer 9.0.1 wrote. Improving a device means replacing a file. The same mechanism later carries custom devices. The catalog generator reads the same files. | The files must be stripped of personal data (§1.3). They need a selection rule (§2). The runtime must cope with a missing or damaged library (§10). |
| C | **Device XML built in code, field by field.** | No Cisco files at all. | Hundreds of coupled fields (research §3). Every wrong one risks a "silently repaired" file. Every new model needs code. The user ruled this out. |

B fits the principle best. Packet Tracer gets back exactly what Packet Tracer wrote. NetSim
rewrites only the fields that must be unique and the ones it owns.

## Decided parts

- **Template source (user).** Templates come from `.pkt` files the user built in Packet Tracer 9.0.1, not from older samples.
- **The library (user).** These files form a NetSim-owned template library. It ships with NetSim and is read at runtime. NetSim does not depend on Packet Tracer or on Packet Tracer's own template files. Personal data never ships.
- **Current library sources** are in `~/Desktop/NetSim Packet Tracer check/`. Decoded copies are in `build/pt-rounds/templates/*.xml`.

  | File | Holds |
  |---|---|
  | `Network Devices.pkt` | Every network device in Packet Tracer's palette |
  | `End Devices.pkt` | Every end device in Packet Tracer's palette |
  | `modules.pkt` | The host cards and some router modules |
  | `missing_devices.pkt` | 3650 and IE-9320 powered on, 1941 and 2911 with HWIC cards, ISR4331 with NIM-2T, laptop with a wireless card |
  | **`1841.pkt` (new)** | An 1841 with WIC-2T and WIC-1T. Checked: version 9.0.1, powered on, port names match the catalog, personal data only in `OPTIONS` (research §8). |

- **Later phases (user).** Custom devices come later. Components NetSim lacks are phase 3.
- **Components without a usable 9.0.1 template (user).** Examples are IE-9320-26S2C, NM-4A/S, NM-2E2W and WIC-1ENET, which exist only in older files.
  - They cannot be added to a `.pkt` for now.
  - Pre-9 subtrees are never upgraded or synthesized.
  - Files that already contain them open and edit as in phase 1.
  - Where one would still reach a save, it is **left out with a warning** that lists exactly what was left out: the device or module, the emptied slot and the dropped cables. The whole save is never refused for this (§10).
  - This must be easy to reverse. A 9.0.1 file dropped into the library, plus a catalog regeneration, is all it takes (§13).
- **`.pkt` is NetSim's only format (user).** `.netsim.json` is completely ditched: no Save As, no migration, no backwards compatibility. Older NetSim files are assumed never to be opened.
- **Boxes and text (user).** They are dropped from `.pkt` with a warning until step 3.
- **Default router (user).** New networks default to the 2911.
- **Packet Tracer checks during the build (user).** The build is split into slices, with a stop for the user's Packet Tracer check after each (§12).
- **Catalog (orchestrator's call).** The device catalog stays compiled in, regenerated by `tools/pt/extract_catalog.py` from the library. Facts are merged one by one; the library wins every conflicting fact (§8).
- **Catalog defaults (orchestrator's call).** They follow Packet Tracer 9.0.1 as captured in the library.
- **Privacy gate (orchestrator's call).** It matches real path shapes and known personal fields only (§1.3).
- **Committed library (orchestrator's call).** The stripped library files are committed to the repository.

## Design

### 1. The template library

#### 1.1 Contents and location

| Where | What |
|---|---|
| `~/Desktop/NetSim Packet Tracer check/` (**raw sources**) | The user's files as saved, with personal data. Never in the repository, never shipped. |
| `resources/pt-library/` (**shipped library**, committed) | One stripped `.pkt` per source file, under the same name, plus the generated `base.pkt` (§5) |
| macOS | `NetSim.app/Contents/Resources/pt-library/`, added by CMake (`MACOSX_PACKAGE_LOCATION`). The dev build in `build/dev` gets it the same way. |
| Windows | `pt-library\` next to the `.exe` |
| Linux | `../share/netsim/pt-library/` relative to the binary, else `pt-library/` next to it |
| Tests and dev | `NETSIM_PT_LIBRARY` overrides the location |

Why the library is committed:
- the build must not depend on the user's home folder;
- the repository has no remote;
- what ships can be reviewed in diffs.

`tools/pt/README.md`'s rule "Packet Tracer files are never committed" gets this one written
exception. On macOS the library is sealed inside the signed bundle, so replacing a file is a
developer action plus a rebuild. A per-user folder for end users comes with custom devices
(§1.4).

#### 1.2 Loading (designer's call)

- **One class.** `PtTemplateLibrary` (core) takes an ordered list of folders. It reads every `*.pkt` in them with `decodePktFile` and `ptxml::parse`.
- **Lazy loading.** It loads on the first save that needs it: a new device, a module change, or a network without a source document. A save of an opened file without such edits never touches it.
- **Kept for the session.** The five files decode to about 6.5 MB of XML. Parse time is UNVERIFIED and the builder measures it. Above about 1 s, the builder indexes the files on a worker thread after start-up instead.
- **Index.** Devices are indexed by `ENGINE/TYPE` text plus its `model` attribute, as the importer does. Modules are indexed by `MODULE/MODEL`. The base document is `base.pkt`.
- **Damaged files.** A file that does not decode, parse or pass the privacy check is skipped and reported (§10).

#### 1.3 Stripping personal data: when the library is updated, gated in every build

| Option | Weighed |
|---|---|
| Strip in every build | Every build machine would need the raw personal files, and builds could not be reproduced. Rejected. |
| Ship raw files, strip at runtime | Personal data would sit in the installer. Rejected (anti-goal). |
| **Strip when the library is updated, commit the result, gate every build with a test** | **Chosen** (designer's call). |

**The tool** is a developer option of the app, because only C++ can re-encode `.pkt`:

`apppackettracer --pkt-library-build SOURCE_DIR OUT_DIR --base missing_devices.pkt`

It strips every `.pkt` in `SOURCE_DIR` into `OUT_DIR` under the same name. It also writes
`OUT_DIR/base.pkt` (§5). No device is removed from a library file.

**Strip list** (research §4.1):
- `OPTIONS/RECENT_FILES` emptied.
- `LAST_LOGON_TIME` and `LAST_LOGIN_SERVER` reset.
- `COMMAND_LOGS` emptied.
- Physical-workspace notes and `NETWORK/DESCRIPTION` emptied.
- `USER_PROFILE` reset to Packet Tracer's guest profile.
- The look-and-feel values `APP_WIN_*`, `DIALOG_*`, `COLORSCHEME` and `ANSWER_TREE_*` reset to a fresh Packet Tracer file's values.

**The privacy gate** is `ptPrivacyProblems(root)` (orchestrator's call). A test in the normal
run checks that every shipped file passes it. The runtime applies it to every library file
it loads. It fails on:

- **Personal fields:**
  - non-empty `RECENT_FILES`, `COMMAND_LOGS`, notes or network description;
  - a set `LAST_LOGON_TIME` or `LAST_LOGIN_SERVER`;
  - a `USER_PROFILE` other than the guest profile.
- **Real path shapes in any text:**
  - drive-letter paths (`C:\…`, `C:/…`);
  - UNC paths (`\\host\share`);
  - `/Users/…` and `/home/…`;
  - `~/…`.

  Escapes like `\\s` or `replace(/\\/g, …)` in PLC-PT's embedded JavaScript in `End Devices.pkt` must pass. A test proves it.
- **The local deny-list:** strings from an optional gitignored list named by `NETSIM_PRIVATE_STRINGS` (the user's name, employer, school), when that variable is set.

#### 1.4 Room for custom devices later

The custom-devices phase only has to:
- prepend a per-user folder (`QStandardPaths::AppDataLocation/pt-library`), where earlier folders win per model;
- let the catalog grow at runtime.

Nothing may assume fixed file names other than `base.pkt`.

### 2. Picking templates

**Device template per catalog model** (designer's call; it approximates "the device as
Packet Tracer's palette creates it"):

1. **Candidates** match `ENGINE/TYPE` and `model`.
2. **Usable** means `ENGINE/POWER` is `true`, `CURRENT_COMMAND_SET` is not `rom`, and IOS classes have a non-empty `RUNNINGCONFIG`.
3. **Prefer** the usable device with the fewest fitted modules in slots where NetSim offers modules. Port-less modules such as power supplies do not count.
4. **Tie-breaks:** file name order (case-insensitive), then document order.

| Model | Picked |
|---|---|
| 3650-24PS | `missing_devices` `Multilayer Switch0`, powered, AC-POWER-SUPPLY + POWER-COVER-PLATE |
| IE-9320 | `missing_devices` `Multilayer Switch1`, 9320-AC-POWER-SUPPLY only |
| 1841, 1941, 2911, ISR4331 | the empty ones in `Network Devices` |
| Laptop-PT | `End Devices` `Laptop0` (PT-LAPTOP-NM-1CFE) |
| PT8200 | `Network Devices` `Router0` (not the powered-off ones in `modules`) |

- **The generator applies the same rule** to the catalog defaults (§8). A test checks that every model's picked template carries exactly the compiled `defaultModules`.
- **`customModel` is copied as it is.** A new 2811 is Packet Tracer 9.0.1's palette 2811 (`"2811 IOS15"`). Imported devices keep their own.
- **Module template** — taken by `MODULE/MODEL` from any library device, powered or not, because the swapper resets the port state anyway (research §2). Copies from 9.0.1 files come first.
- **The only source is the library.** The fallback to modules in the open document is dropped (see Principle).

### 3. Adding a device: `PtTemplateCloner`

The clone is made with Packet Tracer's own definition. Only what must be unique is
regenerated; then the existing writers write NetSim's values over the template's.

1. **Clone** the template `DEVICE` and its physical `NODE` (the last UUID of `WORKSPACE/PHYSICAL`).
2. **Regenerate** the fields in the table below.
3. **Place** the device (§4). Insert it into `NETWORK/DEVICES`, and put the `NODE` into its container.
4. **Snapshot** it: import the clone alone into a scratch `Topology`. That needs a small public entry around `Importer::importDevice`. Register the new `SAVE_REF_ID` in `deviceRef` and the template's `OwnedState` in `snapshot`.
5. **Fit modules.** If NetSim's modules differ from the template's, run the swapper (§6).
6. **Let the writers write.** `DeviceWriter` writes NetSim's name, hostname, position, ports, configuration, VLANs and wireless settings as differences from the template. `CableWriter::add` then works because both ends are registered.

Template-only configuration lines (`license udi`, `duplex auto`, `ip cef`, …) are imported as
kept, not owned, configuration. The merge therefore leaves them in place (confirmed by the
builder check).

| Field | New value (research §3.1) |
|---|---|
| `ENGINE/SAVE_REF_ID` | `save-ref-id:` + a random u64 in decimal, unique in the document |
| `WORKSPACE/LOGICAL/DEV_ADDR`, `MEM_ADDR` | A random value in the range seen in files, unique in the document |
| Port `MACADDRESS`, `BIA`, link-locals | See the MAC rules below |
| `ENGINE/BUILD_IN_ADDR`, Bluetooth MACs, `BEACON_UUID` | New random values |
| `PTP_CLOCK_ID` (switches) | EUI-64 of the new built-in MAC base, last byte `00` |
| `PARTIAL_DUID`, `IAID` | New random values |
| `SERIALNUMBER` and the `license udi … sn …` line (1941, 2901, 2911, 2811) | A new serial in the template's pattern: its 3-letter prefix, 4 digits, 4 letters or digits, and its trailing `-` if it has one. The serial and the line are rewritten together, before the snapshot. Packet Tracer gives each device its own serial. |
| `WORKSPACE/PHYSICAL`, NODE `UUID_STR`, `PARENT_PATH`, `CONTAINER_ID`, `ORIGINAL_DEVICE_UUID` | A new `{uuid}`; the path comes from the container (§4) |
| `DEVCLUSTERID` | The document's root cluster |
| `ENGINE/NAME`, NODE `NAME` | Written by `DeviceWriter` like any rename |

**MAC rules** (research §2):
- **Ethernet ports.** A multi-port block gets a random 5-byte base, with the last byte `01`, `02` and so on. A single-port card gets a random full MAC. The vendor prefix is drawn from the prefixes seen in files.
- **Serial ports** take the device's first Ethernet MAC. `1841.pkt` confirms this a fourth time.
- **`BIA`** is the MAC.
- **Link-locals** are `FE80::` + EUI-64, in upper case with no leading zeros.

All random values come from one injectable generator, seeded in tests.

- **Host runtime state.** A wireless host template's APIPA address and DHCPv6 counters are reset to what the wired template holds (research §3.2).
- **Copied unchanged (UNVERIFIED whether Packet Tracer recomputes them):**
  - the timestamps `STARTTIME`, `STARTSIMTIME`, `CREATE_TIME` and `TEMPLATE_CREATION_TIME`;
  - `CUSTOM_VARS`, `LICENSE_MANAGER`, `FILE_MANAGER` and `SIG_IPSPROCESS`.
- **`COORD_SETTINGS`** is copied from a sibling in the target container.

### 4. Physical placement: as Packet Tracer stacks it

The rules below mirror where Packet Tracer itself put devices in the library files (research
§8). The details are UNVERIFIED until the Packet Tracer stops in §12.

- **The container kind follows the template.** A new device goes into a container of the same kind as its template's container in the library file:
  - rack → rack;
  - office → office;
  - own container → own container.
- **Rack devices** (routers, switches, multilayer switches, Server-PT, hubs, access points):
  - **Which rack:** the last rack used for that class in the document, else the `HOMERACK` rack.
  - **Position:** `X` = the highest `X` in that rack plus the height of the device there. A rack's `X` counts slots from the rack's top down: `X` 0 is the top slot on screen, and a higher `X` sits lower, so each new device goes in the next free slot below the others.
  - **Heights:** each model's height is learnt from the library. It is the `X` step after that model in its own rack, for example 1941 7, 2911 7, 2960-24TT 4. A model with no observed step gets the most common height, 4.
  - **A full rack** (beyond the highest top seen in the library, about 132; UNVERIFIED) gets a new rack after it. As Packet Tracer does, the new rack gets its own Power Distribution Device: the rack `NODE` and the power distribution device are cloned from the library file that shows a second rack.
  - **A full power strip** (16 devices in the slots below the rack's last Power Distribution Device, the one with the highest `X`; UNVERIFIED, Network Devices.pkt rack 1 and stop 5) first gets a new strip in the next free slot, below those 16 devices, `Y` 0, cloned like a new rack's; the device goes in the slot below the new strip. The strip's height counts in the full-rack check. Stop 5 confirmed the order on screen: the first strip at the top, its 16 devices below it, then the second strip and its devices below that.
  - `X_PN` and `Y_PN` follow research §3.3.
- **Desk devices** (PC-PT, Laptop-PT) go in the office where Packet Tracer puts hosts. That is the container of the existing hosts in the document, else the office of the template's container. They take the first free spot of a grid in the office's large left room, where the user placed hosts in Packet Tracer: from (337, 341), 108 apart, 5 spots per row (the room's interior on the office image is x 297-812, y 300-881); further rows continue down the same columns. (Packet Tracer's own row, `X` = 86 × n, `Y` = 215, lies above the rooms.)
- **Own-container devices** (IE-3400 among catalog models) are cloned together with their template's container `NODE` and its items, at Packet Tracer's position for that kind. A further device of that kind shares the panel's container, as in Packet Tracer's icp-demo-1.pka (4 IR1101 in one cabinet): a copy of the template's item for it at the first free spot of a flush packing, as the user placed the second IE-3400 by hand in Packet Tracer (stop 5 re-check 2: X 0.154005, Y 0.0006, saved by Packet Tracer; an earlier re-save 0.154418 / 0.000444): side by side from the top left (0, 0), each device's left edge at the previous one's right edge; when the next one does not fit in the width (x + width > 1), a new row directly below the row's devices; when a row does not fit in the height, the container is full. Every device item is a rectangle (its `X_Y` and its model's size, in fractions of the cabinet); the spots tried are (0, 0), right of each device at its top and below each device at the left edge, top to bottom then left to right, and the first inside the cabinet that overlaps no device (1/1000 tolerance for Packet Tracer's drag noise) is taken. So a removed device's spot is taken again and a device Packet Tracer or the user placed is kept clear of. Sizes: IE-3400 0.154 wide (the user's placement above); 0.138 tall, UNVERIFIED: the width × its picture's 380/229 (`art/PhysicalView/Devices/IE3400.png`) × the cabinet's width/height, 0.514 (inner area of `art/RackView/ICP/gRealIcpCabinet_frame*.png`) to 0.539 (an earlier screen measurement), the larger so rows never overlap. PLC-PT 0.402 × 0.120, UNVERIFIED (the IE-3400's scale applied to `iRealPLC.png` 482 × 331 and the circuit breaker picture 116 × 331 side by side); any other model the largest known, 0.402 × 0.138, UNVERIFIED. Packet Tracer maps the fractions to its cabinet widget's width and height (`CIcpContainerWidgetSlot::mapToScene`), so a device's size as a fraction may differ with the window; the sizes are those of the user's saves. An IE-3400 cabinet takes 6 per row and 7 rows (42). A new container only when none has a free spot. (Before: a grid from icp-demo-1.pka's 4 IR1101 at X 0.08 / 0.50, Y 0.07 / 0.17, rows 0.15 apart; the user found 0.5 / 0.07 not the next logical place.)
  - **The spot is written in three places** that Packet Tracer's own files keep equal (icp-demo-1.pka, Profinet_PLC_HMI.pkt; e.g. Router3 at 0.502423 / 0.0711332): the container item's `X_Y` (`x_y`), the device's `PHYSICAL_CPUR` `ICP_CONTAINER_SCENE_X/Y`, and the device's physical `NODE` `ICP_CSX`/`ICP_CSY`. Packet Tracer reads only the `NODE`'s `ICP_CSX`/`ICP_CSY` when it opens a file and sets `X_Y` from them; it writes `ICP_CONTAINER_SCENE_X/Y` only on save. The stop 5 re-check found both IE-3400s overlapping at (0, 0) while NetSim wrote the spot only into `X_Y` and `ICP_CONTAINER_SCENE_X/Y`. The first device keeps the template's (0, 0) in all three.
- **Consistency.** `PHYSICAL`, `PARENT_PATH` and `CONTAINER_ID` must resolve, and the NODE `NAME` must equal `ENGINE/NAME`. The consistency check verifies this (§10).

### 5. Blank base document

- **Source.** `--pkt-library-build --base missing_devices.pkt` generates `base.pkt`. That file is the smallest, all its devices are powered, and it has one rack with a power distribution device.
- **Why a generated file** (designer's call): the exact file is what the first Packet Tracer stop checks, and the runtime only reads it.
- **Removed, beyond §1.3:**
  - every device except the power distribution device of the `HOMERACK` rack;
  - `LINKS` and scenario PDUs;
  - device NODEs, extra racks, tables and industrial control panels with their items;
  - geographic connection items, `EXT_PORT_MGR` contexts, extra clusters and drawings;
  - the environment runtime values, which are reset.
- **Kept:**
  - the location tree with its environments and `HOMERACK`;
  - `SCRIPT_MODULE_MANAGER`, `IPC_MANAGER`, `USER_APP_MANAGER`, `FILTERS`, `SCRIPT_MODULE` and `MULTIUSER`;
  - `VERSION`.
- **Size:** about 40 KB as `.pkt`.
- **Tests:** it must pass the consistency check and the privacy gate.

### 6. Module changes: `PtModuleSwapper`

The swapper works on any device in the document, imported or new. It acts on each slot whose
module NetSim changed (today's `modulesChanged` test):

1. **Remove the old `MODULE`, if any.**
   - Its `interface` blocks and the sub-interface blocks of its ports leave `RUNNINGCONFIG`.
   - Any `LINK` still naming one of its ports is removed. NetSim has already unplugged those cables, so normally nothing is left.
2. **Insert the new module.** A clone of the library module goes into the `SLOT`, after the slot's `TYPE`. Module subtrees are model-independent (research §2).
3. **Rewrite MACs** by the §3 rules.
4. **Give it Packet Tracer's fresh-card state.** These values are exactly what Packet Tracer wrote for freshly fitted cards in `missing_devices.pkt` and `1841.pkt` (research §7.2, §8):
   - empty `IP`, `SUBNET` and `UP_METHOD`;
   - `POWER=false` on 1841, 1941, 2911 and ISR4331 cards, on for PT8200 and switch modules;
   - serial ports get `CLOCKRATEFLAG=true`;
   - a running-config block per port: ` no ip address`, ` clock rate 2000000` (serial only), ` shutdown`.
5. **Hosts.** The port name in `DHCP_CLIENT` and `DHCPV6_MAIN` follows the card. On Server-PT, the names in `DHCP_SERVERS` and `NDV6` follow it too. This matches what Packet Tracer holds for each card in the library: a host with a wireless card names `Wireless0` there (research §7.3).
6. **Re-snapshot** the device from its element, as in §3 step 4. `DeviceWriter` then writes NetSim's values over the fresh-card baseline.

Nested slots (HWIC-1GE-SFP's SFP sub-slot) are cloned empty, as Packet Tracer has them.
Port-less modules (power supplies, cover plates) are never offered, so they never change.

A module with no library copy is left out with a warning (§10). That leaves the slot empty
in the file and drops any cables on it.

### 7. Unsimulated modules: removable and replaceable, as in Packet Tracer

Phase 1 locked a slot holding a module NetSim keeps but does not simulate, such as
HWIC-4ESW or an SFP NetSim does not simulate. Its `Device::unsimulatedModule` fallback could
also lock a slot holding a module NetSim simulates.

Packet Tracer lets the user remove or replace any module (designer's call under the
principle):

- **The Config tab** shows such a slot as "HWIC-4ESW (not simulated)". It offers *Empty* and the modules the slot takes, like any other slot.
- **Removing or replacing it** removes its kept ports and their cables in NetSim. The swapper then removes the `MODULE` and its `LINK`s from the file, as in Packet Tracer. This is an explicit user action, so phase 1's "nothing is lost that the user did not delete" still holds.
- **The lock and its fallback go away.** `Topology::setModule` no longer refuses these slots. The "kept Other ports" fallback only serves to name the slot's content for display.
- **Unchanged slots** are still passed through untouched, as in phase 1.
- **Tests:**
  - a slot with HWIC-4ESW can be emptied, and the saved file has no module and no `LINK` there;
  - a slot with a simulated module plus a kept Other port can be changed.

### 8. Catalog regeneration

```
python3 tools/pt/extract_catalog.py --library DECODED_LIBRARY_DIR [SAMPLES_DIR] > src/core/ptcatalog_generated.cpp
```

The library is decoded from `resources/pt-library/` with `--pkt-decode`.

**Merge rule (orchestrator's call): fact by fact, per (model, slot, module).**
- **Library first.** Every fact the library shows — naming rule, built-in names, slot layout, a module's port names, default modules — comes from the library. Where a sample says otherwise, the library wins.
- **Samples add facts.** Sample-only facts are kept, so imports of existing labs behave as in phase 1. Examples: a module fit seen only in samples, such as GLC-TE in the IE-9320, or names of models that are only ever imported.
- **Defaults come from the template device** chosen by the §2 rule, written the same way in Python as in C++. There is a guard test (§2).
- **New emitted flag `inLibrary`** per model and module, meaning a usable template exists. The C++ catalog exposes it as `DeviceModel::inPtLibrary` and `ModuleSpec::inPtLibrary`.
- **The header promise holds:** only layout facts are emitted.

**What changes:**

| Item | Change |
|---|---|
| 2950T-24 | Uplinks become `GigabitEthernet0/1-0/2`. This also fixes phase-1 imports. |
| Vouched pairs | HWIC-2T and HWIC-1GE-SFP in the 1941 and 2911, and NIM-2T in the ISR4331 and PT8200, become verified. WIC-2T and WIC-1T are verified in the 1841 by `1841.pkt`. `kVouched` and `handSuppliedModules` shrink to what the library cannot show. `Wireless%1` stays in `kPortNames`: it is confirmed by the hosts' DHCP entries, which the generator does not read. |
| 3650-24PS | Defaults become AC-POWER-SUPPLY (slot index 4) and POWER-COVER-PLATE (index 5). |
| IE-9320 | The default is the power supply only, with no GLC-TE (designer's call). Packet Tracer's device has none, the three GLC-TEs were one sample author's fit, and NetSim offers no SFP changes. GLC-TE **still fits** under the fact-by-fact rule, so imported IE-9320s with GLC-TEs behave as in phase 1. |

**Offered in the UI (designer's call under the principle).** The sidebar, the quick-add
popup, the shortcuts dialog and module lists offer **only** models and modules with
`inLibrary`, just as Packet Tracer's palette offers only what it can create.

| Status | Items |
|---|---|
| Not offered today | IE-9320-26S2C, NM-4A/S, NM-2E2W, WIC-1ENET |
| Offered | Everything else in the catalog, including WIC-2T and WIC-1T |

A stored shortcut to a model that is no longer offered is dropped, as `UiSettings` already
does for unknown ids.

**Pre-9 subtrees are never upgraded or synthesized (user).**

#### 8a. Components without a usable template (user)

| Action | Behaviour |
|---|---|
| Open a file that holds the component; edit names, positions, configuration and cables; save | As in phase 1. Imported elements are edited in place and need no template. |
| Delete such a device, or empty such a slot | Works; nothing needs a template |
| Add the model, or fit the module | Not offered (§8) |
| Such a component reaches a save that would have to create it: a pre-9 import (§9.3), or a library file missing at runtime | Left out with a warning (§10). A device is left out with its cables. A module leaves its slot empty in the file and drops the cables on it. The save goes ahead. |

### 9. Saving and the file format

#### 9.1 One export path

`exportPacketTracer(topology, source, annotationCount, library)` gains the library; null
means "not available". The steps:

1. **Find the components to leave out**, and build their warnings (§10).
2. **Delete devices** removed in NetSim, as today.
3. **Structural pass:** clone the new devices (§3) and swap modules (§6). Both re-snapshot what they touch.
4. **Value pass:** `DeviceWriter` for every mapped device, then `CableWriter`, then the `EXT_PORT_MGR` renames.
5. **Consistency check** (§10).

**From scratch.** A network without a source document is exported with
`source = library.baseDocument()`, so every device is new. The result becomes `m_source`.
From then on the network is an ordinary opened `.pkt`, and later saves are incremental.

#### 9.2 `.pkt` is the only format (user)

- **Open dialog:** "Packet Tracer files (*.pkt *.pka)" and "All files". Opening anything else fails with "This is not a Packet Tracer file."
- **Save dialog:** "Packet Tracer (*.pkt)" only. A name without an extension gets `.pkt`. Save on an untitled network opens the dialog.
- **Command line:** the positional argument becomes "Packet Tracer file to open (*.pkt)".
- **About text:** says NetSim opens and saves Packet Tracer files.
- **Removed from the user's reach:**
  - Save As `.netsim.json`;
  - opening `.json` files;
  - the "Packet Tracer content not kept in .netsim.json" warning;
  - the "use Save As .netsim.json" texts.
- **Left to the builder** (designer's call): whether the JSON code survives internally for tests or developer options. It must not be reachable by the user, and no new work goes into it: no version bump, no migration. `examples/three-routers.netsim.json` is converted once to a `.pkt` with the export, or removed.

#### 9.3 Older Packet Tracer files (orchestrator's interpretation)

- **Import is unchanged.**
- **Saving a pre-9 import** uses the from-scratch path with no extra code: the network has no source document, as NetSim-made networks don't.
  - **Save asks for a new name.** The original is protected because the conversion leaves things out.
  - **Placeholder devices** and components without a template are left out with warnings (§10).
- **The import notice** becomes: "This file is from Packet Tracer 6.0. NetSim saves it as a new Packet Tracer 9 file; Save asks for a name. Parts NetSim cannot create are left out and listed when you save."

#### 9.4 Boxes and text (user)

Every `.pkt` save that drops boxes or text warns:

> "3 boxes and text notes are not saved in Packet Tracer files yet; they will be missing when the file is opened again."

They stay on the canvas for the session.

### 10. Errors, warnings and wording

- **All or nothing for real failures.** A failed save writes nothing and leaves `m_source` unchanged, and `QSaveFile` protects the target. Leaving components out is not a failure.

| Situation | Behaviour and text |
|---|---|
| New device without a usable template | Left out, with a warning: "Switch3 (IE-9320-26S2C) and its 2 cables were left out of the saved file: NetSim has no Packet Tracer 9.0.1 template for this model yet." |
| Module without a library copy | Left out, with a warning: "Router2: the NM-4A/S in slot 1 and its 1 cable were left out of the saved file (the slot is empty there): NetSim has no Packet Tracer 9.0.1 copy of this module yet." |
| Placeholder device in a from-scratch save | Left out, with a warning: "Cloud0 (Cloud-PT) and its cables were left out of the saved file: NetSim cannot create this device in Packet Tracer files yet." |
| Library folder missing or unusable | Saves without new devices or module changes work as in phase 1. Otherwise the rows above apply, plus one warning: "NetSim's device templates are missing (looked in <folder>); reinstalling NetSim restores them." |
| One library file damaged or failing the privacy gate | Skipped, and its models fall back to other files. A warning is shown once: "Template file <name> could not be read and was skipped." |
| No `base.pkt` | A save that needs it is **refused**: "NetSim's blank Packet Tracer document is missing, so this network cannot be saved. Reinstalling NetSim restores it." |
| The result fails the consistency check | **Refused:** "NetSim could not build a valid Packet Tracer file (<first problem>). Nothing was saved. Please report this." |

- **Left out but kept for the session.** Components left out stay on the canvas for the rest of the session, like boxes. Each later save warns again.

**The consistency check** is `ptConsistencyProblems(root)` (research §3.5). It checks that:
- `SAVE_REF_ID` and `DEV_ADDR` are unique;
- every LINK's `FROM`, `TO`, `DCEDEV`, `*_DEVICE_MEM_ADDR` and `PORT` matches a device and its ports;
- `PHYSICAL`, `PARENT_PATH`, `CONTAINER_ID`, `HOMERACK` and the geographic `Path` resolve;
- every NODE `NAME` equals its `ENGINE/NAME`;
- `DEVCLUSTERID` exists;
- the `EXT_PORT_MGR` device names exist;
- the `license udi` serial matches `SERIALNUMBER`;
- the host DHCP port names exist.

Only problems the source document did not already have block a save.

**Wording:**
- name the device by its display name, with the model in brackets;
- say what happened and what to do;
- never use XML element names.

### 11. Code shape (designer's call; names indicative)

| Where | What |
|---|---|
| `core/pktlibrary.{h,cpp}` (new) | `PtTemplateLibrary`: folders, lazy load, index, §2 pick, rack heights and container kinds per model, `baseDocument` |
| `core/pktclone.{h,cpp}` (new) | `PtIds` (seeded ids, MACs, serials, UUIDs, EUI-64), `PtTemplateCloner` (§3, §4), `PtModuleSwapper` (§6) |
| `core/pktcheck.{h,cpp}` (new) | `ptConsistencyProblems`, `ptPrivacyProblems`, `ptStripPersonalData` |
| `app/devtools.cpp` | `--pkt-library-build` |
| `pktimport` | A public "snapshot one DEVICE element" entry |
| `pktexport` | Refusals replaced by the left-out list; structural pass; library parameter; skips at `:236` and `:1003` lifted |
| `Topology` / `DeviceObject` / `ConfigTab.qml` | Unsimulated slots become changeable (§7) |
| Catalog, sidebar, quick-add, shortcuts | Offer only `inLibrary` items |
| `TopologyController`, `Main.qml`, `main.cpp` | Holds the library; `save` uses the base when `m_source` is null; `.pkt`-only dialogs and texts |

## 12. Verification: slices with a Packet Tracer stop after each (user)

The builder plans the work as slices. After each slice:
1. The builder prepares the stop's files with test helpers (like `prepareRoundOne`) in `~/Desktop/NetSim Packet Tracer check/round4/<n>-…/`, with a `README.txt`.
2. The user opens each file in Packet Tracer 9.0.1, checks the listed points, uses Save As to save a copy and hands it back.
3. `--pkt-diff` compares the copy with NetSim's file.

The next slice starts only when the stop passes. Rework stays inside the slice that caused
it.

| Slice | Builds | Automated tests | Packet Tracer stop |
|---|---|---|---|
| **1. Library and base** | `PtTemplateLibrary`, `--pkt-library-build`, privacy gate, consistency check, `base.pkt` | Every shipped file loads and passes the gate, including `End Devices.pkt`. A synthetic file with recent files, logon time and command logs is stripped clean. The base holds only the power distribution device, is consistent, and imports as an empty network. | **Stop 1: `base.pkt` alone.** It opens without error; the logical view is empty; the physical view has one rack. |
| **2. Clone and placement** | `PtIds`, `PtTemplateCloner`, §4, the from-scratch export path. The UI still uses the developer helper. | For every `inLibrary` model: the clone into the base is consistent; two clones share no id, MAC, serial or UUID; `license udi` matches the serial; `PTP_CLOCK_ID` and the link-locals match the MACs; a re-import gives NetSim's state. A fixed seed gives byte-identical output. | **Stop 2: one cloned PC-PT and one 2911.** Both are powered on and correctly named; `show running-config` shows NetSim's hostname; the router is in the rack and the PC in the office row. |
| **3. Cables, new devices in opened files, catalog** | New devices in opened `.pkt`, cables between new devices, catalog regeneration (merge rule, `inLibrary`, 2950T-24, 3650 and IE-9320 defaults) | The template pick's modules equal the catalog defaults. 2950T-24 is named `Gi0/1-0/2`. GLC-TE still fits the IE-9320. The `PKT_SAMPLES_DIR` naming checks pass. Adding a device to an opened fixture changes only its `DEVICE`, `NODE` and `LINK`s. The phase-1 idempotence and round-trip suites pass unchanged, and an unedited save with `library = nullptr` works. | **Stop 3:** a cabled 2911–2960–PC with addresses, ping in Packet Tracer; a copy of AB11 with a 2960 and two PCs added and cabled. |
| **4. Module changes** | `PtModuleSwapper`, §7 unsimulated slots, left-out modules | For every (model, `inLibrary` module) pair: port names after a re-import match the catalog; the serial MAC is the first Ethernet MAC; the interface blocks are there; removing a module removes its blocks and `LINK`s; host DHCP names follow the card. Emptying HWIC-4ESW works. A module without a template is left out with the §10 text. | **Stop 4: module fits by NetSim.** 1941 with HWIC-2T + HWIC-1GE-SFP; 2911 with cards in slots 2 and 3; ISR4331 with NIM-2T; **1841 with WIC-2T + WIC-1T**; laptop 1CFE → 1W; PC with 1CGE. Plus a copy of Greifswald with one HWIC-4ESW removed by NetSim. Check names, that nothing is repaired, and that a serial link comes up. |
| **5. Format and UI** | `.pkt`-only dialogs and texts, UI offering only `inLibrary` items, box and placeholder warnings, pre-9 save path | `tst_bridge`: an untitled network saves as `.pkt`, then saves incrementally; `.json` is not offered and does not open; a pre-9 fixture saves as a new `.pkt` with the left-out warnings; the §13 test passes. | **Stop 5: a NetSim-made lab.** Every offered model at least once: a 3650 powered on, an IE-9320, an IE-3400 in its own container, a hub with an added repeater module, an AP with a wireless laptop, and 16+ rack devices to show a second rack. Plus the checks still open from phase 1: the wireless write path, Greifswald with HWIC-4ESW kept, a PC changed from DHCP to static. |

**Step 2 is done when** all five stops have passed: the files open without errors or
repairs, NetSim's values survive Packet Tracer's re-save, and the `--pkt-diff` differences
are limited to runtime fields (`*_MEM_ADDR`, `STARTTIME`, `MEM_ADDR`, `DEV_ADDR`,
`COMMAND_LOGS`) or ones recorded as acceptable.

If a stop fails because a template file is wrong, the user re-captures that file. That needs
no code change.

## 13. Guarantee: adding a component later needs no code change (user)

Whether a component has a usable template is **decided by data, never by a list in code**.

- **At save, the only test** is whether `PtTemplateLibrary` finds a usable entry by the §2 rule among the files actually loaded.
- **The compiled `inLibrary` flag** comes from the generator reading the same files. It only decides what the UI offers.
- **No code names the left-out components:**
  - no exclusion list or special case;
  - no hand-table entry used to exclude anything (`kVouched`, `kPortNames`, `handSuppliedModules`, `kNotSimulated`);
  - no filtering by id in the generator;
  - warning texts are built from the model or module id.

  Code review checks this, and the test below proves it.
- **Adding a component later:**
  1. Capture it in Packet Tracer 9.0.1, powered on, and put the file into the raw source folder.
  2. Run `--pkt-library-build`.
  3. Decode the library and rerun `extract_catalog.py`.
  4. Rebuild and commit `resources/pt-library/` and `ptcatalog_generated.cpp`.

  Saving works after step 2. Steps 3–4 make the UI offer the component.
- **Scope.** A model of a family NetSim does not simulate at all (phase 3) still needs behaviour in code. The guarantee covers catalog models and modules.

**Test:**
1. Copy the shipped library to a temporary folder without `1841.pkt`.
2. Fitting WIC-2T to an 1841 in a `.pkt` is left out with the §10 warning, and the slot is empty in the file.
3. Put `1841.pkt` back. The same save writes the WIC-2T, with no other change.

The same test, run without `missing_devices.pkt`, covers a device model (3650-24PS).

## Risks

- **Every rule in §3, §4 and §6 is UNVERIFIED until the stops pass:**
  - regenerated ids;
  - placement and rack overflow;
  - fresh-card state;
  - host DHCP names;
  - copied timestamps.
- **The second power distribution device** Packet Tracer put inside a full rack (research §8): stop 5 showed Packet Tracer adding one itself to a rack with 21 devices on one strip. NetSim adds a strip after 16 devices (§4); the exact limit is UNVERIFIED (the library's rack 2 holds 17 on one strip).
- **9.0.1 templates in a 9.0.0 document** keep that document's `VERSION`. This is UNVERIFIED.
- **Module changes keep the configuration**, where Packet Tracer's power cycle would lose an unsaved one (Principle table). The written file is still a state Packet Tracer can reach.
- **Cisco content ships inside the library:** Server-PT web pages, IPS signatures, license text (research §5). Distributing beyond the class is the user's decision.
- **Library parse time** is unmeasured (§1.2).

## Left to the builder

- The XML mechanics, as long as untouched content is preserved.
- Keeping parsed trees in memory or re-reading them.
- The ranges for `DEV_ADDR` and `MEM_ADDR`.
- The look-and-feel reset values.
- The exact rack-full threshold, and which library rack is cloned for a new rack. Both must pass the consistency check and stop 5.
- CMake mechanics for the library on each platform, and `NETSIM_PT_LIBRARY` in tests.
- Whether JSON code survives internally (§9.2), and what happens to the example file.
- Updating `tools/pt/README.md`: the library workflow (raw sources → `--pkt-library-build` → commit → decode → regenerate the catalog) and the exception to "never commit".
- Fixture design, and which decoded samples feed the environment-variable tests.

## Open questions for the user

None. Everything earlier is answered or decided above.
