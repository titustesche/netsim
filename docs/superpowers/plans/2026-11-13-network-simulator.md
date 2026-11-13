# Network Simulator v0.1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Qt Quick desktop network simulator with PCs, switches, routers, arbitrary IPv4 subnets, GUI and IOS-style configuration, ping/tracert, and a step-through simulation mode.

**Architecture:** A deterministic discrete-event C++ core (`simcore`) with a virtual clock and a trace log; a CLI library (`simcli`) with a PC shell and an IOS command tree; a QObject bridge that exposes both to a QML UI which only draws and edits.

**Tech Stack:** C++17, Qt 6.11 (Core, Quick, QuickControls2, QuickDialogs2, QuickShapes, Test), CMake + Ninja.

**Spec:** `docs/superpowers/specs/2026-11-13-network-simulator-design.md`

## Global Constraints

- `src/core` links only `Qt6::Core`; `src/cli` links only `simcore`; QML talks only to `src/app` objects.
- Nothing in `core` or `cli` reads the wall clock; all time is `sim::Time` (`qint64` microseconds).
- Core setters return `sim::Result`; no exceptions or asserts on user input.
- All C++ in namespace `sim` (core, cli); bridge classes are un-namespaced `QObject`s.
- Timing constants: link delay 1 ms, ARP timeout 2 s, ping/traceroute timeout 2 s, MAC ageing 300 s, initial TTL 128 (PC) / 255 (router).
- Router interfaces admin down by default; PC and switch ports admin up.
- Toolchain: `CMAKE=~/Qt/Tools/CMake/CMake.app/Contents/bin/cmake`, generator Ninja at `~/Qt/Tools/Ninja/ninja`, `CMAKE_PREFIX_PATH=~/Qt/6.11.0/macos`, build dir `build/dev`.
- Build + test command (called **BUILD-TEST** below):
  `$CMAKE --build build/dev && (cd build/dev && ~/Qt/Tools/CMake/CMake.app/Contents/bin/ctest --output-on-failure)`

## Review Focus

1. **Switching loop** (two cables between the same two switches): a broadcast circulates forever. The app must stay responsive — bounded events per timer tick, bounded trace log, and a diagnostics warning. Test: Task 3 (`runUntilIdle` returns at its time cap), Task 7 (diagnostic), Task 10 (per-tick budget).
2. **Deleting a device or cable while a ping is running or frames are in flight**: no crash, ping reports timeouts or stops. Test: Task 6.
3. **Malformed address text** (`1.2.3`, `256.1.1.1`, `1.2.3.4.5`, ` 10.0.0.1 `, `/33`, mask `255.0.255.0`, empty): rejected with a message, never applied; surrounding whitespace accepted. Test: Task 1.
4. **Pinging your own address, the broadcast address, or an address in no subnet**: self → replies without touching the wire; others → timeouts/unreachable, no hang. Test: Task 6.
5. **Corrupt or foreign JSON file** (truncated, wrong version, link to a missing interface, duplicate ids): load fails with a reason and the open topology is unchanged. Test: Task 7.

---

## File Structure

```
CMakeLists.txt                 top level: options, subdirs, app target, QML module
src/core/CMakeLists.txt
src/core/result.h              Result
src/core/addresses.{h,cpp}     MacAddress, Ipv4Address, Ipv4Network
src/core/packets.{h,cpp}       IcmpMessage, Ipv4Packet, ArpPacket, EthernetFrame, describe()
src/core/simulator.{h,cpp}     Simulator, TraceEntry
src/core/device.{h,cpp}        Interface, Link, Device
src/core/topology.{h,cpp}      Topology, Diagnostic
src/core/switch.{h,cpp}        Switch
src/core/ipstack.{h,cpp}       IpStack (ARP, local delivery, ICMP listeners)
src/core/pc.{h,cpp}            Pc
src/core/router.{h,cpp}        Router, Route
src/core/processes.{h,cpp}     PingProcess, TracerouteProcess
src/core/serializer.{h,cpp}    toJson / fromJson
src/cli/CMakeLists.txt
src/cli/terminalsession.h      TerminalSession base
src/cli/pcshell.{h,cpp}        PcShell
src/cli/commandtree.{h,cpp}    token matching, abbreviations, help
src/cli/iossession.{h,cpp}     IosSession (modes, commands, show output)
src/app/main.cpp
src/app/topologycontroller.{h,cpp}
src/app/deviceobject.{h,cpp}   DeviceObject, InterfaceListModel
src/app/terminalobject.{h,cpp}
src/app/simulationcontroller.{h,cpp}  + EventListModel
qml/Main.qml, Theme.qml, Toolbar.qml, Palette.qml, Canvas.qml, DeviceItem.qml,
    LinkItem.qml, PacketMarker.qml, Inspector.qml, ConfigTab.qml, AddressField.qml,
    TerminalView.qml, SimulationDock.qml, DeviceIcon.qml, DiagnosticsPopup.qml
tests/CMakeLists.txt
tests/tst_addresses.cpp, tst_simulator.cpp, tst_switching.cpp, tst_hosts.cpp,
      tst_routing.cpp, tst_processes.cpp, tst_serializer.cpp, tst_pcshell.cpp,
      tst_ios.cpp, testutil.h
```

The root `main.cpp` and `Main.qml` from the template are moved into `src/app/` and `qml/`.

---

### Task 1: Build scaffold and address types

