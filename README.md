# NetSim

A desktop network simulator in the spirit of Cisco Packet Tracer, with a simpler UI.
Build a topology of PCs, switches and routers, address it with any IPv4 subnets,
configure it through forms or an IOS-style console, and check it with `ping` and
`tracert` while watching the packets.

## What v0.1 does

- **Devices:** PC (one NIC, default gateway), switch (24 + 2 ports, MAC learning),
  router (4 interfaces, connected and static routes).
- **Subnetting:** any prefix length /1–/32 (VLSM), with validation of network/broadcast
  addresses, overlapping router subnets and inconsistent routes. Each address shows its
  network, host range and broadcast address.
- **Real protocol behaviour:** ARP, switch flooding and ageing, longest-prefix routing,
  TTL, ICMP echo / time exceeded / destination unreachable.
- **Two ways to configure:** the *Config* tab (forms with inline errors) and the *CLI*
  tab (IOS-style console). Both edit the same state.
- **PC terminal:** `ping`, `tracert`, `ipconfig`, `arp -a`, `cls`, `help`.
- **IOS console** (routers and switches): `enable`, `configure terminal`, `hostname`,
  `interface`, `ip address`, `shutdown` / `no shutdown`, `description`, `ip route`,
  `do`, `ping`, `traceroute`, `show ip interface brief`, `show ip route`,
  `show running-config`, `show arp`, `show mac address-table`, `show interfaces`,
  `clear arp-cache`, `clear mac address-table`. Abbreviations (`conf t`, `sh ip int br`),
  `?` help and Tab completion work.
- **Simulation mode:** pause time, step packet by packet, see every event in a list and
  inspect the Ethernet / ARP / IPv4 / ICMP headers at each hop.
- **Hints:** a toolbar badge lists likely mistakes (gateway outside the subnet, duplicate
  IPs, cabled-but-disabled interfaces, switching loops).
- **Files:** save and open networks as `*.netsim.json`. `examples/three-routers.netsim.json`
  is a ready-made lab.

## Using it

1. Click **PC**, **Switch** or **Router** on the left, then click the canvas (or drag it there).
2. Click **Cable** (or press `C`), then click two devices. Click a cable to change its ports.
3. Click a device to configure it. Type an address as `10.0.0.1/24` or fill in the mask.
   Router interfaces are off by default, as on real hardware: flip the switch.
4. Open the **Terminal** tab of a PC and run `ping` or `tracert`.
5. Switch to **Simulation** (top right) and press **Step** to follow each packet.

Shortcuts: `C` cable, `Esc` cancel / deselect, `Del` delete selection,
`Ctrl/Cmd+N`, `O`, `S`. Two-finger scroll or drag the background to pan; pinch, `Ctrl`+scroll or the mouse wheel to zoom.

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

## Layout

| Path | Contents |
|---|---|
| `src/core` | Simulation engine: addresses, packets, event scheduler, devices, routing, persistence. QtCore only. |
| `src/cli` | PC shell and IOS command tree. |
| `src/app` | QObject bridge between the engine and QML. |
| `qml` | The user interface. |
| `tests` | Qt Test suites for core, CLI and bridge. |
| `docs/superpowers` | Design spec and implementation plan. |

## Not in v0.1 (backlog)

VLANs and trunking, DHCP, dynamic routing (RIP/OSPF), NAT, ACLs, IPv6, wireless,
servers and services, switch management IP, undo/redo.

Requested for a later version:

- more kinds of devices;
- several models within a device family (different routers and switches);
- slot-in expansion modules for routers, as in Packet Tracer.
