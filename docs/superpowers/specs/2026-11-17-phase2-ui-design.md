# Phase 2, step 1: interface improvements

Date: 2026-11-17. Decisions marked **(user)** were made by the user; everything else is the designer's call, shown to the user and accepted ("nothing wrong, nothing missing"; "yes, go ahead").

## Where this sits

**(user)** Phase 2 of the Packet Tracer work (spec `2026-11-14-pkt-export-design.md`) runs in this order:

1. **Interface improvements** — this document. Executed first.
2. **Full two-way `.pkt` support**: adding new devices to Packet Tracer files, module changes on imported devices, exporting networks built in NetSim, and `.pkt` becoming NetSim's default file format. ("Missing features" = what phase 1 refuses today.)
3. **Drawings both ways**: Packet Tracer's ellipses, rectangles, lines, polygons and notes become NetSim annotations, and NetSim's boxes and text become Packet Tracer drawings.

Phase 3 then makes every Packet Tracer device and setting available (drop-in replacement), including simulation of routing protocols such as RIP and OSPF (**(user)** moved there: "a big, functional change").

## Why

**(user)** The user's class simulates networks for all kinds of scenarios — from scratch, from given files, and as hand-ins — so every corner of the program gets used. Choosing devices, configuring them and cabling them are the most frequent actions; today they are slower and less obvious than they should be:

- the device rail hides models behind small ▾ dropdowns (see `2026-11-16-device-sidebar-design.md`);
- the Config tab is one long page (Network settings, Wireless, Interfaces, Static routes, Routing, Ports, VLANs, VLAN interfaces, DHCP server, ARP table, MAC table), so finding one setting on a router or layer 3 switch means scrolling;
- placing the same device repeatedly needs palette clicks every time;
- cabling a new device means: pick the device, place it, pick the cable tool, click both ends.

## Goals

1. **Device sidebar with categories and a flyout**, exactly as designed in `docs/superpowers/specs/2026-11-16-device-sidebar-design.md` (that document is part of this design).
2. **Organised configuration panel** **(user)**: the Config tab is split into sub-tabs, and each section inside a sub-tab is a collapsible card **(user)**.
3. **Device shortcuts** **(user)**: keys the user assigns to device models start placing that model.
4. **Cable quick-add** **(user)**: finishing a cable on empty canvas opens a list of devices at that spot with a search field already focused; devices that cannot take that cable are greyed out; choosing one places it there and connects the cable.

## Non-goals

- Anything in steps 2 and 3 of phase 2 (file format work, drawings).
- New device behaviour or settings (phase 3).
- A general preferences window beyond the shortcuts dialog.
- Changing the CLI/Terminal tab.

## Anti-goals