**Files:** Create `src/core/{CMakeLists.txt,result.h,addresses.h,addresses.cpp}`, `tests/{CMakeLists.txt,tst_addresses.cpp}`; modify `CMakeLists.txt`; move `main.cpp` → `src/app/main.cpp`, `Main.qml` → `qml/Main.qml`.

**Interfaces — Produces:**
```cpp
namespace sim {
using Time = qint64;                         // microseconds
constexpr Time kMs = 1000, kSec = 1000000;
struct Result { bool ok = true; QString error;
  static Result success(); static Result fail(const QString&); explicit operator bool() const; };

class MacAddress { public:
  MacAddress(); explicit MacAddress(quint64 v);
  static MacAddress broadcast(); bool isBroadcast() const; quint64 value() const;
  QString toString() const;        // "00:D0:BA:00:00:01"
  QString toCiscoString() const;   // "00d0.ba00.0001"
  // ==, !=, <, qHash
};
class Ipv4Address { public:
  Ipv4Address(); explicit Ipv4Address(quint32 v);
  static std::optional<Ipv4Address> parse(const QString&);   // trims; 4 decimal octets 0-255
  quint32 value() const; QString toString() const; bool isNull() const;
  // ==, !=, <, qHash
};
class Ipv4Network { public:
  Ipv4Network(); Ipv4Network(Ipv4Address anyAddressInside, int prefix);  // normalises to network address
  static std::optional<int> prefixFromMask(Ipv4Address mask);      // nullopt if non-contiguous
  static std::optional<int> parsePrefixOrMask(const QString&);     // "/24", "24", "255.255.255.0"
  Ipv4Address address() const; int prefix() const; Ipv4Address mask() const; Ipv4Address wildcard() const;
  Ipv4Address broadcast() const; Ipv4Address firstHost() const; Ipv4Address lastHost() const;
  quint64 hostCount() const;       // /31 → 2, /32 → 1, else 2^(32-p)-2
  bool contains(Ipv4Address) const; bool overlaps(const Ipv4Network&) const;
  QString toString() const;        // "10.0.0.0/24"
};
// Host address check shared by GUI and CLI:
Result validateHostAddress(Ipv4Address addr, int prefix);
}
```
`validateHostAddress` errors (exact text): `"Not a valid host address: reserved range"` for 0/8, 127/8, 224/3; `"Address is the network address of <net>"`; `"Address is the broadcast address of <net>"`; `"Prefix length must be between 1 and 32"` for prefix 0. /31 and /32 skip the network/broadcast checks.

- [ ] **Step 1:** Restructure CMake: top level adds `enable_testing()`, `add_subdirectory(src/core)`, `add_subdirectory(tests)`; `simcore` is a `STATIC` library with `target_include_directories(simcore PUBLIC ${CMAKE_SOURCE_DIR}/src)` so includes read `#include "core/addresses.h"`. `tests/CMakeLists.txt` defines `function(sim_test name)` that builds `tst_<name>.cpp` with `AUTOMOC`, links `Qt6::Test` + libs, and calls `add_test`. Configure with the toolchain line in Global Constraints.
- [ ] **Step 2:** Write `tst_addresses.cpp` with these cases (failing): parse `"192.168.1.10"` ok and round-trips; `" 10.0.0.1 "` ok; `"1.2.3"`, `"256.1.1.1"`, `"1.2.3.4.5"`, `""`, `"a.b.c.d"`, `"1..2.3"`, `"-1.2.3.4"` → nullopt. `Ipv4Network(192.168.1.77,/26)` → address .64, broadcast .127, first .65, last .126, hostCount 62, mask 255.255.255.192, wildcard 0.0.0.63. /30 hostCount 2; /31 hostCount 2 and contains both; /32 hostCount 1; /0 contains everything. `prefixFromMask(255.255.255.0)==24`, `255.0.255.0` → nullopt, `0.0.0.0`==0, `255.255.255.255`==32. `parsePrefixOrMask("/24")`, `"24"`, `"255.255.255.0"` == 24; `"/33"`, `"abc"`, `"255.0.255.0"` → nullopt. `overlaps`: 10.0.0.0/24 vs 10.0.0.128/25 true, vs 10.0.1.0/24 false. `validateHostAddress`: 192.168.1.0/24 fail (network), .255 fail (broadcast), .1 ok, 127.0.0.1 fail, 224.0.0.5 fail, 10.0.0.0/31 ok. MAC: `MacAddress(0x00D0BA000001)` → `"00:D0:BA:00:00:01"`, `"00d0.ba00.0001"`.
- [ ] **Step 3:** BUILD-TEST → fails to compile. Implement. BUILD-TEST → pass.
- [ ] **Step 4:** Commit `feat(core): build scaffold and IPv4/MAC address types`.

### Task 2: Packets and simulator

**Files:** Create `src/core/{packets.h,packets.cpp,simulator.h,simulator.cpp}`, `tests/tst_simulator.cpp`.

