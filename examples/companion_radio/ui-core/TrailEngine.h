#pragma once
// GPS trail: the RAM TrailStore plus its background sampling (runs while the
// trail is active, independent of which screen is shown), auto-pause, the
// pre-shutdown auto-save, and the recording actions both frontends use
// (start/stop, reset, save/load of the one saved trail in /trail).

#include "../Trail.h"
#include "../GeoUtils.h"
#include "CourseEngine.h"

class TrailEngine {
public:
  void begin(NodePrefs* prefs, const CourseEngine* course) { _prefs = prefs; _course = course; restoreLive(); }

  // Skips silently if no GPS fix; the min-delta gate inside addPoint() avoids
  // near-stationary spam.
  void loop() {
    keepTick();
    if (!_trail.isActive()) { _pause_has_ref = false; _far_fixes = 0; }   // fresh ref on next start
    if (!_trail.isActive() || _prefs == NULL
        || (int32_t)(millis() - _next_sample_ms) < 0) return;
    _next_sample_ms = millis() + (uint32_t)TrailStore::SAMPLING_SECS * 1000UL;
    int32_t la, lo;
    if (!_course->currentLocation(la, lo)) return;
#ifdef TRAIL_FIXED_MIN_DELTA_M   // no point spacing setting: a fixed GPS-jitter gate (the L2)
    uint16_t md = TRAIL_FIXED_MIN_DELTA_M;
#else
    uint16_t md = TrailStore::minDeltaMeters(_prefs->trail_min_delta_idx, _prefs->units_imperial);
#endif
    // Auto-pause: freeze the trail once the device has stayed within
    // TRAIL_AUTOPAUSE_MOVE_M of one spot for the configured delay; resume on
    // the next real move. Its own coarse gate (not the trail min-delta) so
    // GPS jitter while parked doesn't keep the idle timer alive.
    uint16_t ap = NodePrefs::trailAutoPauseSecs(_prefs->trail_autopause_idx);
    if (ap > 0) {
      uint32_t now = millis();
      float moved = _pause_has_ref
          ? geo::haversineKm(_pause_ref_lat, _pause_ref_lon, la, lo) * 1000.0f
          : 1e9f;
      const bool far = !_pause_has_ref || moved >= (float)NodePrefs::TRAIL_AUTOPAUSE_MOVE_M;
      // Paused: it takes RESUME_FIXES different fixes in a row past the range to resume. A stray one is GPS
      // jitter, and a fix that stays the same is the last one before the GPS slept (it keeps reporting it).
      if (!far || !_trail.isPaused()) _far_fixes = 0;
      else if (_far_fixes == 0 || la != _far_lat || lo != _far_lon) { if (_far_fixes < RESUME_FIXES) _far_fixes++; }
      _far_lat = la; _far_lon = lo;
      if (far && (!_trail.isPaused() || _far_fixes >= RESUME_FIXES)) {
        _far_fixes = 0;
        _pause_ref_lat = la; _pause_ref_lon = lo;
        _pause_has_ref = true;
        _last_move_ms  = now;
        if (_trail.isPaused()) _trail.setPaused(false);
      } else if (!_trail.isPaused() && (now - _last_move_ms) >= (uint32_t)ap * 1000UL) {
        _trail.setPaused(true);
      }
    } else if (_trail.isPaused()) {
      _trail.setPaused(false);   // feature turned off → resume
    }
    int16_t alt = TRAIL_ALT_NONE;
    _course->currentAltitude(alt);
    if (!_trail.isPaused())
      _trail.addPoint(la, lo, (uint32_t)rtc_clock.getCurrentTime(), md, alt);
  }

  // True while a trail is recording and not auto-paused (needs live GPS).
  bool isRecording() const { return _trail.isActive() && !_trail.isPaused(); }

  // Auto-save the live trail before power-off when the user enabled it
  // (Tools › Trail › Settings › Auto-save). This covers the low-battery
  // auto-shutdown, which otherwise loses the whole route. Overwrites /trail
  // (same file as the manual Trail › Save); guarded on count()>0 so an empty
  // trail can't wipe a previously saved one.
  void onShutdown() {
    keepSave();   // the kept copy, if there are changes
    if (!_prefs || !_prefs->trail_autosave_lowbatt || _trail.count() == 0) return;
    save();
  }

  TrailStore& store() { return _trail; }

  // ── Actions ────────────────────────────────────────────────────────────────
  enum FileResult : uint8_t { FILE_OK, FILE_NO_FS, FILE_MISSING, FILE_FAILED };
  static constexpr const char* TRAIL_FILE = "/trail";
  static constexpr const char* TRAIL_TMP  = "/trail.tmp";

  bool isActive() const { return _trail.isActive(); }
  void setActive(bool on) { _trail.setActive(on); }
  void reset() { _trail.setActive(false); _trail.clear(); removeLive(); }

