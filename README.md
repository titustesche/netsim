# NetSim

A desktop network simulator in the spirit of Cisco Packet Tracer, with a simpler UI.
Build a topology of PCs, switches and routers, address it with any IPv4 subnets,
configure it through forms or an IOS-style console, and check it with `ping` and
`tracert` while watching the packets.

## What NetSim does

- **Devices:** PC, laptop and server; hub; access point; switches (2960-24TT, 2950-24, Switch-PT);
  Layer 3 switch (3560-24PS: switchports, routed ports, `ip routing`); routers (2911,
  1941, 2811, ISR 4331, generic 4-port).
- **Wireless:** an access point bridges wireless computers into the wired network. Give
  a PC, laptop or server a wireless network card (Config tab), enter the access point's
  SSID (and key), and it connects by itself while it is within the range circle.
- **VLANs:** access ports and 802.1Q trunks (native VLAN, allowed list), a VLAN database
  per switch, router-on-a-stick subinterfaces, and VLAN interfaces: gateways for
  inter-VLAN routing on the Layer 3 switch, a management address (plus default gateway)
  on Layer 2 switches. Hints flag trunk/access and native-VLAN mismatches.
- **DHCP:** computers can get their address automatically (Config tab, or `ipconfig /renew`
  and `/release`). Routers, switches and the server device hand out addresses from pools
  with a default gateway, DNS server and excluded ranges; a router interface can relay
  requests to a server on another network (`ip helper-address`). A computer that gets no
  answer gives itself a 169.254.x.x address and a hint says why.
- **Modules:** devices and modules are Packet Tracer's, with Packet Tracer's port names.
  Routers take the slot-in cards Packet Tracer offers them (e.g. HWIC-2T serial and
  HWIC-1GE-SFP fibre on the 2911, NIM-2T on the 4331) from the Config tab; computers swap
  their wired card for a wireless one.
- **Cables:** copper straight-through and crossover, fibre and serial. The default
  **Auto** cable picks the right one. A wrong copper cable can be plugged in, but the
  link stays down and the hints badge says which cable is needed.
- **Subnetting:** any prefix length /1–/32 (VLSM), with validation of network/broadcast
  addresses, overlapping router subnets and inconsistent routes. Each address shows its
  network, host range and broadcast address.
- **Real protocol behaviour:** ARP, switch flooding and ageing, longest-prefix routing,
  TTL, ICMP echo / time exceeded / destination unreachable.
- **Two ways to configure:** the *Config* tab (forms with inline errors) and the *CLI*
  tab (IOS-style console). Both edit the same state.
- **PC terminal:** `ping`, `tracert`, `ipconfig` (`/all`, `/release`, `/renew`), `arp -a`, `cls`, `help`.
- **IOS console** (routers and switches): `enable`, `configure terminal`, `hostname`,
  `interface`, `ip address`, `shutdown` / `no shutdown`, `description`, `ip route`,
  `clock rate`, `switchport` / `no switchport`, `ip routing`, `vlan` / `name`,
  `switchport mode access|trunk`, `switchport access vlan`, `switchport trunk native|allowed vlan`,
  `interface vlan`, subinterfaces with `encapsulation dot1Q`, `ip default-gateway`,
  `show vlan brief`, `show interfaces trunk`,
  `ip dhcp pool` (`network`, `default-router`, `dns-server`), `ip dhcp excluded-address`,
  `ip helper-address`, `show ip dhcp binding`, `show ip dhcp pool`, `clear ip dhcp binding *`,
  `do`, `ping`, `traceroute`, `show ip interface brief`, `show ip route`,
  `show running-config`, `show arp`, `show mac address-table`, `show interfaces`,
  `clear arp-cache`, `clear mac address-table`. Abbreviations (`conf t`, `sh ip int br`),
  `?` help and Tab completion work.
- **Simulation mode:** pause time, step packet by packet, see every event in a list and
  inspect the Ethernet / ARP / IPv4 / ICMP / UDP / DHCP headers at each hop.
- **Hints:** a toolbar badge lists likely mistakes (gateway outside the subnet, duplicate
  IPs, cabled-but-disabled interfaces, switching loops).
- **Selecting:** click to select, drag on empty space for a rubber band, Shift adds or
  removes, `Ctrl/Cmd+A` selects all. Dragging one selected item moves the whole selection.
- **Annotations:** coloured boxes and text notes that always stay behind devices and
  cables. A box is grabbed by its border, so devices inside it remain easy to select.
- **Alignment snapping:** while dragging, resizing or drawing, devices, text and boxes snap to
  each other's centres and edges, to the centre lines of a box they sit in (and 16 px inside its
  border), and to equal spacing between neighbours, with guide lines showing what lines up. The
  *Snap* button in the toolbar turns it off.