**Interfaces — Produces:**
```cpp
struct IcmpMessage { enum Type { EchoRequest, EchoReply, TimeExceeded, DestinationUnreachable } type;
  quint16 id = 0, sequence = 0;
  // for errors: the offending packet's fields
  Ipv4Address origSrc, origDst; quint16 origId = 0, origSequence = 0; };
struct Ipv4Packet { Ipv4Address src, dst; int ttl = 64; quint16 id = 0; IcmpMessage icmp; };
struct ArpPacket { enum Op { Request, Reply } op; MacAddress senderMac; Ipv4Address senderIp;
  MacAddress targetMac; Ipv4Address targetIp; };
struct EthernetFrame { MacAddress src, dst; std::optional<quint16> vlan;
  std::variant<ArpPacket, Ipv4Packet> payload;
  bool isArp() const; const ArpPacket* arp() const; const Ipv4Packet* ip() const; };
enum class PacketKind { Arp, IcmpEcho, IcmpError };
PacketKind kindOf(const EthernetFrame&);
QString summary(const EthernetFrame&);   // "ARP Request who-has 10.0.0.2 tell 10.0.0.1", "ICMP Echo Request 10.0.0.1 → 10.0.0.2 ttl=128 seq=1", ...

enum class TraceAction { Sent, Received, Forwarded, Flooded, Dropped };
struct TraceEntry { int id; Time time; int deviceId; QString interfaceName; TraceAction action;
  EthernetFrame frame; QString reason; int linkId = -1; };

class Simulator { public:
  using OwnerId = int;
  Time now() const;
  OwnerId newOwner();
  void schedule(Time delay, OwnerId owner, std::function<void()> fn);
  void cancelOwner(OwnerId);                 // drops all pending events of that owner
  bool hasPending() const; Time nextEventTime() const;   // -1 when none
  bool step();                               // run one event; false if none
  int runUntil(Time t, int maxEvents = INT_MAX);  // runs events with time <= t, then sets now=t unless budget hit; returns events run
  bool runUntilIdle(Time maxDuration = 60 * kSec);  // false if cap reached with events pending
  void trace(TraceEntry e);                  // assigns id and time
  const std::deque<TraceEntry>& traceLog() const;   // capped at 20000, oldest dropped
  void clearTrace();
  std::function<void(const TraceEntry&)> onTrace;
};
```
Same-time events run in scheduling order.

- [ ] **Step 1:** Tests: events run in time order; ties in insertion order; `cancelOwner` removes only that owner's events; an event scheduling another at delay 0 runs it in the same `runUntil`; `runUntil(t)` leaves `now()==t`; `runUntil(t, 3)` with 10 events at t/2 runs 3 and leaves `now()` at the event time; `runUntilIdle` returns false for a self-rescheduling event and `now()` ≤ cap; trace assigns increasing ids and current time, invokes `onTrace`, caps at 20000.
- [ ] **Step 2:** BUILD-TEST fail → implement (`std::priority_queue` over `{time, seq, owner, fn}`; cancelled owners kept in a set checked at pop, cleared when queue empties) → pass.
- [ ] **Step 3:** Commit `feat(core): packets and discrete-event simulator`.

### Task 3: Topology, links, switch

**Files:** Create `src/core/{device.h,device.cpp,topology.h,topology.cpp,switch.h,switch.cpp}`, `tests/{testutil.h,tst_switching.cpp}`.

**Interfaces — Produces:**
```cpp
enum class DeviceKind { Pc, Switch, Router };
struct Link { int id; Interface* a; Interface* b; Simulator::OwnerId owner; };
class Interface { public:
  QString name; MacAddress mac; bool adminUp = true; QString description;
  bool hasAddress = false; Ipv4Address address; int prefix = 0;
  Ipv4Network network() const;
  Device* device; Link* link = nullptr;
  Interface* peer() const; bool isUp() const;   // adminUp && link && peer->adminUp
};
class Device { public:
  virtual ~Device();
  int id() const; DeviceKind kind() const; Topology& topology(); Simulator& sim();
  QString hostname; double x = 0, y = 0;
  const std::vector<std::unique_ptr<Interface>>& interfaces() const;
  Interface* interface(const QString& name) const;       // exact name
  Interface* firstFreeInterface() const;
  Simulator::OwnerId owner() const;
  void send(Interface&, const EthernetFrame&, TraceAction action = TraceAction::Sent);  // traces; drops with "interface down" if !isUp
  virtual void receive(Interface& in, const EthernetFrame&) = 0;
  virtual void linkStateChanged(Interface&) {}
  void setAdminUp(Interface&, bool);            // notifies both ends via linkStateChanged
 protected: Interface& addInterface(const QString& name, bool adminUp);
  void traceEvent(Interface*, TraceAction, const EthernetFrame&, const QString& reason = {});
};
class Topology { public:
  Simulator& sim();
  Device* addDevice(DeviceKind, double x, double y);     // hostname "PC1"/"Switch1"/"Router1": lowest unused number
  Device* device(int id) const; const std::vector<std::unique_ptr<Device>>& devices() const;
  void removeDevice(int id);                              // removes its links, cancels its events
  Result connect(Interface& a, Interface& b);             // errors: "Interface already connected", "Cannot connect a device to itself"
  void removeLink(int id); Link* link(int id) const; const std::vector<std::unique_ptr<Link>>& links() const;
  void clear();
  std::function<void()> onChanged;     // structure or config changed (bridge refresh)
  void notifyChanged();
  MacAddress allocateMac();            // 00:D0:BA:00:00:01, :02, ...
};
class Switch : public Device { public:
  struct MacEntry { MacAddress mac; Interface* port; Time learnedAt; };
  std::vector<MacEntry> macTable() const;   // expired entries (>300 s) excluded and purged
  void clearMacTable();
};
```
Frame delivery: `send` schedules `peer->device->receive(*peer, frame)` after 1 ms under the **link's** owner id (so removing the link cancels in-flight frames) and re-checks `peer->isUp()` at delivery. Switch ports: `FastEthernet0/1..24`, `GigabitEthernet0/1..2`. Switch traces `Received` on ingress, `Forwarded` (known unicast) or `Flooded` (per egress port) on egress; a frame whose destination maps to the ingress port is `Dropped` with reason `"destination on ingress port"`.