  FileResult save() { return writeFile(TRAIL_FILE, TRAIL_TMP); }
  // Delete the manual saved trail (/trail); the live one is untouched.
  void deleteSaved() {
    DataStore* ds = the_mesh.getDataStore();
    if (ds) ds->removeFile(TRAIL_FILE);
  }
  FileResult load() { return load(TRAIL_FILE); }
  FileResult load(const char* path) {
    DataStore* ds = the_mesh.getDataStore();
    if (!ds) return FILE_NO_FS;
    File f = ds->openRead(path);
    if (!f) return FILE_MISSING;
    bool ok = _trail.readFrom(f);
    f.close();
    return ok ? FILE_OK : FILE_FAILED;
  }
  static bool savedExists() {
    DataStore* ds = the_mesh.getDataStore();
    if (!ds) return false;
    File f = ds->openRead(TRAIL_FILE);
    bool ok = (bool)f;
    if (f) f.close();
    return ok;
  }

private:
  // Through a temp file: a write cut short (flash full, power lost mid-save)
  // keeps the previous file instead of leaving a torn one.
  FileResult writeFile(const char* path, const char* tmp) {
    DataStore* ds = the_mesh.getDataStore();
    if (!ds) return FILE_NO_FS;
    File f = ds->openWrite(tmp);
    if (!f) return FILE_FAILED;
    bool ok = _trail.writeTo(f);
    f.close();
    if (ok) ok = ds->commitFile(tmp, path);
    else ds->removeFile(tmp);
    return ok ? FILE_OK : FILE_FAILED;
  }

  // ── Kept live trail (/trail.live): survives a reboot ──────────────────────
  // The file holds the points and the banked time; REC_FILE (empty) is there while
  // recording, so a trail recording when the power went comes back recording (it
  // starts with a gap, as after any stop). Written only on start/stop. Off on
  // boards with a big trail (the L2 keeps its own journal on the card).
  static constexpr const char* LIVE_FILE = "/trail.live";
  static constexpr const char* LIVE_TMP  = "/trail.live.tmp";
  static constexpr const char* REC_FILE  = "/trail.rec";
  static const uint32_t KEEP_EVERY_MS = 120000UL;

  bool keepOn() const { return TrailStore::CAPACITY <= 1024 && _prefs && _prefs->trail_keep; }
  bool keepChanged() const { return _trail.seq() != _keep_seq || _trail.gen() != _keep_gen; }
  void keepMark() { _keep_seq = _trail.seq(); _keep_gen = _trail.gen(); _keep_ms = millis(); }

  void removeLive() {
    DataStore* ds = the_mesh.getDataStore();
    if (ds && _live_on_disk) ds->removeFile(LIVE_FILE);
    _live_on_disk = false;
    markRecording(false);
    keepMark();
  }

  void markRecording(bool on) {
    DataStore* ds = the_mesh.getDataStore();
    if (!ds || on == _rec_on_disk) return;
    if (on) { File f = ds->openWrite(REC_FILE); if (f) { f.close(); _rec_on_disk = true; } }
    else    { ds->removeFile(REC_FILE); _rec_on_disk = false; }
  }

  // Write /trail.live if the trail changed since the last write; never an empty one.
  void keepSave() {
    if (!keepOn() || _trail.count() == 0 || !keepChanged()) return;
    if (writeFile(LIVE_FILE, LIVE_TMP) == FILE_OK) _live_on_disk = true;
    keepMark();   // after the write: writeTo() flushes the pending point (seq moves)
  }

  // Cheap: a few compares per call; the file is only written on a real change.
  void keepTick() {
    if (!_prefs) return;
    if (!keepOn()) {   // turned off: the kept copy goes
      if (_live_on_disk) removeLive();
      return;
    }
    const bool act = _trail.isActive(), pau = _trail.isPaused();
    if (act != _keep_was_active) markRecording(act);
    const bool settled = (_keep_was_active && !act) || (act && pau && !_keep_was_paused);   // stopped, or just auto-paused
    _keep_was_active = act; _keep_was_paused = pau;
    if (settled) { keepSave(); return; }
    if (act && !pau && (uint32_t)(millis() - _keep_ms) >= KEEP_EVERY_MS) keepSave();
  }

  // At boot (the DataStore is up): bring the kept trail back into an empty one.
  void restoreLive() {
    DataStore* ds = the_mesh.getDataStore();
    if (!ds || !_prefs) return;
    { File r = ds->openRead(REC_FILE); if (r) { r.close(); _rec_on_disk = true; } }
    File f = ds->openRead(LIVE_FILE);
    if (!f) { markRecording(false); keepMark(); return; }
    f.close();
    _live_on_disk = true;
    if (!keepOn()) { removeLive(); return; }
    if (_trail.count() == 0 && load(LIVE_FILE) != FILE_OK) { removeLive(); return; }
    if (_rec_on_disk) { _trail.setActive(true); _keep_was_active = true; }   // it was recording: carry on
    keepMark();
  }

  NodePrefs*          _prefs  = nullptr;
  const CourseEngine* _course = nullptr;
  TrailStore _trail;
  uint32_t _next_sample_ms = 0;
  // Auto-pause: _pause_ref is the last position the device was considered
  // "at"; if it doesn't move beyond TRAIL_AUTOPAUSE_MOVE_M for the configured
  // delay, the trail is auto-paused.
  int32_t  _pause_ref_lat = 0, _pause_ref_lon = 0;
  bool     _pause_has_ref = false;
  static const uint8_t RESUME_FIXES = 5;
  uint8_t  _far_fixes     = 0;   // paused: different fixes in a row past TRAIL_AUTOPAUSE_MOVE_M
  int32_t  _far_lat = 0, _far_lon = 0;   // the last of them
  uint32_t _last_move_ms = 0;
  uint32_t _keep_seq = 0, _keep_gen = 0, _keep_ms = 0;   // the trail as /trail.live last had it
  bool     _keep_was_active = false, _keep_was_paused = false;
  bool     _live_on_disk = false, _rec_on_disk = false;
};