- A setting becomes harder to find than today (every existing section stays reachable within one click from the device's Config tab).
- Keyboard shortcuts fire while the user types in a text field or the terminal.
- Quick-add creates a device with no cable, or a cable the user did not ask for.

## Design

### 1. Device sidebar

As in the sidebar design document: rail of categories (End devices, Routers, Switches, Layer 3 switches, Hubs, Wireless, Connections; Select/Pan above, Box/Text below), flyout listing the category's models (icon, name, one-line description) that overlays the canvas, stays open while placing, closes on Esc / same category / another tool; the category tile shows the last-used model; Connections replaces the cable ▾; placeholders are not offered; categories come from `TopologyController::catalog()` families.

### 2. Configuration panel

- The Config tab gets a row of **sub-tabs**; each sub-tab holds **collapsible cards** (one per current section). Only sub-tabs and cards that apply to the selected device are shown; a sub-tab with no visible card is hidden.
- Grouping (designer's call):

  | Sub-tab | Cards (existing sections) |
  |---|---|
  | General | Name, model, Modules / Network card, placeholder notice |
  | Interfaces | Network settings (computers), Interfaces (routers), Ports (switches, hubs, layer 3 switches), VLAN interfaces / Management address |
  | Routing | Static routes, Routing (`ip routing` on layer 3 switches) |
  | VLANs | VLANs (VLAN database) |
  | Services | DHCP server, Wireless |
  | Tables | ARP table, MAC address table |

  A computer therefore shows General / Interfaces / Services (if wireless) / Tables; a hub shows General / Interfaces.
- Each card header shows its title and a short count where meaningful ("Static routes (3)", "DHCP server (1 pool)", "VLANs (4)"). Clicking the header collapses/expands it.
- The selected sub-tab and each card's collapsed state are remembered **per device kind** (not per device, not in the file) for the session and across restarts, using the same per-user settings storage as shortcuts (§3). Defaults: every card expanded.
- When the user selects another device, the panel keeps the same sub-tab if that device has it, else falls back to General.
- Inline validation, error texts and the 700 ms table refresh keep working unchanged.

### 3. Device shortcuts

- A shortcut is a single key (letters, digits, F-keys; optionally with Shift) mapped to a catalog model id. Pressing it with the canvas focused starts placing that model, exactly like clicking the model in the flyout (the next canvas click places it; Esc cancels).
- **Defaults** (designer's call): `1` PC-PT, `2` 2960-24TT, `3` 2911, `4` 3560-24PS, `5` Server-PT, `6` Laptop-PT, `7` AccessPoint-PT, `8` Hub-PT.
- **Reserved keys** cannot be assigned: the existing tool and editing shortcuts (V, H, C, B, T, N, O, S, Esc, Delete/Backspace, Ctrl/Cmd combinations). Assigning a reserved key or a key already used by another model is refused with a message naming the conflict (the user can then reassign).
- **Where to set them**: right-click a model in the flyout → "Assign shortcut…" (captures the next key press), and a "Device shortcuts…" dialog (menu bar: View or Tools) listing every model with its key, editable and clearable, plus "Restore defaults".
- The flyout shows each model's key as a small badge; tooltips on category tiles mention keys for that category.
- Stored per user with Qt's settings storage (`QSettings`, organisation/application names as the app already sets them), never in network files.
- Shortcuts never fire while a text field, combo box or the terminal has keyboard focus.

### 4. Cable quick-add

- **Trigger**: with the cable tool active (any cable type), the user has chosen the first device (click), and then either clicks on empty canvas, or the user presses on a device, drags and releases on empty canvas. (Releasing on a device keeps today's behaviour: connect.)
- **Popup** at the release point: a search field with keyboard focus and a list of catalog models grouped by category (same grouping as the sidebar). Typing filters by model name, display name and category ("29" → 2911, 2960…; "router"). Up/Down move, Enter chooses, Esc cancels (and keeps the first device chosen, so the user can still click a device).
- **Greyed out**: a model is shown but disabled when it cannot accept the cable: for a specific cable type, no port of the matching medium (copper/fibre/serial) on a fresh device of that model with its default modules; for the automatic cable, no port sharing a medium with a free port of the first device. A disabled entry shows why in its tooltip ("no serial port — add a serial module after placing"). If the first device has no free port for the cable, the popup shows only a message saying so.
- **Choosing** places the model centred on the release point, then connects it to the first device with the chosen cable (automatic cable: the right one for the two ports), using the same port selection as today's cable tool. The new device and the cable are one user action (one undo step once undo exists; today: both appear together and the file becomes dirty once).
- The cable tool stays active afterwards, as after a normal connection.

## Approaches considered

- **Configuration panel**: (a) sub-tabs + collapsible cards (**chosen**, user asked for both); (b) one page with collapsible cards only — simpler, but routers and layer 3 switches keep a very long page; rejected.
- **Quick-add trigger**: (a) second click on empty canvas *and* drag-release onto empty canvas (**chosen**; fits today's click-click cable tool and also the "pull a cable" gesture the user described); (b) drag only — would change how the cable tool works today; rejected.
- **Shortcut storage**: (a) per-user `QSettings` (**chosen**: shortcuts are personal and should follow the user across files); (b) in the network file — wrong scope (shared files would carry personal keys); rejected.

## Constraints

- Qt 6.11, QML (Qt Quick Controls), existing `Theme.qml` tokens, macOS native style (the app already uses native controls on macOS; Fluent on Windows, Fusion on Linux).
- Existing developer options (`--screenshot`, `--eval`, `--input`) are the way to check the UI headlessly; native dialogs cannot be screenshotted offscreen.
- Tests: QML logic that lives in C++ (`TopologyController`, `DeviceObject`, a new shortcuts store) is unit-tested in `tests/tst_bridge.cpp`; QML-only behaviour is checked with the dev input scripts and screenshots.

## Builder-check answers (designer's calls)

1. **Placing is sticky.** Choosing a model (flyout click or shortcut) arms the place tool; every canvas click places one device of that model; the tool stays armed until Esc, choosing another tool, or choosing another model. The flyout stays open meanwhile. Dragging a model from the flyout still places exactly one device and leaves the tool as it was. (Changes today's `canvasClicked`, which returns to Select after one placement.)
2. **Cable gesture.** In cable mode: pressing on a device and dragging more than 6 px starts a cable from *that* device (it becomes the first device, replacing any earlier first device) with the rubber-band line following the pointer; releasing on another device connects them (as a second click would); releasing on empty canvas opens quick-add. Click-click keeps working; a click on empty canvas while a first device is chosen now opens quick-add (instead of resetting the first device); Esc cancels and clears the first device.
3. **General sub-tab** holds what `ConfigTab` has that is about the device as a whole (Modules / Network card, the placeholder notice). Name and model stay in the inspector header. A sub-tab with no visible card is hidden — a hub therefore shows Interfaces only. When a selected device lacks the remembered sub-tab, the first visible sub-tab is shown.
4. **"Per device kind"** = `DeviceObject.kind` (pc, router, switch, l3switch, hub, accesspoint, placeholder) as the settings key. The Management address / switch default gateway card belongs to Interfaces.
5. **Shortcut scope.** Device shortcuts are window-wide (like today's tool keys) but ignored while the focused item accepts text: any text field or text area, the terminal, an editable combo box or a spin box. Clicking buttons, tiles, sub-tabs, card headers or checkboxes does not block them.
6. **Category labels** are display names chosen in QML over the catalog families: End devices (PC, Laptop, Server), Routers, Switches, Layer 3 switches (catalog "Multilayer switches"), Hubs, Wireless (catalog "Access points"), Connections (QML-only: the cable types). The same grouping is used by the flyout, the quick-add popup and the shortcuts dialog.
7. **Quick-add failure.** The compatibility check is an exact C++ query on the model's default ports and the first device's free ports, so failures should not happen; if `connectDevices` still fails after placing, the new device is removed again and the error is shown as a toast.
8. **Settings storage.** The app sets `QCoreApplication::setOrganizationName("NetSim")` (no settings exist yet, so nothing is lost); all per-user settings use `QSettings` with that name.

## Left to the builder

- Exact sizes, spacing and animations; icons for the categories.
- Whether the shortcut store and the quick-add compatibility check live in a new C++ class or in `TopologyController` (both must be testable from C++).
- The exact menu placement of "Device shortcuts…".
- Keyboard navigation details inside the flyout.