`testutil.h`: a `TestHost : Device` with one interface that records received frames, plus `addTestHost(Topology&)`.

- [ ] **Step 1:** Tests: A→broadcast floods to B and C but not back to A; after A has sent, B→A is delivered only to A (C sees nothing); MAC table lists A and B with correct ports; ageing: advance 301 s → table empty; unplugging A's cable flushes A's entry; frame sent on admin-down interface → `Dropped`/`"interface down"`; removing a link with a frame in flight → never delivered, no crash; `connect` errors; hostname numbering reuses freed numbers; **loop:** two switches joined by two cables, one broadcast → `runUntilIdle(5 * kSec)` returns false and the process does not hang.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(core): topology, links and learning switch`.

### Task 4: IP stack and PC

**Files:** Create `src/core/{ipstack.h,ipstack.cpp,pc.h,pc.cpp}`, `tests/tst_hosts.cpp`.

**Interfaces — Produces:**
```cpp
class IpStack { public:
  IpStack(Device& dev, int defaultTtl);
  struct ArpEntry { Ipv4Address ip; MacAddress mac; Interface* iface; };
  std::vector<ArpEntry> arpTable() const; void clearArp();
  bool isLocalAddress(Ipv4Address) const;
  // Send an IP packet out of `out` to L2 neighbour `nextHop`; ARPs first if needed.
  void sendVia(Interface& out, Ipv4Address nextHop, const Ipv4Packet&, TraceAction action = TraceAction::Sent);
  // Returns true if the frame was consumed (ARP, or IP addressed to this device).
  // IP packets not for this device are left to the caller (router forwards, PC drops).
  bool handleFrame(Interface& in, const EthernetFrame&);
  using IcmpListener = std::function<void(const Ipv4Packet&)>;
  int addListener(IcmpListener); void removeListener(int);
  quint16 nextPacketId(); int defaultTtl() const;
  void interfaceDown(Interface&);          // purge ARP entries and pending packets on it
};
class Pc : public Device { public:
  IpStack& ip(); Interface& nic();          // "FastEthernet0"
  Ipv4Address gateway; bool hasGateway = false;
  Result setAddress(Ipv4Address, int prefix); void clearAddress();
  Result setGateway(std::optional<Ipv4Address>);
  // Originate a packet (src filled in). Returns false + traces a drop if it cannot be sent.
  void sendPacket(Ipv4Packet);              // drop reasons: "no IP address", "no gateway"
};
```
ARP rules: request is broadcast; a device replies only when `targetIp` is the address of the ingress interface; sender is learned from any ARP request addressed to us and from replies; packets waiting on the same next hop share one request; after 2 s without a reply every queued packet is `Dropped` with `"ARP timeout"`. Frames whose destination MAC is neither ours nor broadcast are `Dropped` with `"not for this device"` (happens on flooding). Echo request to a local address → echo reply with the device's default TTL, routed back through the device's normal send path. A packet to one of the device's own addresses is looped back locally (zero delay, no trace on the wire).

- [ ] **Step 1:** Tests (two PCs 10.0.0.1/24 and 10.0.0.2/24 on a switch; a listener on PC1): echo request to .2 yields an echo reply at PC1; trace shows ARP request → ARP reply → echo → reply in that order; ARP tables populated on both; second ping sends no ARP; ping 10.0.0.9 → `"ARP timeout"` drop at t≈2 s; PC without gateway pinging 8.8.8.8 → `"no gateway"`; PC without address → `"no IP address"`; ping own address → reply with no `Sent` trace entries; `setAddress(10.0.0.0,/24)` fails and leaves the old address.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(core): ARP, ICMP echo and PC`.

### Task 5: Router

**Files:** Create `src/core/{router.h,router.cpp}`, `tests/tst_routing.cpp`.

**Interfaces — Produces:**
```cpp
struct Route { Ipv4Network network; Ipv4Address nextHop; Interface* iface = nullptr; bool connected = false; };
class Router : public Device { public:
  IpStack& ip();
  Result setInterfaceAddress(Interface&, Ipv4Address, int prefix);   // error: "<net> overlaps with <ifname>"
  void clearInterfaceAddress(Interface&);
  Result addStaticRoute(Ipv4Network net, Ipv4Address nextHop);       // dup → ok (no-op); null next hop → fail
  bool removeStaticRoute(Ipv4Network net, Ipv4Address nextHop);
  const std::vector<Route>& staticRoutes() const;
  std::vector<Route> routingTable() const;        // connected (up interfaces) + static routes whose next hop resolves, sorted by network
  std::optional<Route> lookup(Ipv4Address dst) const;   // longest prefix; static resolved to {iface, nextHop}
  void sendPacket(Ipv4Packet);                    // originate; src = egress interface address if null
};
```
Interfaces `GigabitEthernet0/0..0/3`, admin down. Forwarding traces `Received` then `Forwarded`. Drop reasons: `"TTL expired"` (+ ICMP TimeExceeded to source, sourced from the ingress interface address), `"no route to host"` (+ DestinationUnreachable). ICMP errors are never generated in response to ICMP errors. A static route is active only if its next hop lies in a connected route of an up interface.

