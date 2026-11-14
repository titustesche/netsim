# Packet Tracer export (two-way `.pkt` editing)

Date: 2026-11-14. Decisions marked **(user)** were made by the user; everything else is
the designer's call. Two reviews (a builder check and a fact check against 3 user files
and 293 bundled Packet Tracer samples) are folded in.

## Intent

NetSim should become a standalone editor for Packet Tracer files: open a `.pkt`, change
it in NetSim, save, and open the result in Cisco Packet Tracer 9.0.1 with everything
intact — including the parts NetSim does not understand yet. Networks built in NetSim
can be exported to `.pkt` too. **(user)** The long-term goal is complete compatibility;
this design is the first step, and its last deliverable is a roadmap of what is still
missing.

## Goals

1. A 9.x `.pkt` opened in NetSim and saved without changes opens in Packet Tracer
   exactly as before.
2. Edits made in NetSim survive the trip into Packet Tracer: device names and positions,
   IOS hostnames, addresses and gateways, interface on/off and descriptions, the
   configuration NetSim models (static routes, VLANs, trunks, subinterfaces, VLAN
   interfaces, DHCP pools/exclusions/relay, `ip routing`, clock rate, `ip
   default-gateway`), the DHCP client on computers, wireless settings, cables, and
   devices removed. New devices are added in phase 2.
3. Nothing is lost that the user did not delete: devices NetSim cannot simulate, their
   cables, unsupported configuration lines (NAT, OSPF, ACLs, ...), the physical
   workspace, options, scenarios.
4. A network built in NetSim (`.netsim.json`) can be exported to a `.pkt` (phase 2).
5. A roadmap document of what Packet Tracer can do that NetSim cannot (phase 3).

## Non-goals

- **(user)** Packet Tracer versions before 9. Such files are not written back (see
  Saving); there is no conversion.
- `.pka` activities. They do not import today (their root is `PACKETTRACER5_ACTIVITY`
  with three networks); support moves to the roadmap.
- Exporting NetSim annotations as Packet Tracer shapes and notes (dropped with a
  warning; on the roadmap).
