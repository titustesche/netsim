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