- [ ] **Step 1:** Tests: PC1(10.0.1.10/24, gw .1) — R1 — PC2(10.0.2.10/24, gw .1): echo succeeds, reply TTL at PC1 is 127; interface shut → `"interface down"`/ARP timeout and connected route disappears from `routingTable()`; three routers in a row with static routes: echo end to end succeeds and TTL is 125; longest prefix: 10.0.0.0/8 via A and 10.1.0.0/16 via B → 10.1.2.3 picks B; default route used when nothing else matches; no route → listener at PC1 receives DestinationUnreachable from R1's near address; two routers pointing default routes at each other → TimeExceeded reaches PC1 and simulation goes idle; overlap validation error text; static route with unreachable next hop is absent from `routingTable()`.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(core): router with static routing and ICMP errors`.

### Task 6: Ping and traceroute processes

**Files:** Create `src/core/{processes.h,processes.cpp}`, `tests/tst_processes.cpp`.

**Interfaces — Produces:**
```cpp
struct ProbeResult { enum Status { Reply, Timeout, Unreachable, TtlExpired } status;
  Ipv4Address from; Time rtt = 0; int ttl = 0; int sequence = 0; };
// Host abstraction so processes work on Pc and Router alike:
struct IpHost { IpStack* ip; std::function<void(Ipv4Packet)> send; Simulator* sim; };
IpHost ipHostOf(Device&);          // ip == nullptr for switches
class PingProcess { public:
  PingProcess(IpHost, Ipv4Address target, int count, Time timeout = 2 * kSec);
  ~PingProcess();                  // cancels timers, removes listener
  std::function<void(const ProbeResult&)> onProbe;
  std::function<void(int sent, int received, Time minRtt, Time maxRtt, Time avgRtt)> onFinished;
  void start(); void cancel(); bool finished() const;
};
class TracerouteProcess { public:
  struct Hop { int ttl; std::vector<ProbeResult> probes; };   // 3 probes
  TracerouteProcess(IpHost, Ipv4Address target, int maxHops = 30, Time timeout = 2 * kSec);
  ~TracerouteProcess();
  std::function<void(const Hop&)> onHop;
  std::function<void(bool reached)> onFinished;
  void start(); void cancel(); bool finished() const;
};
```
Each process has its own `Simulator::OwnerId`; matching is by ICMP id (unique per process) + sequence. Ping sends the next request when the previous completes. Traceroute stops after a hop where any probe got `Reply` or `Unreachable`. `cancel()` fires `onFinished` once.

- [ ] **Step 1:** Tests on the 3-router topology: ping → 4 `Reply` results (first may be `Timeout` only if ARP exceeded 2 s — it must not here), `onFinished(4,4,…)`; ping an unassigned on-link address → 4 `Timeout`, finished at ≈8 s; ping a network with no route → `Unreachable` from the router; ping own address → 4 replies, rtt 0; ping broadcast address → 4 timeouts, idle; traceroute → hops are R1, R2, R3 near-side addresses then the target, `reached == true`; traceroute to a black hole → 30 hops of `*`, `reached == false`; **device removed mid-ping** (`topology.removeDevice` of the middle router after the first reply) → remaining probes time out, no crash; **pinging PC removed mid-ping** with the process destroyed first → no crash and no further callbacks.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(core): ping and traceroute processes`.

### Task 7: Diagnostics and persistence

**Files:** Create `src/core/{serializer.h,serializer.cpp}`; modify `topology.{h,cpp}`; create `tests/tst_serializer.cpp`.

**Interfaces — Produces:**
```cpp
struct Diagnostic { int deviceId; QString message; };
std::vector<Diagnostic> Topology::diagnostics() const;
QJsonObject toJson(const Topology&);
Result fromJson(const QJsonObject&, Topology& target);   // builds into a scratch Topology first; on failure target is untouched
```
Diagnostics (exact message templates): `"Gateway <gw> is outside the PC's subnet <net>"`; `"Gateway <gw> does not match any connected router interface"`; `"Duplicate IP address <ip> (also on <host>)"`; `"<ifname> is cabled but administratively down"`; `"<ifname> (<net>) and <peerhost> <peerif> (<peernet>) are in different subnets"` (only when both ends have addresses); `"Switching loop: <hostA> and <hostB> are connected in a ring"` (cycle in the graph of switches, reported once per topology on the lowest-id switch involved).

JSON: `{"version":1,"devices":[{"id","kind":"pc|switch|router","hostname","x","y","gateway"?, "interfaces":[{"name","adminUp","description"?, "address"?, "prefix"?}], "routes"?: [{"network","prefix","nextHop"}]}], "links":[{"a":{"device","interface"},"b":{…}}]}`. Device ids are preserved. Because `fromJson` must fill a caller's topology, `Topology` gains `void swap(Topology&)`.

Load errors (exact text): `"Unsupported file version"`, `"Not a network file"`, `"Duplicate device id <n>"`, `"Link refers to unknown device or interface"`, `"Invalid address in device <hostname>"`.

- [ ] **Step 1:** Tests: round trip of the 3-router topology gives equal JSON on re-save and a working ping after load; each load error case leaves a pre-populated target topology with its original device count; empty object → `"Not a network file"`; each diagnostic fires on a minimal topology and none fire on the healthy 3-router topology.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(core): diagnostics and JSON persistence`.