- The startup configuration (`STARTUPCONFIG` passes through unchanged; it is empty in
  all of the user's files).
- Simulating what NetSim does not model. Preserving it is in scope; running it is
  roadmap work.

## Anti-goals

- Packet Tracer refuses the file, crashes, or silently "repairs" it into something
  different from what NetSim showed.
- A round trip through NetSim loses anything the user did not delete.
- A failed save damages the user's file.

## Facts about the format (verified)

- The container is solved both ways (`core/pktfile`). The work is the XML inside.
- 9.x files identify devices by `ENGINE/SAVE_REF_ID`. Cables refer to them in
  `LINK/CABLE/FROM`, `TO` (and `DCEDEV` for serial), with one `PORT` name per end.
  Files from versions 5–7 may instead use list positions and name paths;
  `SAVE_REF_ID` appears from some 7.x files on, so it does not tell versions apart —
  the root's `VERSION` element does.
- `PORT` elements have no name. A port's name (`FastEthernet0/1`, `Serial0/1/0`) comes
  from its position in the `MODULE`/`SLOT` tree; on an 1841 the card ports come before
  `Fa0/0`/`Fa0/1` in document order. Subinterfaces and VLAN interfaces have no `PORT`.
- Addresses of physical router/switch ports are stored twice: in the `PORT` (`IP`,
  `SUBNET`, `POWER`) and in `RUNNINGCONFIG`. Switchport mode, VLAN membership and DHCP
  pools live only in `RUNNINGCONFIG`. Computers keep their address in the first `PORT`
  (`IP`, `SUBNET`, `PORT_GATEWAY`, `PORT_DHCP_ENABLE`) plus `ENGINE/GATEWAY`.
- `ENGINE/NAME` (the canvas label, "Router1") is independent of the IOS hostname
  (`hostname Router`); they differ in 472 of 523 sample devices. `ENGINE/SYS_NAME`
  always equals the hostname line.
- `PORT/CLOCKRATE` is 2000000 everywhere; `CLOCKRATEFLAG` says whether a `clock rate`
  line is set. Every serial `LINK` carries `CABLE/DCEDEV` and `DCEPORT`.
- `ENGINE/VLANS` lists `<VLAN number rspan name>` including 1 and 1002–1005.
- `LINK/CABLE/*_DEVICE_MEM_ADDR` equals the end device's `WORKSPACE/LOGICAL/DEV_ADDR`
  (1145 of 1145 cables). Port `MEM_ADDR`s are runtime values.
- `PHYSICALWORKSPACE` holds a tree of locations whose leaves are one `NODE` per device
  (name = `ENGINE/NAME`). The device repeats its placement in `WORKSPACE/PHYSICAL`
  (UUID path) and `WORKSPACE/PHYSICAL_CPUR` (parent path, container, X/Y, slot). The
  container varies: Rack (X positions 4, 12, 20, …), Table (each child's `SLOT`/`SUB_SLOT`
  marks its place; the table's `USED` is always 0), or directly under an office.
- Other references to devices: `SCENARIOSET/SCENARIO/PDU` (`SOURCE`,
  `DESTINATION@device` = save-ref-ids), `WORKSPACE/LOGICAL/DEVCLUSTERID` → `CLUSTERS`
  (positions inside a cluster are relative), `GEOVIEW_GRAPHICSITEMS/.../GEOCONNECTIONITEM`
  (`PhysicalObject1`/`2` = physical paths of the devices or containers at each end), `EXT_PORT_MGR/CONTEXT/DEV_NAME`, `COMMAND_LOGS` (history, hex text).
- `OPTIONS` contains personal data (`RECENT_FILES` with absolute paths,
  `LAST_LOGON_TIME`), as does `USER_PROFILE`.
- Some files are not well-formed XML (a raw `\x03` from `banner motd ^C`).
- `.ptd` templates are skeletons without `PORT`s; every one of 1050 network devices in
  the samples has full `PORT` data. Templates ship only for 1841, 2621XM, 2811, 2960,
  PT8000 and wireless PC/laptop.
- Packet Tracer keeps its device definitions inside its binary; there is no readable
  catalog. Saved files are the only source of port layouts.
- The samples contain 143 models; NetSim has 15. The user's files use 1841 routers
  (today imported as 2911, losing interfaces and all router–switch cables), 2950-24,
  2960-24TT, PT8200, PC-PT and Power Distribution Devices.

## Approaches considered

1. **Edit the original file in place.** Lossless, but only for files that came from
   Packet Tracer.
2. **Generate from templates.** Works for any network, but drops what NetSim does not
   model and needs a full template per model.
3. **Both** **(user)**: one writer that starts from the opened file when there is one
   and from a blank base file otherwise, edits what NetSim knows and adds new devices
   from templates.

## Design

### 1. Import keeps everything

- **Source document.** Opening a 9.x `.pkt` keeps its decoded XML with the topology,
  with a mapping NetSim device → `DEVICE` element, interface → `PORT` element (or
  config block for virtual interfaces), cable → `LINK` element. A snapshot of every
  owned value as imported is kept too, so the writer can tell what changed.
- **Real models instead of stand-ins** **(user)**. A model NetSim lacks no longer
  becomes a substitute:
  - *Family NetSim simulates* (router, switch, layer 3 switch, PC/laptop/server, hub,
    access point): a catalog entry for that model is added, with Packet Tracer's port
    and slot layout and the family's behaviour. Phase 1 adds every such model that
    occurs in the user's files and the bundled samples (1841, 2901, 2620XM/2621XM,
    ISR4321, Router-PT, 2950T-24, 3650-24PS, IE-2000/3400/9320, AccessPoint-PT-A/N, …).
    A model whose layout NetSim does not know yet still imports: its ports are built
    from the file's own module tree.
  - *Family NetSim does not simulate* (cloud, IoT components, phones, firewalls,
    controllers, power distribution, …): a **placeholder device**. It keeps Packet
    Tracer's type and model, shows with a generic icon and its model name, has its
    ports (from the file) and its cables, can be moved, renamed or deleted, and takes
    part in nothing else; a frame arriving at it is dropped with "not simulated yet".
  These entries are "skeletons to be filled later": the roadmap lists what each lacks.
- **One to one with Packet Tracer** **(user)**. Every NetSim device model and module is
  a Packet Tracer component under its Packet Tracer name; NetSim-only components are
  replaced by their Packet Tracer counterparts and removed from the catalog:

  | NetSim today | Becomes |
  |---|---|
  | `Router-Generic` (generic router) | `Router-PT` with its default modules |
  | `NIC-FE` (computer card) | `PT-HOST-NM-1CFE` (PC, server), `PT-LAPTOP-NM-1CFE` (laptop) |
  | `NIC-WLAN` | `PT-HOST-NM-1W` (PC, server), `PT-LAPTOP-NM-1W` (laptop) |
  | `HWIC-1FE`, `NIM-1GE-SFP` (not in Packet Tracer) | the nearest Packet Tracer module for that slot type, chosen by the builder from the modules Packet Tracer offers there |

  `.netsim.json` version 3 converts older files: models and modules are renamed, and
  port names in cables and configuration follow the new layout. Where a conversion
  cannot keep every port (fewer ports on the counterpart), the affected cables are
  dropped and listed after opening.
- **Catalog models must match Packet Tracer.** A NetSim catalog entry that carries a
  Packet Tracer model id uses exactly Packet Tracer's port and slot layout; the
  port-naming test checks every existing entry too. Where an existing entry differs, it
  is re-laid and `.netsim.json` version 3 migrates the port names in older files. Ports
  NetSim needs internally (the access point's `Wireless0/N` association ports) are
  never written to a `.pkt`; wireless associations are not `LINK`s in Packet Tracer
  either. (Designer's call.)
- **Non-network ports and cables.** Console, aux, USB, coaxial, phone, modem and IoT
  ports become NetSim interfaces with their own media, shown in the inspector's port
  list but not in IOS `show ip interface brief`. Console, octal, coaxial, phone-line,
  USB and IoT (`eCustomIOLink`) cables — and any other medium NetSim does not know —
  become *placeholder cables*: drawn, selectable, deletable, saved, carrying no
  traffic, keeping both ports occupied. (Designer's call.)
- **Power distribution devices** are rack furniture Packet Tracer shows only in the
  physical view and have no cables in any 9.x sample; they stay hidden and are passed
  through untouched. (Designer's call.)
- **Port names** follow Packet Tracer's numbering from the module tree, counting empty
  slots (the `.ptd` templates list empty `eInterfaceCard` slots). The rule per module
  type is derived from the samples by matching `PORT` order against the interface names
  used in configuration lines and cables (1841 alone appears 185 times); ports that
  never carry a name in any sample (placeholders, computers) get it from the same
  slot/port rule. A test over all decoded 9.x samples checks every name that does occur.
- **Computers' network card** is the port of the NIC module, not the first `PORT`:
  80 of 415 sample computers list a wireless port first.
- **Modules** are read from `ENGINE/MODULE` instead of being guessed from port names.
- **Name and hostname split** **(user)**. Devices get a display name (Packet Tracer's
  `NAME`, any text, need not be unique) separate from the IOS hostname (from the
  `hostname` line; computers have none). The canvas and inspector show and edit the
  display name; the CLI prompt and running-config use the hostname; the `hostname`
  command changes only the hostname. Everything that labels or identifies a device to
  the user (event list, hints, cable peers, serializer errors) moves to the display
  name — in the user's files every router's hostname is "Router". The importer no
  longer rewrites the display name (spaces and duplicates are kept); it only needs to
  check the hostname. `.netsim.json` stores both (file version 3; older files use the
  one name for both).
- Interface blocks and configuration lines the importer cannot use (e.g. `Vlan1` on a
  router, unknown interfaces) are kept, not dropped.

### 2. Ownership rule

**The writer owns exactly what the importer reads, and writes an owned value only when
it differs from the imported snapshot.** Everything else is left as it was. A no-edit
save therefore changes nothing (positions like `413.5` do not drift).

- Only *configured* values take part. Operational state that the simulation produces —
  a DHCP lease's address and gateway, link state, ARP and MAC tables — is never
  compared or written; a DHCP computer keeps `PORT_DHCP_ENABLE` and whatever address
  fields the file had.
- The comparison works per item (per configuration line, per port field, per cable),
  not per device, so changing one route rewrites that route only and leaves the
  formatting of the rest (`dot1Q` spelling, VLAN lists, route order) as Packet Tracer
  wrote it. When the importer
learns to read a field, the writer learns to write it in the same change; a test
enforces the pairing.

| What | Where |
|---|---|
| Display name | `ENGINE/NAME`, the physical `NODE` name, `EXT_PORT_MGR/CONTEXT/DEV_NAME` |
| Hostname | `hostname` line, `ENGINE/SYS_NAME` |
| Position | `WORKSPACE/LOGICAL/X`,`Y` (÷ import scale 1.5). Devices inside a cluster (`DEVCLUSTERID` other than the root) keep their position in phase 1: the importer flattens clusters, so their canvas position cannot be mapped back (1 of 1698 sample devices) |
| Modules | `ENGINE/MODULE` slot tree (phase 1: unchanged; adding/removing modules on imported devices comes with templates in phase 2) |
| Computer address, gateway, DHCP flag | the NIC's `PORT` `IP`,`SUBNET`,`PORT_GATEWAY`,`PORT_DHCP_ENABLE`; `ENGINE/GATEWAY` (static values only) |
| Router/switch configuration | `RUNNINGCONFIG` lines NetSim understands (merge, §3) plus the matching `PORT` fields: `IP`,`SUBNET`,`POWER`, `DESCRIPTION`, `CLOCKRATEFLAG` (and `CLOCKRATE` only when a rate is set) |
| VLAN database | `ENGINE/VLANS`, keeping 1 and 1002–1005 |
| Wireless | access point SSID, key, (range if stored); wireless card SSID/key — fields located by the builder; importer and writer learn them together |
| Cables | `LINK`: medium, `CABLE/FROM`,`TO`, both `PORT`s, `CABLE/TYPE` (fibre: `eSingleMode`/`eMultiMode`), serial `DCEDEV`/`DCEPORT`, `*_DEVICE_MEM_ADDR` copied from the end device's `DEV_ADDR` |

Placeholder devices own only name, position and their cables. A device or cable NetSim
did not map is never touched, and its ports stay occupied in NetSim so nothing can be
plugged on top. Deleting a device deletes every `LINK` that refers to it, mapped or not,
so no dangling reference is left.

### 3. Running-config merge

The configuration is parsed into global lines and interface blocks (as the importer
does). On save, for a changed device:

- Owned lines are regenerated where the old ones were (layout as in `show
  running-config`); unknown lines stay in place and in order, inside their block.
- Removing something removes its owned lines; removing a virtual interface removes its
  whole block.
- New interface blocks go in port order; new globals after the last related global;
  `ip dhcp pool` blocks keep unknown sub-lines.
- Unknown lines may contradict an edit (an ACL naming a deleted interface); Packet Tracer
  reports that itself, as IOS would.
- Parsing must accept the raw `\x03` banner delimiter and anything else that is not
  strict XML.

### 4. Devices and cables in phase 1

- **Changed devices:** owned fields rewritten in place.
- **Removed devices:** their `DEVICE`, every `LINK` referring to them, their physical
  `NODE`, the `GEOCONNECTIONITEM`s whose `PhysicalObject1`/`2` is the device's physical
  path, and scenario PDUs naming them are deleted.
- **New, changed or removed cables between existing devices** are written as in §2.
- **New devices** are not exportable in phase 1: saving a `.pkt` with a device placed
  in NetSim stops with a message naming it (phase 2 lifts this).

### 5. Phase 2: new devices and NetSim-made networks

- **Templates:** full per-model device XML captured from a file the user saves in
  Packet Tracer with one of each catalog model (the user does this when they have
  time). Templates ship with NetSim as resources. A new device is a copy with fresh
  `SAVE_REF_ID`, MACs, serial number, UUIDs, name, position and owned fields, plus a
  physical `NODE` and `PHYSICAL_CPUR` in the container of the first existing device of
  the same family (free rack position or table slot), or the base file's default.
  Skeleton-only devices (like `.ptd`) are tried once in a test round; if Packet Tracer
  accepts them they cover models without a captured template.
- **Base document** for NetSim-made networks: derived once from one of the user's
  files, with all devices, cables, device nodes, scenarios, command logs, user profile,
  `RECENT_FILES` and `LAST_LOGON_TIME` removed. Shipped as a resource.
- **Default router** **(user)**: new networks default to the 2911. NetSim's generic
  router no longer exists (see "One to one"), so nothing needs to be refused at export.

### 6. Saving

- **(user)** A network opened from a 9.x `.pkt` saves back to that file. Save As offers
  `.pkt` and `.netsim.json`; saving as `.netsim.json` detaches the source document.
- `.netsim.json` (version 3) keeps everything NetSim itself holds: placeholder devices
  with their Packet Tracer type, model, ports and cables, placeholder cables, and the
  unknown configuration lines of each device, stored as text in place. What exists only
  in the Packet Tracer document (physical workspace, scenarios, clusters, options) is
  not kept; saving as `.netsim.json` lists that as lost, like other unwritable content.
  (Designer's call.)
- A file whose `VERSION` is below 9 opens as today but cannot be saved as `.pkt`;
  Save As `.netsim.json` works.
- Writes go to a temporary file next to the target, then replace it, so a failed save
  never damages the original (today's save truncates in place).
- What cannot be written (annotations; new devices in phase 1) is listed after saving,
  like import warnings.

## Verification

Automated:

- **Idempotence:** import → save → the XML is identical to the input except for
  insignificant whitespace — on fixtures, on the 49 decoded 9.x samples and the user's
  three files via an environment variable, never on committed copies of real files.
- **Configured vs operational:** a DHCP computer that got a lease saves without its
  leased address.
- **Round trip:** edit → save → import → the edits are there and unknown content (a
  placeholder device and its cable, a NAT line, a physical node, a scenario) is
  unchanged.
- **Ownership pairing:** a fixture exercising every owned field.
- **Port naming:** for every device in the decoded samples, the derived port names
  equal the names used in its configuration and cables.
- Phase 2: export of a NetSim lab and re-import equals the original.

In Packet Tracer, by the user (a minute per round): open NetSim's file, check it looks
right, Save As a new name, hand it back. A developer option of the app decodes both
and shows the differences.

1. One user file saved without edits; one with renamed/moved devices, readdressed
   interfaces, a NAT-carrying router edited, a cable changed and a device removed.
2. VLAN/DHCP/wireless edits on a 2960 + 1841 lab.
3. Phase 2: new devices from templates (and one skeleton); a NetSim-made lab.

Phase 1 is done when the three user files, edited across every owned area, open in
Packet Tracer without errors and keep NetSim's values after a Packet Tracer re-save.

## Phase 3: roadmap

`docs/superpowers/specs/<date>-pt-compatibility-roadmap.md`. Clusters (logical-view
grouping) are among its items.: what Packet Tracer offers
that NetSim lacks — per model (which placeholders and skeleton models lack what),
protocols and services, workspace features (physical view, clusters, scenarios, notes),
activities — each with rough size and dependencies, ordered by what the user's
coursework needs first. Sources: the 143 models and their frequency in the samples,
configuration lines occurring there, the top-level sections and `ENGINE` children of
real files, and the user's files.

## Left to the builder

- The XML editing mechanism, as long as untouched content is preserved as described.
- Exact placement of new configuration lines, rack positions and table slots.
- Where the source document lives (topology or app layer) and the form of the developer
  diff option.
- Fixture design, and which decoded samples feed the environment-variable tests.
- The generic icon for placeholder devices and how the palette offers new skeleton
  models (placeable only once a template exists).
