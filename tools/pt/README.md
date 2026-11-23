# Packet Tracer catalog generator

Packet Tracer keeps its device definitions in its binary, so NetSim learns Packet Tracer's
model and module layouts (port order, port types, slots, port names) from saved files.
`extract_catalog.py` writes them to `src/core/ptcatalog_generated.cpp`, which is committed.
Packet Tracer files and their decoded XML are never committed: keep them outside the
repository. There is one written exception: the template library in `resources/pt-library/`,
which holds only files written by `--pkt-library-build` (below), and `examples/*.pkt`, which
NetSim itself wrote. Every `./bt.sh` checks that each of them passes the privacy gate.

1. Decode the template library (below) into a scratch directory with the app's developer
   option. Its facts come first: naming rules, built-in names, slot layouts, module port names,
   module fits, and each model's default modules, taken from the device NetSim copies when it
   creates the model (design §2). `base.pkt` decodes to `base.xml`, which the generator skips.

   ```sh
   APP=build/dev/apppackettracer.app/Contents/MacOS/apppackettracer
   mkdir -p build/pt-rounds/library-xml
   for f in resources/pt-library/*.pkt; do
       "$APP" --pkt-decode "$f" "build/pt-rounds/library-xml/$(basename "$f" .pkt).xml"; done
   ```

2. Decode the other files into scratch directories (read-only sources, never into the
   repository): Packet Tracer's bundled samples and any files of your own into one, its
   `.ptd` templates into another. They keep every fact the library does not show, such as
   modules and models only ever seen in imported labs or in Packet Tracer's templates
   (NM-ESW-161, the IoT things), so opened labs keep working:

   ```sh
   PT="/Applications/Cisco Packet Tracer 9.0.1/Cisco Packet Tracer 9.0.1.app/Contents"
   SAMPLES="$PWD/build/pt-rounds/samples" && mkdir -p "$SAMPLES"
   PTD="$PWD/build/pt-rounds/ptd-xml" && mkdir -p "$PTD"
   n=0; find "$PT/saves" -name '*.pk[at]' -print0 | while IFS= read -r -d '' f; do
       n=$((n+1)); "$APP" --pkt-decode "$f" "$SAMPLES/s$n.xml"; done
   for f in "$PT"/templates/*.ptd; do
       "$APP" --pkt-decode "$f" "$PTD/t-$(basename "$f" .ptd | tr ' ' _).xml"; done
   ```

3. Generate the catalog from the library and every samples directory (a summary of models
   whose names are incomplete goes to stderr):

   ```sh
   python3 tools/pt/extract_catalog.py --library build/pt-rounds/library-xml "$SAMPLES" "$PTD" \
       > src/core/ptcatalog_generated.cpp
   ```

4. Check the names against every version 9 file in the samples directory. The path must be
   absolute, because the tests run in `build/dev`:

   ```sh
   PKT_SAMPLES_DIR="$SAMPLES" ./bt.sh -R ptcatalog
   ```

The output is sorted, so running the generator again over the same files gives no diff.

## Checking saved files against real ones

Saving a Packet Tracer file back is tested on real files, outside the normal test run (the
tests skip without their variable; files are never committed):

```sh
# every decoded version 9 file in the directory: an unedited save changes nothing
# (idempotentOnSamples), and a save after a rename, move, readdress and removed cable
# re-imports with exactly those edits (roundTripOnSamples)
PKT_SAMPLES_DIR="$SAMPLES" ./bt.sh -R pktexport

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

## The template library

NetSim saves new devices, modules and new networks by copying them from Packet Tracer files
made by the developer: the raw sources `Network Devices.pkt`, `End Devices.pkt`, `modules.pkt`,
`missing_devices.pkt` and `1841.pkt` in `~/Desktop/NetSim Packet Tracer check/`. They hold
personal data (recently opened files, logon times), so they are never committed or shipped,
and are never modified. What ships is the stripped copy in `resources/pt-library/`, under the
same names, plus `base.pkt`, the blank document new networks start from (made from
`missing_devices.pkt`: only its location tree, its home rack and that rack's Power Distribution
Device stay).

1. Stage exactly the named sources (never the folder's other files, such as lab copies):

   ```sh
   mkdir -p build/pt-library-src
   for f in "Network Devices" "End Devices" modules missing_devices 1841; do
       cp "$HOME/Desktop/NetSim Packet Tracer check/$f.pkt" build/pt-library-src/; done
   ```

2. Build the library. Every `.pkt` directly in the source folder is stripped; nothing is
   written unless every result passes the privacy gate and `base.pkt` is consistent:

   ```sh
   APP=build/dev/apppackettracer.app/Contents/MacOS/apppackettracer
   NETSIM_PRIVATE_STRINGS="$PWD/build/private-strings.txt" \
       $APP --pkt-library-build build/pt-library-src resources/pt-library --base missing_devices.pkt
   ```

3. Run `./bt.sh` (the privacy test `pktcheck` and the base test `pktlibrary` must pass), then
   commit `resources/pt-library/` by file name.

4. Decode the new library files and regenerate the catalog with `--library` (see the first
   section), so the catalog offers what the library can save.

The output is the same byte for byte when the sources are unchanged, so an unchanged library
gives no diff.

**The deny-list.** `build/private-strings.txt` (gitignored with `build/`) lists strings that
must never appear in a shipped file, one per line (blank lines and lines starting with `#` are
skipped): the developer's name, the OneDrive tenant and school folder names exactly as they
appear in the raw sources' recently opened files. `./bt.sh` passes it to the tests through
`NETSIM_PRIVATE_STRINGS` when the file exists; `--pkt-library-build` reads the same variable.
Never copy its contents into a tracked file, a commit message or a report.