### Task 8: PC shell

**Files:** Create `src/cli/{CMakeLists.txt,terminalsession.h,pcshell.h,pcshell.cpp}`, `tests/tst_pcshell.cpp`.

**Interfaces — Produces:**
```cpp
class TerminalSession { public:
  virtual ~TerminalSession();
  virtual QString prompt() const = 0;
  virtual void execute(const QString& line) = 0;
  virtual QString complete(const QString& line) { return line; }
  virtual void interrupt() {}
  virtual bool busy() const { return false; }
  std::function<void(const QString&)> onOutput;      // text may contain '\n'
  std::function<void()> onStateChanged;              // prompt or busy changed
  std::function<void()> onClear;
 protected: void out(const QString&);
};
class PcShell : public TerminalSession { public: explicit PcShell(Pc&); };
```
Formats (Windows style, RTT in ms from virtual time, `<1ms` when under 1 ms):
```
Pinging 10.0.2.10 with 32 bytes of data:

Reply from 10.0.2.10: bytes=32 time=6ms TTL=126
Request timed out.
Reply from 10.0.1.1: Destination host unreachable.
Reply from 10.0.1.1: TTL expired in transit.

Ping statistics for 10.0.2.10:
    Packets: Sent = 4, Received = 4, Lost = 0 (0% loss),
```
```
Tracing route to 10.0.4.10 over a maximum of 30 hops:

  1    2 ms    2 ms    2 ms  10.0.1.1
  2     *        *        *     Request timed out.

Trace complete.
```
`ipconfig` prints IPv4 Address, Subnet Mask, Default Gateway (blank values when unset). `arp -a` prints `Internet Address / Physical Address / Type` rows or `No ARP Entries Found.` Bad target → `Ping request could not find host <x>. Please check the name and try again.` Unknown → `'<cmd>' is not recognized as an internal or external command.` `interrupt()` during a ping prints `Control-C` and the statistics. Commands are case-insensitive; empty line prints nothing.

- [ ] **Step 1:** Tests asserting the above output lines for ping success, timeout, unreachable; tracert on the 3-router topology (hop addresses in order, `Trace complete.`); `busy()` true until the simulator runs to idle; interrupt; ipconfig; arp -a before and after a ping; unknown command; `PING 10.0.0.2` works.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(cli): PC command shell`.

### Task 9: IOS console

**Files:** Create `src/cli/{commandtree.h,commandtree.cpp,iossession.h,iossession.cpp}`, `tests/tst_ios.cpp`.

**Interfaces — Produces:**
```cpp
// commandtree.h
struct CommandSpec { QString pattern; QString help; std::function<void(const QStringList& args)> run; };
//  pattern tokens: literal keywords, or placeholders <ip> <mask> <word> <text...> <interface>
struct MatchResult { enum Status { Ok, Invalid, Ambiguous, Incomplete } status;
  int errorColumn = 0;        // column of the first bad token in the input line
  const CommandSpec* spec = nullptr; QStringList args; };
MatchResult matchCommand(const std::vector<CommandSpec>&, const QString& line);
QStringList helpFor(const std::vector<CommandSpec>&, const QString& lineBeforeQuestionMark);  // "  keyword   help" lines
QString completeLine(const std::vector<CommandSpec>&, const QString& line);
std::optional<QString> expandInterfaceName(const QString& typed);  // "g0/0","gi 0/0"→"GigabitEthernet0/0"; "fa0/1"→"FastEthernet0/1"