- **Packet Tracer files, both ways:** *Open* reads `.pkt` / `.pka` files (Packet Tracer 5 to 9):
  devices and models, layout, addresses, gateways, static routes, interface state,
  modules, cable types, VLANs, DHCP (clients, router pools, relay) and wireless settings.
  Anything the file uses that is not supported yet (dynamic routing, NAT, ...) is listed
  after the import instead of silently lost. *Save* writes `.pkt` files that Packet Tracer 9
  opens. An opened Packet Tracer 9 file is saved back into a copy of its own XML (the original
  is only replaced when you save to its name): NetSim writes just what you changed - names,
  positions, addresses, routes, interface state, VLANs, DHCP, wireless settings, cable types,
  new and removed devices, cables and modules - and everything else (physical workspace, scenarios, NAT,
  routing protocols, lines NetSim does not know) stays as Packet Tracer saved it. New devices
  and modules are copied from Packet Tracer 9.0.1 templates that ship with NetSim; a network
  built in NetSim is saved the same way, starting from a blank Packet Tracer document.
  A file from a Packet Tracer version before 9 is saved as a new Packet Tracer 9 file, so Save
  asks for a name and the original is kept. Left out of the saved file, each with a warning
  after the save (they stay on the canvas for the session): devices and modules NetSim has no
  template for yet, devices NetSim cannot create in Packet Tracer files (placeholders, below),
  and boxes and text notes, which are not saved in `.pkt` files yet. Devices NetSim does not
  simulate (cameras, sensors, ...) are shown as placeholders: they can be moved, renamed and
  deleted, and keep the cables the file gives them (which can be removed), but cannot be
  cabled in NetSim.
- **Files:** NetSim opens and saves Packet Tracer files (`.pkt`). Activity files (`.pka`) open
  too and are saved as a `.pkt` network under a new name. `examples/three-routers.pkt` is a
  ready-made lab.

## Platform look

On macOS the app has a regular menu bar in the system bar (File, Edit, View, Tools,
Simulation; About and Quit in the application menu), and switches, pop-up buttons,
sliders, checkboxes, scroll bars and dialogs are drawn in the native macOS style, in
light and dark mode. Windows uses Qt's Fluent style and Linux Fusion, with the menu bar
inside the window. Set `QT_QUICK_CONTROLS_STYLE` to try another style.

## Using it

1. Pick a category on the left (End devices, Routers, Switches, …), then a model in the list
   that opens beside it, and click the canvas: each click places one, until `Esc`. Or drag a
   model onto the canvas to place just one.
2. Open **Connections** and choose a cable type (or press `C` for the automatic cable), then click two devices, or
   drag from one device to the other. Click a cable to change its ports or cable type.
3. **Quick-add**: finish a cable on empty canvas (click there after the first device, or drag
   the cable out and let go) and a list of devices opens at that spot with a search field.
   Type to filter (`29`, `router`), use the arrow keys and press `Enter`: the device is placed
   there and cabled. Greyed-out devices cannot take that cable; hover one to see why.
4. Click a device to configure it. The **Config** tab is split into sub-tabs (General,
   Interfaces, Routing, VLANs, Services, Tables) of collapsible cards; NetSim remembers the
   sub-tab and the folded cards per kind of device. Type an address as `10.0.0.1/24` or fill
   in the mask. Router interfaces are off by default, as on real hardware: flip the switch.
5. Open the **Terminal** tab of a PC and run `ping` or `tracert`.
6. Switch to **Simulation** (top right) and press **Step** to follow each packet.

Shortcuts: `V` select, `H` pan, `C` cable, `B` box, `T` text, `Esc` cancel / deselect,
`Del` delete selection, `Ctrl/Cmd+A`, `N`, `O`, `S`. Two-finger scroll, right-drag or
the Pan tool move the view; pinch, `Ctrl`+scroll or the mouse wheel zoom.

Device shortcuts start placing a model: `1` PC, `2` 2960 switch, `3` 2911 router,
`4` 3560 layer 3 switch, `5` server, `6` laptop, `7` access point, `8` hub. Change them
under **View → Device Shortcuts…** or by right-clicking a model in the list. They are
ignored while you type in a field or the terminal.

## Building

Requires Qt 6.10 or newer (Core, Quick, Quick Controls 2, Quick Dialogs 2, Shapes, Test) and CMake.

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_PREFIX_PATH=$HOME/Qt/6.11.0/macos
cmake --build build/dev
ctest --test-dir build/dev --output-on-failure
open build/dev/apppackettracer.app        # macOS
```

Or open `CMakeLists.txt` in Qt Creator. `./bt.sh` builds and runs the tests using the
CMake and Ninja that ship with the Qt installer.

## Continuous integration and releases

The GitHub Actions workflow `.github/workflows/build-release.yml` builds NetSim and runs all
test suites on Linux, Windows and macOS for every push, to any branch. Work happens on feature
branches that are merged into `main` by pull request. Each push to `main` also packages the app
and publishes a release, tagged `v<version>.<run number>` (for example `v0.1.42`), on the
repository's **Releases** page, with a Linux AppImage, a Windows zip and a macOS disk image
(one app for Apple Silicon and Intel Macs). The packages are not signed with a developer
certificate: on macOS, right-click NetSim and choose **Open** the first time; on Windows,
SmartScreen may warn about an unknown publisher (**More info → Run anyway**).

## Layout

| Path | Contents |
|---|---|
| `src/core` | Simulation engine: addresses, packets, event scheduler, devices, routing, persistence. QtCore only. |
| `src/cli` | PC shell and IOS command tree. |
| `src/app` | QObject bridge between the engine and QML. |
| `qml` | The user interface. |
| `tests` | Qt Test suites for core, CLI and bridge. |
| `docs/superpowers` | Design spec and implementation plan. |

## Not in NetSim yet (backlog)

Dynamic routing (RIP/OSPF), NAT, ACLs, IPv6, services on the server (DNS, HTTP), spanning
tree, EtherChannel, undo/redo.

Requested for a later version:

- wireless router (needs NAT), switching modules for routers.
