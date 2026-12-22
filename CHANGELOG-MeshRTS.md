# MeshRTS changelog

MeshRTS is this fork's build of MeshCore-Solo for the Seeed Wio Tracker L1 E-ink (`solo/wio-tracker-l1-eink`,
`-D MESHRTS=1`). It adds offline maps and field tools.

**Version string:** `meshrts-<version>-<commit>`, with `.dirty` added when built from uncommitted changes. The build
stamps it from `solo/wio-tracker-l1-eink/rts_version.py`. Settings > About shows all of it; the boot screen shows the
version.

**Other repos:**
- The map packs, uploader, survival notes and firmware images are in the companion repo `meshcore-maps`.
- Its `DEVICES.md` records what is installed on each device.

Every device runs the same firmware; only the map pack differs.

## v1.2.5 (2026-12-22)

### Front light: hold Up, press Back
- For a front-lit panel switched by GPIO1 (pin 02). Hold the joystick Up, then press Back: the light turns on or off.
  - Works on any screen, also locked or with the screen off. Up and Back do nothing else during it.
  - It sets GPIO1 to Output by itself. If GPIO1 is set to Input or Analog it is left alone and says so.
  - Tools > GPIO > GPIO1 still works and shows the same state.
- Powering off turns the light off first (also at a low-battery shutdown). A restart keeps it as it was.
- Hold Back (SOS, if you turned that on) and Back + 3x Enter (lock) are unchanged.
- Battery: no cost while the light is off. While on it draws whatever the light's resistor allows; there is no timer.

## v1.2.4 (2026-12-07)

### Map: Back to me works after panning
- Back to me (and Left in zoom mode) used to do nothing after a pan: the GPS had gone back to its duty cycle, which
  drops the fix while it sleeps.
  - Now it goes to your current position, or else your last one since boot; the next fix moves the map onto you.
  - With no fix since boot it shows "Waiting for GPS".
- Back to me does not force the GPS back on, so you can pan around while standing still. Reopening the map does.
- Battery: no extra GPS, screen or CPU cost.

## v1.2.3 (2026-12-05)

### The trail survives a reboot
- The live trail is kept in its own file (`/trail.live`), separate from the one you save by hand.
  - Saved every 2 minutes while it grows, and when it pauses or stops. Nothing is written if nothing changed.
  - Restored at boot. If it was recording when the power went, it carries on recording (with a gap for the time
    it was off).
- New setting "Keep trail" (Trail > Settings, also in Settings), ON by default. OFF deletes the kept copy.
- Reset trail also deletes the kept copy.
- New Trail file > "Delete saved trail" (asks first) removes the trail you saved by hand.
- Storage: 8 KB of flash for the kept trail.
- Battery: one 8 KB flash write about every 2 minutes while moving; no GPS or screen cost.

## v1.2.2 (2026-12-05)

### Maps redraw only when something moved
- New setting "Map redraw" (Settings > Map options): On move (default), 5 s, 15 s, 30 s or 60 s.
- It applies to the Home mini map, Tools > Map and the Trail map.
  - On move: the map redraws only when you move about 10 m, or the trail gets a new point or its end moves.
  - A timed option redraws at that interval instead.
- Auto-pause now needs five different GPS fixes in a row away from the spot before it resumes, so indoor GPS jitter
  (or the last fix before the GPS slept) no longer
  un-pauses the trail.
- Battery: no tile re-reads while you stand still, and a paused trail stays paused so the GPS can sleep.

## v1.2.1 (2026-12-04)

### Maps: the trail you walked stands out
- On all three maps (Home mini map, Tools > Map, Trail map) the trail is a solid 3 px line on a white halo, so it
  isn't lost among the roads.
  - Home mini map and Trail map: bold only when tiles are under it; without tiles it is the thin line as before.
  - Tools > Map: solid instead of beaded.
- Pauses in tracking still show as gaps (the Trail map marks them, as before).
- Battery: no change. No extra GPS wakes or redraws; drawing the line twice costs little next to the tile reads.

## v1.2 (2026-12-04)

### Trail map
- Offline map tiles are drawn under Tools > Trail's map view, using the same pack as Tools > Map and the Home mini map.
  - The map snaps to the nearest zoom the pack has.
  - Over tiles, the grid dots are hidden. The scale label and the north arrow sit on white patches.
  - New setting: Trail's hold-Enter menu > Settings > Map tiles ON/OFF, shown on the map view.