class IosSession : public TerminalSession { public: explicit IosSession(Device& routerOrSwitch); };
```
`<interface>` consumes one or two tokens (`g0/0` or `gig 0/0`). A keyword prefix matching several keywords at the same position is `Ambiguous`, unless it equals one of them exactly. Error texts: `% Invalid input detected at '^' marker.` preceded by a caret line aligned under the bad token (offset by prompt length), `% Ambiguous command:  "<line>"`, `% Incomplete command.`, `%Invalid interface type and number`, `%Inconsistent address and mask`, `% <net> overlaps with <ifname>`, `Bad mask /<n> for address <ip>` (host is network/broadcast address), `% Not a valid host address`.

Behaviour per spec §4.2. Additional fixed formats:
- `configure terminal` prints `Enter configuration commands, one per line.  End with CNTL/Z.`
- `show ip interface brief` columns: `Interface              IP-Address      OK? Method Status                Protocol`; status `administratively down`/`down`/`up`, protocol `down`/`up`; `unassigned` and method `unset`/`manual`.
- `show ip route`: codes legend line `Codes: C - connected, S - static, * - candidate default`, blank, `Gateway of last resort is <hop> to network 0.0.0.0` or `Gateway of last resort is not set`, blank, then `C    10.0.1.0/24 is directly connected, GigabitEthernet0/0`, `S    10.0.3.0/24 [1/0] via 10.0.2.2`, `S*   0.0.0.0/0 [1/0] via 10.0.2.2`.
- `show running-config`: `hostname`, each interface block (` ip address A M` or ` no ip address`, ` shutdown` when down, ` description`), `ip route` lines, separated by `!`, ending `end`.
- `show arp`: `Protocol  Address          Age (min)  Hardware Addr   Type   Interface`, own addresses with age `-`.
- `show mac address-table`: header block then `   1    00d0.ba00.0001    DYNAMIC     Fa0/1`.
- IOS ping: `Type escape sequence to abort.`, `Sending 5, 100-byte ICMP Echos to <ip>, timeout is 2 seconds:`, then one of `!` `.` `U` per probe on one line, then `Success rate is 80 percent (4/5), round-trip min/avg/max = 1/2/4 ms` (no rtt part at 0 %).
- IOS traceroute: `Tracing the route to <ip>`, lines `  1   10.0.2.2   2 msec  2 msec  2 msec` or `  2   *  *  *`.
- `no shutdown`/`shutdown` print `%LINK-5-CHANGED: Interface <name>, changed state to up|administratively down` and, when protocol state changes, `%LINEPROTO-5-UPDOWN: Line protocol on Interface <name>, changed state to up|down`.
- `hostname` validates `[A-Za-z][A-Za-z0-9_-]{0,62}`; otherwise `% Invalid hostname`.
- Router-only commands on a switch are simply absent from its tree (→ invalid input). Switch `ping` answers `% No IP address configured on this device`.
- Every config change calls `topology.notifyChanged()`.

- [ ] **Step 1:** Tests: full session `en` → `conf t` → `int g0/0` → `ip add 10.0.1.1 255.255.255.0` → `no sh` → `end` leaves the router configured and prompts progress `Router>`, `Router#`, `Router(config)#`, `Router(config-if)#`, `Router#`; `sh ip int br` row content; `ip route 10.0.3.0 255.255.255.0 10.0.2.2` adds, `no ip route …` removes; `ip route 10.0.3.5 255.255.255.0 …` → inconsistent; overlap error; `ip address 10.0.1.0 255.255.255.0` → bad mask; `s` in exec is ambiguous? no — in privileged exec only `show` starts with `s`; use `co` in privileged exec only if two commands match, otherwise test ambiguity with `c` (`configure`, `clear`); caret column for `show ip rxute` is under `rxute`; `show ip` → incomplete; `?` in config mode lists `hostname`, `interface`, `ip`; `sh?`-style prefix help lists `show`; Tab completes `conf` → `configure `; `do sh ip route` in config mode; `hostname R1` changes prompt; `exit` steps one mode back and `end` returns to privileged; ping from router prints `!!!!!` and 100 percent on the 3-router topology after ARP is warm, `.!!!!` on a cold path is accepted by asserting the count line pattern; switch `show mac address-table` after traffic; `show running-config` contains the configured lines.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(cli): IOS-style console for routers and switches`.

### Task 10: Application bridge

**Files:** Create `src/app/{topologycontroller,deviceobject,terminalobject,simulationcontroller}.{h,cpp}`; modify `src/app/main.cpp`, top-level `CMakeLists.txt`; create `tests/tst_bridge.cpp`.

**Interfaces — Produces (QML-facing):**
- Context properties `topology` (`TopologyController`) and `simulation` (`SimulationController`).
- `TopologyController`: properties `devices` (QList<DeviceObject*>, notify), `links` (QVariantList of `{id, a, b, aIf, bIf, aUp, bUp}`), `diagnostics` (QVariantList of `{deviceId, message}`), `fileName`, `dirty`; invokables `int addDevice(QString kind, real x, real y)`, `removeDevice(int)`, `QString connectDevices(int a, int b)` (auto ports; returns error text or ""), `QString setLinkPort(int linkId, int deviceId, QString ifName)`, `removeLink(int)`, `newFile()`, `QString save(QUrl)`, `QString load(QUrl)`, `DeviceObject* device(int)`; signal `revision` bump on every core `onChanged`.
- `DeviceObject`: `id`, `kind` ("pc"/"switch"/"router"), `hostname` (rw; returns via `QString setHostname`), `x`, `y` (rw), `interfaces` (QVariantList of `{name, shortName, mac, ip, prefix, mask, adminUp, operUp, connected, peer, subnetInfo}`), `gateway`, `routes`, `arpTable`, `macTable` (QVariantLists), `terminal`; invokables `QString setAddress(ifName, ip, maskOrPrefix)` (empty ip clears), `setAdminUp(ifName, bool)`, `QString setGateway(text)`, `QString addRoute(network, maskOrPrefix, nextHop)`, `removeRoute(int index)`, `refreshTables()`.
- `TerminalObject`: `prompt`, `busy`, `title`; signals `output(QString)`, `cleared()`; invokables `submit(QString)`, `QString complete(QString)`, `interrupt()`, `QString historyPrev()`, `QString historyNext()`.
- `SimulationController`: `mode` ("realtime"/"simulation"), `playing`, `speed` (0.25–4), `timeText`, `events` (`EventListModel`: roles `traceId, time, device, deviceId, action, kind, summary, reason`), `selectedEvent` (QVariantMap with `layers`: list of `{title, fields:[{name,value}]}`); invokables `play()`, `pause()`, `step()`, `reset()`, `select(int traceId)`; signals `packetMoved(int linkId, int fromDeviceId, QString kind, int traceId)`, `packetDropped(int deviceId, QString reason)`.

Realtime tick: 16 ms timer, `sim.runUntil(now + elapsed × speed, 2000)` — the 2000-event budget keeps the UI alive during a broadcast storm. Simulation mode `step()`: run events until one new trace entry has been produced or the queue is empty (budget 2000). Simulation-mode `play()` steps every `400 ms / speed`. Trace entries are appended to the model in batches per tick.

