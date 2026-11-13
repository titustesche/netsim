# Network Simulator v0.1 — Design

Date: 2026-11-13
Status: approved in conversation; detailed decisions delegated to the implementer.

## 1. Purpose

A desktop network simulator in the spirit of Cisco Packet Tracer whose main
advantage is a more intuitive UI. v0.1 lets a user build a topology of PCs,
switches and routers, address it with arbitrary IPv4 subnets, configure it
through GUI panels or a Cisco IOS style console, and verify it with `ping` and
`tracert`, watching and stepping through the packets.

### Stated by the user

- Routers, switches, end devices, full subnetting, a terminal with ping and tracert.
- Configuration through GUI panels **and** a Cisco IOS CLI.
- IOS scope is the core addressing and routing set. VLANs and DHCP are backlog.
- Full simulation mode: pause, step, event list, per-hop header inspection.
- The UI is designed and built directly in QML (no Figma import).
- Architecture: pure C++ simulation core, thin QML UI.

### Assumptions made by the implementer

- "Full subnetting" means any IPv4 prefix length (VLSM/CIDR) with routing between subnets.
- IPv4 only.
- Topologies save and load as JSON.
- Desktop target, macOS first; nothing platform specific.

### Out of scope (backlog)

VLANs and trunking, DHCP, dynamic routing (RIP, OSPF), NAT, ACLs, IPv6,
wireless, servers, web browser, switch management IP, console passwords,
`copy running-config startup-config` semantics (configuration is always the
saved configuration).

## 2. Architecture

Stack: C++17, Qt 6.10+, Qt Quick, CMake, Qt Test.

```
src/core/   static library "simcore"  (QtCore only)
src/cli/    static library "simcli"   (QtCore, simcore)
src/app/    QObject bridge to QML     (QtQuick, simcore, simcli)
qml/        QML UI
tests/      Qt Test executables for core and cli
```

Dependency rule: `core` knows nothing about `cli`, `app` or QML. `cli` knows
only `core`. QML talks only to `app` objects.

## 3. Simulation core (`src/core`)

### 3.1 Time and events

- `Simulator` owns a virtual clock (`qint64` microseconds) and a priority queue
  of events ordered by (time, sequence number). An event is a time plus a
  `std::function<void()>`.
- Nothing in `core` or `cli` reads the wall clock. Identical inputs give an
  identical event sequence.
- API: `schedule(delay, fn)`, `now()`, `hasPending()`, `nextEventTime()`,
  `step()` (run one event), `runUntil(time)`, `runUntilIdle(maxTime)`.
- **Trace log.** Devices report every notable packet action to the simulator as
  a `TraceEntry { id, time, deviceId, interfaceName, action, frame, reason,
  linkId }`. Actions: `Sent`, `Received`, `Forwarded`, `Dropped`, `Flooded`.
  The simulator keeps the list and notifies an optional observer callback.
  Simulation mode and the header inspector read this log.

### 3.2 Value types

- `MacAddress` (6 bytes; parse, format `0001.42AB.CD01` Cisco style and
  `00:01:42:AB:CD:01`; broadcast test). MACs are allocated sequentially by the
  topology from a fixed prefix so that files are reproducible.
- `Ipv4Address` (32 bit; parse, format).
- `Ipv4Network` (address + prefix length 0–32): mask, wildcard, network
  address, broadcast address, `contains`, `overlaps`, first/last host, host
  count; construction from dotted mask with rejection of non-contiguous masks.
  /31 and /32 are valid; /31 has two usable hosts and no broadcast.
- `IcmpMessage { type, code, id, sequence, original header summary }` with
  types EchoRequest, EchoReply, TimeExceeded, DestinationUnreachable.
- `Ipv4Packet { src, dst, ttl, id, IcmpMessage }` (ICMP is the only L4 in v0.1).
- `ArpPacket { op, senderMac, senderIp, targetMac, targetIp }`.
- `EthernetFrame { src, dst, optional vlanTag (always empty in v0.1),
  std::variant<ArpPacket, Ipv4Packet> }`.

### 3.3 Topology, interfaces, links