- Zoom on the map view: Up zooms in, centred on you (or on the trail's end without a fix), and Down zooms out. Both
  step from the automatic fit, and leaving the Trail screen goes back to the fit. Over tiles, the map can't zoom in past
  the pack's closest zoom.
- Bold markers over tiles:
  - You: a bullseye.
  - Waypoints: a solid diamond with its name on a white label.
  - Tracked contacts and the target flag sit on a white patch.
  - Without tiles, the markers are drawn as before.
- Battery: over tiles the map view redraws every 5 s, recording or not. Each redraw reads about 0.1 s of tiles from
  flash.

### Waypoints
- Quick delete: in Tools > Trail > Waypoints, push the joystick Left on a saved waypoint.
- Delete asks "Delete <name>?" first, with Cancel highlighted. This applies to the quick delete and to Delete in the
  hold-Enter menu.

### Display
- Settings > Display > Full rfsh offers: Off, 5 updates, 10 updates, 20 updates, 30 updates, 45s, 60s, 100s, 120s,
  320s.
  - The "updates" options do a full refresh after that many screen updates, as before. Saved settings keep their
    meaning, and new devices start at 10 updates.
  - The timed options do at most one full refresh in that time. An idle screen never flashes; the first change after
    the time is up gets the full refresh.
  - Screens that redraw every second, such as the compass, still wait at least 5 minutes between full refreshes.

## v1.1, MeshRTS (2026-12-04, `c841154b`)

### Boot screen
- The firmware is renamed from MeshDown to MeshRTS. The version stamp is now `meshrts-<version>-<commit>`, from
  `rts_version.py`.
- The boot screen is an animation:
  - 7 frames, each drawn as one quick e-ink redraw (about 0.4 s).
  - The last frame holds for 1.5 s.
  - The screen does no full refresh during the animation.
- "MeshRTS" is drawn in Segoe Print Bold, with the version and build date under it.
- The art is generated by `solo/wio-tracker-l1-eink/make_splash_art.py` into `ui-core/Pinup.h` (about 8 KB of flash).
- The boot screen limit is 6 s under MESHRTS (`BOOT_SCREEN_MILLIS`), so the animation also plays through on a
  boot-locked device.

### Home
- The "All tools", "All settings" and "All messages" rows on the quick panels are bold, with a line under them.

### Map packs (meshcore-maps `8eca0ec`)
- Each device has its own pack: `out/<owner>/tiles_<owner>_v<N>.mcmt`, with `rts-<owner>` as the name in the pack
  header.
- `uploader/upload_tiles.py --force` resends a pack whose map data is already on the device, such as a renamed pack.
- `DEVICES.md` lists, for each device, the firmware, pack, upload date and settings changed.
- `tools/select_brandon.py` and `tools/build_brandon_pack.ps1` build a second area's pack from the shared base map.
  They swap the zoom-14 detail for that area and estimate whether it fits.

## v1.0, MeshDown (2026-12-04, `a392db7f`)
- First versioned build: the version stamp became `meshdown-<version>-<commit>`.
- The boot screen showed a still pin-up silhouette beside "meshdown" in the wordmark lettering. That lettering gained
  the letters n, w and t.

## Before v1.0: development builds

These builds had no version stamp. The images were named `..._NEXT.uf2` in meshcore-maps.

### 2026-12-03: field tools
- Sun & Moon page in Clock tools (`45cd34cc`, `c596e064`):
  - sunrise and sunset, first and last light, day length, solar noon
  - moon phase, moonrise and moonset
  - Left/Right switches between Today and Tomorrow
- Tile map (`c596e064`):
  - equal pan steps
  - "Go to...": a waypoint picker with a distance and direction readout
  - "Stop going"
- Home Map page (`c59f380d`, `7b0c955b`):
  - offline tiles behind the mini map
  - Enter opens the tile map, or the Trail map when there is no pack
  - a "you" marker
- Notes reader in Tools > System > Notes, with notes uploaded over USB (`b77108d4`). The survival notes are in
  meshcore-maps.
- The Home Tools panel keeps the 5 most recent tools (`7b0c955b`).
- Keyboard: QWERTY letter grid with the digits on top, and the cursor starts on q (`177a0d9e`, `d99d387c`).

### 2026-12-03: hardware bring-up, compass, overlays, smaller packs
- QSPI fixes (`848412b5`, `451630ee`):
  - the flash is woken on its bare pins before its status is read
  - reads and writes go through an aligned bounce buffer
  - new command `CMD_MAP_TILES CHECK`, an on-device map check
- Live GPS compass, and a cap on map pack size (`22fba3e1`).
- Tile map overlays: trail, route, waypoints and target. The hold-Enter menu has Back to me, Mark here and Overlays
  (`97d45eaf`).
- Map pack format v2: a context-model strip codec, about half the size of LZ4 (`ea3a3a6b`). The map check pets the
  watchdog for each tile (`57ddec60`).

### 2026-11-23: offline maps
- Tools > Map: offline raster tiles from a pack on the QSPI flash (`cfb86572`, `FEAT_TILE_MAP`).
- Map packs are uploaded over USB with `CMD_MAP_TILES` (0x7C) (`ca9551da`).
- A failed QSPI mount no longer formats the chip (MeshCore #3441).
- The QSPI flash is powered off between accesses (`QSPI_POWER_SAVE`, nRF52840 anomaly 122) (`76cfe763`).
- Storage and map fixes (`4860264e`):
  - the flash is woken before it's detected
  - opening a map takes 71 flash reads instead of 3,390
  - GPS stays live on the map for 3 minutes after a key press
  - contacts and channels are not saved while the QSPI chip is detached
