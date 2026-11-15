# Packet Tracer catalog generator

Packet Tracer keeps its device definitions in its binary, so NetSim learns Packet Tracer's
model and module layouts (port order, port types, slots, port names) from saved files.
`extract_catalog.py` writes them to `src/core/ptcatalog_generated.cpp`, which is committed.
Packet Tracer files and their decoded XML are never committed: keep them outside the
repository.

1. Decode the files into a scratch directory with the app's developer option (Packet
   Tracer's bundled samples, its `.ptd` templates and any files of your own):

   ```sh
   PT="/Applications/Cisco Packet Tracer 9.0.1/Cisco Packet Tracer 9.0.1.app/Contents"
   APP=build/dev/apppackettracer.app/Contents/MacOS/apppackettracer
   OUT=/tmp/pt-xml && mkdir -p "$OUT"
   n=0; find "$PT/saves" -name '*.pk[at]' -print0 | while IFS= read -r -d '' f; do
       n=$((n+1)); "$APP" --pkt-decode "$f" "$OUT/s$n.xml"; done
   for f in "$PT"/templates/*.ptd; do
       "$APP" --pkt-decode "$f" "$OUT/t-$(basename "$f" .ptd | tr ' ' _).xml"; done
   ```

2. Generate the catalog (a summary of models whose names are incomplete goes to stderr):

   ```sh
   python3 tools/pt/extract_catalog.py "$OUT" > src/core/ptcatalog_generated.cpp
   ```

3. Check the names against every version 9 file in the directory:

   ```sh
   PKT_SAMPLES_DIR="$OUT" ./bt.sh -R ptcatalog
   ```

The output is sorted, so running the generator again over the same files gives no diff.

## Checking saved files against real ones

Saving a Packet Tracer file back is tested on real files, outside the normal test run (the
tests skip without their variable; files are never committed):

```sh
# every decoded version 9 file in the directory: an unedited save changes nothing
# (idempotentOnSamples), and a save after a rename, move, readdress and removed cable
# re-imports with exactly those edits (roundTripOnSamples)
PKT_SAMPLES_DIR="$OUT" ./bt.sh -R pktexport

# the same two checks on one file (.pkt or decoded XML), plus the router-edit and
# cable/device-removal checks
PKT_SAMPLE="$HOME/Desktop/lab.pkt" ./bt.sh -R pktexport
```

`PKT_SAMPLE=... build/dev/tests/tst_pktexport userFile` prints the edits it made.

To compare NetSim's file with what Packet Tracer makes of it, open the NetSim file in Packet
Tracer, *Save As* a copy, and diff the two (`0` = identical, `1` = differences, listed one per line):

```sh
APP=build/dev/apppackettracer.app/Contents/MacOS/apppackettracer
$APP --pkt-diff saved-by-netsim.pkt saved-by-packettracer.pkt
```

Differences outside runtime fields (`*_MEM_ADDR`, `STARTTIME`, `MEM_ADDR`, `DEV_ADDR`,
`COMMAND_LOGS`) point to something the writer should have kept or written differently.

`prepareRoundOne` writes test files for such a round: with `PKT_ROUND1_OUT` (a directory),
`PKT_REFERENCE` (a file saved unedited) and `PKT_AB11` (a file with PCs, a router with extra
configuration, switches and cables), it saves the unedited copy and an edited copy (a PC
renamed and moved, a router interface readdressed, a cable retyped, a cable removed, a switch
deleted) and lists the edits in `README.txt`.

`prepareRoundTwo` does the same for VLANs, a trunk, router-on-a-stick subinterfaces, a DHCP pool,
a computer switched to DHCP and a re-cabled computer on one lab file (`PKT_ROUND2_OUT`, `PKT_AB11`).