- `Topology` owns devices and links, allocates ids and MAC addresses, and owns
  the `Simulator`.
- `Interface { name, mac, adminUp, optional Ipv4Network+address, link* }`.
  Operationally up means: admin up, cabled, and the peer is admin up.
- `Link` joins exactly two interfaces. Delivery delay 1 ms virtual. A frame
  sent on a down interface is dropped with reason `interface down`.
- Any port connects to any port. No cable types.
- A cable carries at most 32 frames in flight per direction; further frames are
  dropped with reason `link congested`. This bounds broadcast storms.
- Removing a device removes its links.

### 3.4 Devices

Common base `Device { id, hostname, kind, position x/y, interfaces }` with
virtual `receive(Interface&, EthernetFrame)`.

**IP host behaviour** (shared by PC and Router through an `IpStack` helper):
ARP cache with request, reply, pending-packet queue (ARP timeout 2 s, then
drop with reason `ARP timeout`); gratuitous learning from ARP requests
addressed to the device; replies to echo requests addressed to one of its
addresses; delivery of ICMP messages to registered listeners (ping and
traceroute processes).

**PC**: one interface `FastEthernet0`, admin up by default. IP, mask, default
gateway. Destination on-link → ARP for destination; otherwise ARP for gateway;
no gateway → drop with reason `no gateway`.

**Switch**: `FastEthernet0/1`–`0/24`, `GigabitEthernet0/1`–`0/2`, all admin up
by default. MAC table learned from source address per port; known unicast
forwarded to one port, unknown unicast and broadcast flooded to all other up
ports; never forwards out of the ingress port; entries age out after 300 s;
entries for a port are flushed when its link goes down. No IP.

**Router**: `GigabitEthernet0/0`–`0/3`, admin **down** by default (as on Cisco).
Routing table = connected routes of operationally up interfaces + static
routes (network, next hop). Longest-prefix match; static routes resolve their
next hop recursively through a connected route (one level). Forwarding:
packet to own address → local; TTL ≤ 1 → drop and send ICMP time exceeded to
the source; no route → drop and send destination unreachable (network
unreachable); otherwise decrement TTL, ARP for next hop (or destination if
connected), send. Default route is `0.0.0.0/0`.

### 3.5 Validation

`Topology`/device setters return a `Result` (ok or error text) and reject:

- host address equal to network or broadcast address (except /31, /32);
- address in 0.0.0.0/8, 127.0.0.0/8, 224.0.0.0/3;
- a router interface subnet overlapping another interface of the same router;
- static route whose network has host bits set (IOS `%Inconsistent address and mask`).

Soft warnings (returned by `Topology::diagnostics()`, shown by the GUI, never
blocking): PC gateway outside its subnet, duplicate IP in one broadcast
domain, PC gateway that matches no router interface address, cabled interface
administratively down, two cabled peers in different subnets.

### 3.6 Ping and traceroute processes

Implemented as objects on a device that send packets and react to events.

- `PingProcess(device, target, count, timeout 2 s, ttl)`: sends echo requests
  one after another; each emits a result (reply from X with time and TTL,
  request timed out, destination unreachable from X, TTL expired from X) and
  finally statistics.
- `TracerouteProcess(device, target, maxHops 30, probes 3, timeout 2 s)`: for
  TTL 1..30 sends probes; reports per hop the replying address and the three
  times or `*`; stops when an echo reply or destination unreachable arrives.

Both report through callbacks so the CLI can format them in Windows style
(PC) or IOS style (router).

### 3.7 Persistence

`Serializer` reads and writes versioned JSON (`"version": 1`): devices (kind,
hostname, position, interfaces with admin state and address, gateway, static
routes), links (device id + interface name on each end). Runtime state (ARP,
MAC tables, trace log) is not saved. Loading an invalid file returns an error
and leaves the current topology untouched.

## 4. Command line (`src/cli`)

`TerminalSession` is the common interface: `prompt()`, `execute(line)`,
`complete(line)`, `interrupt()`, an output callback, and a busy flag while a
ping or traceroute is running (output arrives asynchronously as the simulator
advances).

