# NetSim backlog

Items the user wants later. Newest first, except the "Next up" section, which comes before everything else.

## Next up (user priority, 2026-12-08; scope rulings 2026-12-15)

Right after phase 2 step 2 is closed (STOP 5 and the clean-up of its review notes) and before step 3 (drawings). Rule for scope (user, 2026-12-15): always as close to reality as possible, no reduced subsets.

1. **Routing protocols: RIP and OSPF (moved up from phase 3).** NetSim simulates RIP and OSPF the way Packet Tracer does: `router rip` / `router ospf` configuration in the IOS CLI and config tabs, route exchange between routers, learned routes in `show ip route`, and both read from and written to `.pkt` files. Includes multi-area OSPF. Needs broadcast and multicast delivery first (RIPv1 broadcasts; RIPv2 uses 224.0.0.9, OSPF 224.0.0.5/6), which also fixes the broadcast ping item below.
2. **More packet tracing detail, like Packet Tracer's PDU window (2026-11-27).** The user wants Packet Tracer's "PDU Information at Device" view for a packet in Simulation mode: an **OSI Model** tab with In Layers / Out Layers (Layer 1–7, the active layers filled in, e.g. "Layer 2: IEEE 802.3 Header 0090.0C34.1F01 >> 0180.C200.0000 LLC STP BPDU", "Layer 1: Port(s): FastEthernet0/3 FastEthernet0/2 FastEthernet0/1"), a numbered explanation list ("1. FastEthernet0/3 sends out the frame."), Previous/Next Layer buttons; and an **Inbound/Outbound PDU Details** tab drawing each header as a field diagram (Ethernet 802.3: preamble, dest/src MAC, length, FCS; LLC: DSAP/SSAP/control; STP BPDU: protocol id, version, type, flags, root id, root path cost, bridge id, port id, message age, max age, hello time, forward delay). Example from the user: an STP BPDU sent by Switch1. Screenshots: `docs/backlog-images/pt-pdu-osi-model.png`, `docs/backlog-images/pt-pdu-details.png`. Includes spanning tree (STP): NetSim has none yet, Packet Tracer switches run it by default, and the user's example packet is an STP BPDU.

## Later

- **Pings to a broadcast address time out (2026-11-27).** Reported by the user: pinging a broadcast address (e.g. a subnet's x.x.x.255) gets no replies in NetSim. Expected as in Packet Tracer / real IOS: hosts on the subnet answer (routers reply from each interface that receives it; check what PT's PCs and routers actually do before fixing).
- **Custom device templates (later phase, 2026-11-17).** Create and import predefined devices, like Packet Tracer's "Custom Made Devices"; the device catalog would then be built at runtime from the template library folder.
- **Phase 3: every Packet Tracer device and setting.** Includes other routing protocols (EIGRP, BGP, ...), probably `.pka` activities, and the devices and modules NetSim does not offer yet (see the template analysis, §1.5).
- **Startup config and device power switch (moved to the back, user 2026-12-15).** `copy running-config startup-config`, `write memory`, `reload`, and turn a device off and on like Packet Tracer's power button, with Packet Tracer's behaviour: modules can only be changed while the device is off, and switching it back on loses an unsaved running config (startup config needed, phase 3). Until then, a module change in NetSim keeps the config (see `docs/superpowers/specs/2026-11-17-phase2-twoway-design.md`, principle table and Risks).
