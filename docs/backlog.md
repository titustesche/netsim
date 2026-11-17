# NetSim backlog

Items the user wants later, not scheduled into a step yet. Newest first.

- **Device power switch (2026-11-17).** Turn a device off and on like Packet Tracer's power button, with Packet Tracer's behaviour: modules can only be changed while the device is off, and switching it back on loses an unsaved running config (startup config needed, phase 3). Until then, a module change in NetSim keeps the config (see `docs/superpowers/specs/2026-11-17-phase2-twoway-design.md`, principle table and Risks).
- **Custom device templates (later phase, 2026-11-17).** Create and import predefined devices, like Packet Tracer's "Custom Made Devices"; the device catalog would then be built at runtime from the template library folder.
- **Phase 3: every Packet Tracer device and setting.** Includes routing protocols (RIP, OSPF), probably `.pka` activities, and the devices and modules NetSim does not offer yet (see the template analysis, §1.5).