### 4.1 PC shell (`PcShell`)

Prompt `C:\>`. Commands: `ping <ip>` (4 requests, Windows format with
statistics), `tracert <ip>` (Windows format), `ipconfig`, `arp -a`, `help`,
`cls`. Unknown commands print an error naming the command.

### 4.2 IOS console (`IosSession`) for routers and switches

Modes and prompts: user EXEC `Router>`, privileged EXEC `Router#`, global
config `Router(config)#`, interface config `Router(config-if)#`.

Command matching uses a declarative command tree per mode. Each keyword may be
abbreviated to any unique prefix (`conf t`, `sh ip int br`, `int g0/0`).
Ambiguous → `% Ambiguous command: "..."`; unknown → `% Invalid input detected
at '^' marker.` with the caret under the first bad token; incomplete →
`% Incomplete command.` `?` lists the possible next keywords with help text;
Tab completes a unique prefix. Interface names accept abbreviations
(`g0/0`, `gi0/0`, `gig 0/0`, `fa0/1`).

| Mode | Commands |
|---|---|
| user EXEC | `enable`, `ping <ip>`, `traceroute <ip>`, `show ...` (same as privileged except running-config), `exit` |
| privileged EXEC | `configure terminal`, `disable`, `ping`, `traceroute`, `show ip interface brief`, `show ip route` (router), `show running-config`, `show arp` (router), `show mac address-table` (switch), `show interfaces`, `clear arp-cache`, `clear mac address-table`, `exit` |
| global config | `hostname <name>`, `interface <name>`, `ip route <net> <mask> <next-hop>` and `no ip route ...` (router), `do <exec command>`, `exit`, `end` |
| interface config | `ip address <ip> <mask>` and `no ip address` (router), `shutdown`, `no shutdown`, `description <text>`, `interface <name>`, `do ...`, `exit`, `end` |

Output formats follow IOS: `show ip route` with codes legend, `C`/`S`/`S*`
entries and "Gateway of last resort"; `ping` prints
`Sending 5, 100-byte ICMP Echos ...` then `!`/`.`/`U` characters and the
success rate line; state changes print `%LINK-5-CHANGED` /
`%LINEPROTO-5-UPDOWN` messages. Switches accept `ping`/`traceroute` syntax but
answer that no IP is configured (they have no IP in v0.1).

## 5. Application bridge (`src/app`)

QObjects registered with the `NetSim` QML module:

- `TopologyController` — owns the `Topology`; `addDevice(kind, x, y)`,
  `removeDevice`, `moveDevice`, `connect(devA, ifA, devB, ifB)`,
  `removeLink`, `newFile`, `save(url)`, `load(url)`. No undo in v0.1.
  Exposes `devices` (`DeviceListModel`), `links` (`LinkListModel`),
  `diagnostics`.
- `DeviceObject` — per device: hostname, kind, x, y, `interfaces` (list
  model with name, mac, ip, prefix, mask, adminUp, operUp, connected peer),
  gateway (PC), `routes` (router), `arpTable`, `macTable`, setters that
  return an error string for inline validation, and `terminal`.
- `TerminalObject` — wraps a `TerminalSession`: `prompt`, `busy`,
  `output(text)` signal, `submit(line)`, `complete(line)`, `interrupt()`,
  command history.
- `SimulationController` — `mode` (Realtime | Simulation), `running`,
  `speed`, `play()`, `pause()`, `stepForward()`, `reset()` (clears the trace
  log), `events` (`EventListModel` over the trace log), `selectedEvent`
  details for the header inspector, and a `packetMoved(linkId, fromDeviceId,
  kind, traceId)` signal that drives canvas animation.

Clock driving: in **Realtime** mode a 16 ms `QTimer` advances the simulator by
elapsed wall time × speed. In **Simulation** mode the clock only advances on
`stepForward()` (runs all events up to and including the next trace-producing
event) or while "play" auto-steps at a fixed visual interval. Switching back
to Realtime continues from the current virtual time.

## 6. User interface (`qml/`)

One window, four regions:

```
+----------------------------------------------------------------------+
| Toolbar: New Open Save | Select · Cable · Delete | Realtime/Simulation |
+------+-----------------------------------------------+---------------+
|      |                                               |  Inspector    |
| Pal- |                 Canvas                        |  (selected    |
| ette |   devices, cables, link lights, labels,       |   device)     |
|      |   animated packets                            |  Config | CLI |
+------+-----------------------------------------------+---------------+
| Simulation dock (Simulation mode): ▶ ⏸ ⏭ ⟲ speed | event list | headers |
+----------------------------------------------------------------------+
```

- **Palette** (`DevicePalette.qml`; the canvas is `Workspace.qml` — `Palette` and
  `Canvas` are existing Qt Quick type names): PC, Switch, Router. Drag onto the canvas or click then click.
- **Canvas**: pan (drag background / two-finger scroll), zoom (pinch,
  Ctrl+wheel), dot grid. Devices are draggable icons with the hostname and,
  for each addressed interface, an `ip/prefix` label near the cable end.
  Each cable end shows a link light: green = up, red = down. Cable midpoints
  are plain lines; interface names appear on hover.
- **Cabling**: choose the Cable tool (or press C), click the first device,
  click the second. The first free port on each side is chosen automatically
  (routers prefer Gigabit ports in order); a small popover on the cable lets
  the user change either port. No cable types.
- **Inspector** (right, shown when a device is selected), two tabs:
  - *Config*: hostname; per interface a row with on/off switch, IP field and
    mask field that accepts `255.255.255.0` or `/24`; PC gateway; router
    static route table with add/remove; read-only ARP table and MAC table.
    Invalid input shows the error under the field and is not applied.
    A subnet summary line under each address shows network, broadcast and
    usable range, so the user sees the subnet they just created.
  - *CLI* (routers, switches) / *Terminal* (PCs): monospace scrollback, input
    line with prompt, Up/Down history, Tab completion, `?` help, Ctrl+C
    interrupt.
  GUI and CLI edit the same state; a change in one is visible in the other
  immediately.
- **Diagnostics**: a badge in the toolbar with the count of soft warnings;
  clicking lists them, clicking one selects the device.
- **Simulation dock**: visible in Simulation mode. Play, pause, step, reset,
  speed slider; event list (time, device, action, type with colour chip);
  selecting an event highlights the device and shows Ethernet, ARP or IP, and
  ICMP headers, plus the drop reason for drops.
- **Packet animation**: a `Sent`/`Forwarded`/`Flooded` trace entry with a link
  spawns a small envelope that travels along the cable for a fixed visual
  duration (ARP amber, ICMP echo green, ICMP error red). A drop flashes a red
  ✕ on the device. In Realtime mode animations are cosmetic and may trail
  terminal output.
- **Theme**: light and dark, following the system; a `Theme` singleton holds
  colours, spacing and fonts. Device icons are drawn in QML (`Shape`), no
  image assets.
- **Keyboard**: Delete removes the selection, C cable tool, Esc select tool,
  Cmd/Ctrl+S save, Cmd/Ctrl+O open, Cmd/Ctrl+N new.

## 7. Error handling

- Core setters return `Result`; nothing in core throws or asserts on user input.
- CLI errors are printed in IOS or Windows wording.
- File errors show a dialog with the reason and leave the topology untouched.
- Packet failures are not errors: they are `Dropped` trace entries with a reason.

## 8. Testing

- Qt Test unit tests for value types (subnet math edge cases), simulator
  ordering, ARP, switch learning/flooding/ageing, router forwarding and ICMP
  errors, validation, serializer round trip.
- Scenario tests build topologies in code and assert terminal output and trace
  entries: two PCs on a switch; PC–router–PC; three routers in a row with four
  subnets and static routes (ping end to end, tracert hop list); missing route
  (destination unreachable); routing loop (TTL expired).
- CLI tests: abbreviation, ambiguity, caret position, `?` help, mode
  transitions, each command's effect on the model and its output.
- The QML UI is verified by building and launching the app and exercising the
  main flow by hand or screenshot; no automated UI tests in v0.1.