- [ ] **Step 1:** `tst_bridge.cpp` (QtTest with `QCoreApplication`): add two PCs and a switch through the controller, `connectDevices`, `setAddress` with `"/24"` and with `"255.255.255.0"`, bad address returns non-empty error and leaves `interfaces` unchanged; in simulation mode `submit("ping 10.0.0.2")` then repeated `step()` grows `events` one at a time and emits `packetMoved`; save to a temp file, `newFile()`, load → 3 devices; with a two-cable switch loop, one realtime tick returns (budget) rather than hanging.
- [ ] **Step 2:** BUILD-TEST fail → implement → pass.
- [ ] **Step 3:** Commit `feat(app): QML bridge controllers`.

### Task 11: QML shell, canvas, palette, cabling

**Files:** Create `qml/{Main,Theme,Toolbar,Palette,Canvas,DeviceItem,DeviceIcon,LinkItem}.qml`; modify `CMakeLists.txt` (QML module `NetSim`, `Theme` as singleton via `set_source_files_properties(... QT_QML_SINGLETON_TYPE TRUE)`).

Decisions: `Theme` exposes `bg, surface, surfaceAlt, border, text, textMuted, accent, ok, bad, warn, arp, icmp, icmpError, mono (font family), radius, spacing`, switching on `Application.styleHints.colorScheme`. Canvas is a `Flickable`-free `Item` with a transformed content layer (`scale`, `x`, `y`), pan with background drag, zoom with pinch/Ctrl+wheel between 0.4 and 2.5 anchored at the cursor, dot grid drawn by a `Canvas` element repainted on pan/zoom. Tools: `"select" | "cable" | "pc" | "switch" | "router"` held in `Main.qml`; placing a device returns to select. Cable tool: first click highlights the source, a rubber line follows the cursor, second click calls `topology.connectDevices`; errors show in a transient toast. `LinkItem` draws a line between device centres, link lights 28 px from each end, interface short names and `ip/prefix` labels near the ends; click selects the link, Delete removes it; a selected link shows two port `ComboBox`es (free ports + current). Selection (`selectedDeviceId`, `selectedLinkId`) lives in `Main.qml`.

- [ ] **Step 1:** Implement; build; launch the app binary, place 3 devices and a cable, take a screenshot (`screencapture`) and check it visually.
- [ ] **Step 2:** Commit `feat(ui): canvas, palette and cabling`.

### Task 12: Inspector and terminal

**Files:** Create `qml/{Inspector,ConfigTab,AddressField,TerminalView}.qml`.

Decisions: Inspector is 380 px wide, collapsible, tabs `Config` and `Terminal`/`CLI`. `AddressField` commits on Enter or focus loss, shows the returned error in `Theme.bad` beneath and reverts the text on Esc. Mask field accepts `/24` or dotted. Under each addressed interface: `Network 10.0.1.0/24 · Hosts 10.0.1.1 – 10.0.1.254 · Broadcast 10.0.1.255`. Switch config tab lists only connected ports plus a "show all ports" toggle. `TerminalView`: read-only `TextArea` scrollback (monospace, capped at 2000 lines) with an input row showing `terminal.prompt`; Enter submits (echoing prompt + line), Up/Down history, Tab completion, `?` typed on an IOS console submits help immediately without Enter, Ctrl+C interrupts; input disabled-looking while `busy` but still accepting Ctrl+C. Focus goes to the input when the tab opens.

- [ ] **Step 1:** Implement; build; launch; configure the PC–router–PC lab once via GUI and once via CLI; ping; screenshot.
- [ ] **Step 2:** Commit `feat(ui): device inspector and terminal`.

### Task 13: Simulation dock, packet animation, diagnostics, files

**Files:** Create `qml/{SimulationDock,PacketMarker,DiagnosticsPopup}.qml`; modify `Main.qml`, `Canvas.qml`, `Toolbar.qml`.

Decisions: mode switch is a segmented control in the toolbar. Dock height 240 px, three columns: transport controls + virtual time; event `ListView` (auto-scrolls to newest unless the user scrolled up); header inspector rendering `selectedEvent.layers`. Selecting an event pulses the device on the canvas. `PacketMarker` is created on `packetMoved`, animates from the sending device to the peer over 350 ms (realtime) or `350 / speed` ms (simulation), then destroys itself; at most 200 live markers, extra ones are skipped. `packetDropped` shows a red ✕ over the device for 600 ms. File actions use `QtQuick.Dialogs` `FileDialog` with `*.netsim.json`; errors in a `MessageDialog`; unsaved-changes prompt on New/Open/quit. Keyboard shortcuts per spec §6. Window title `"<file> — NetSim"`.

- [ ] **Step 1:** Implement; build; launch; run a ping in simulation mode, step through ARP → ICMP, inspect headers; build a switch loop and confirm the window stays responsive and the diagnostics badge reports it; save, new, load; screenshots.
- [ ] **Step 2:** Commit `feat(ui): simulation mode, packet animation, diagnostics, save/load`.

### Task 14: End-to-end verification

- [ ] **Step 1:** Clean configure + BUILD-TEST from scratch; all suites pass.
- [ ] **Step 2:** In the running app build the three-router, four-subnet lab from an empty canvas, verify `ping` and `tracert` from PC to PC and `show ip route` on a router; fix anything found.
- [ ] **Step 3:** Add a short `README.md` (build command, feature list, backlog) and commit.
