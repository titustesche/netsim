# Device sidebar: categories and a flyout

Date: 2026-11-16. Small change; decisions marked **(user)** were made by the user, the rest are the designer's calls, shown to and accepted by the user.

## Why

The left rail mixes tools, single devices and three model dropdowns (the ▾ on switch, layer 3 switch and router; another ▾ on the cable button). Some device kinds are a tile, others hide a menu behind a small arrow, and the catalog now has 26 models (one to one with Packet Tracer). Choosing a device should be obvious and scale with the catalog.

## Design

- **(user)** The rail shows **categories** by default: End devices, Routers, Switches, Layer 3 switches, Hubs, Wireless, Connections. Select and Pan stay above them; Box and Text stay below.
- **(user)** Clicking a category opens a **second sidebar (flyout)** beside the rail listing that category's models: icon, name and one-line description. Clicking a model starts placing it (as today); dragging it drops it on the canvas.
- The flyout **overlays** the canvas (the view does not jump), **stays open while placing** so several devices can be placed in a row, and closes on Esc, on clicking the same category again, or on choosing another tool (Select, Pan, Box, Text).
- A category tile shows the icon of the model last used from it.
- **Connections** is a category like the others, replacing the cable button's ▾: Automatic, Copper straight-through, Copper crossover, Fibre, Serial. `C` still starts the automatic cable.
- Placeholder devices (cloud, IoT, … imported from Packet Tracer) are not offered; they stay import-only until devices can be added to Packet Tracer files (phase 2 of the export work).
- Categories come from the catalog's families (`TopologyController::catalog()`), so new models appear without QML changes.

## Approaches

One sensible way: a flyout panel inside `DevicePalette.qml` replacing the `Popup` chooser. Alternatives considered and rejected: keeping dropdowns but making them larger (still hides models, still two kinds of tile); a single long scrolling list of all 26 models (no grouping, poor at phone-width-like small windows).

## Left to the builder

Exact widths, animation (if any), the category icons, keyboard navigation inside the flyout, and how the flyout behaves when the window is too short for the list (scrolls).

## Order

Built after the phase-1 Packet Tracer export work has passed its final review, as its own change.
