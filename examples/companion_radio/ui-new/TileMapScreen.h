#pragma once
// Tools › Map (FEAT_TILE_MAP): offline raster map from the tile pack on the QSPI flash (/maps/tiles.mcmt,
// ui-core/TileMap.h), with you, your contacts and a scale bar on top. Included by UITask.cpp.
//
// Keys -- MOVE mode (the default): up/down/left/right move half a screen; Enter switches to ZOOM mode.
//         ZOOM mode: up zooms in, down zooms out, left jumps back to you; Enter returns to MOVE.
//         Hold Enter: a menu -- Back to me, Mark here (a waypoint at the cross in the centre, or where
//         you are while the map follows you), Overlays on/off, Go to... (pick a saved waypoint as the Locator
//         target; with a fix, the top left then reads "0.8mi NE" to it), Stop going. Back leaves the map.
// Each part of the screen shows the most detailed tile the pack has there; past it, tiles are magnified
// (up to MAX_MAGNIFY zoom levels). The corner shows the zoom ("z13"), "<11" when the tile under the centre
// is a magnified zoom 11 one, and brackets ("[z13]") while the joystick is in ZOOM mode.
//
// Overlays (the menu turns them off): the route followed (a thick cased line, a square at its start, the flag
// at its end), the trail (beaded), saved waypoints (hollow diamonds, named from zoom LABEL_Z where the name
// has room), the Locator target (the flag) and, when where you're headed is off the screen, an arrow on
// the edge with its distance. Lines are clipped to the screen and drawn black over a white halo.
//
// Memory: the two 1 KB strip buffers are taken from the heap only while a frame is drawn, and the pack
// file is open only while the map is the current screen (closed by onHide()).

#include "../ui-core/TileMap.h"
#include "../ui-core/MapRedraw.h"
#include "PopupMenu.h"
#include <math.h>

class TileMapScreen : public UIScreen {
public:
  static constexpr const char* PATH = "/maps/tiles.mcmt";
  static const int MAX_MAGNIFY = 2;
  static const int MAX_PINS = 24;
  static const int LABEL_Z = 13;     // waypoint names from this zoom in
  static const int ROUTE_OV_PX = 6;  // the route's overview points further apart than this: its file's points

  explicit TileMapScreen(UITask* task) : _task(task) {}

  // GPS stays on (not duty-cycled) while the map follows you from opening, for 3 minutes after the last key
  // (UITask). A pan ends that until the map is opened again: Back to me follows on the duty-cycled fixes.
  bool wantsLiveGps() const { return _pack.ok() && _follow && _live_gps && millis() - _last_key_ms < 180000UL; }

  // The "you" marker: a square ring and dot on a white halo (also used by the Home map page).
  static void drawYou(DisplayDriver& d, int x, int y) {
    d.setColor(UIColor::window_bkg); d.fillRect(x - 6, y - 6, 13, 13);
    d.setColor(UIColor::primary_txt);
    d.drawRect(x - 5, y - 5, 11, 11); d.drawRect(x - 4, y - 4, 9, 9);   // a square ring: crisp on 1-bit
    d.fillRect(x - 1, y - 1, 3, 3);
  }

  void onShow() override {
    _last_key_ms = millis();
    _zoom_mode = false;
    _menu.active = false; _goto = false;
    _error = 0;
    openPack();
    _follow = true; _live_gps = true;
    if (_pack.ok()) centreStart();
  }

  // Called by UITask::setCurrScreen when another screen takes over.
  void onHide() { closePack(); }

  bool handleInput(char c) override {
    _last_key_ms = millis();
    if (_menu.active) {
      const PopupMenu::Result r = _menu.handleInput(c);
      const int i = _menu.selectedIndex();
      if (_goto) {   // the waypoint picker: Enter sets the target, Back returns to the menu
        if (r == PopupMenu::SELECTED && i < _gn) {
          const Waypoint& w = _task->waypoints().at(_gi[i]);
          _task->setTargetNow(0, nullptr, w.lat_1e6, w.lon_1e6, w.label);
          _goto = false;
        } else if (r == PopupMenu::CANCELLED) { _goto = false; openMenu(); }
        return true;
      }
      if (r == PopupMenu::VALUE_NEXT || (i == 2 && (c == KEY_LEFT || c == KEY_RIGHT))) {
        _overlays = !_overlays;
        openMenu();
      } else if (r == PopupMenu::SELECTED) {
        if (i == 0) followMe();
        else if (i == 1) markHere();
        else if (i == 3) openGoto();
        else if (i == 4) { _task->clearTarget(); the_mesh.savePrefs(); _task->showAlert("Target cleared", 1200); }
      }
      return true;
    }
    if (c == KEY_CANCEL) { _task->leaveTool(); return true; }
    if (!_pack.ok()) return false;
    const int w = _w > 0 ? _w : 250, h = _h > 0 ? _h : 122;
    if (c == KEY_ENTER) { _zoom_mode = !_zoom_mode; return true; }
    if (c == KEY_CONTEXT_MENU) { _menu.active = false; _goto = false; openMenu(); return true; }
    if (_zoom_mode) {
      if (c == KEY_UP)   { zoom(+1); return true; }
      if (c == KEY_DOWN) { zoom(-1); return true; }
      if (c == KEY_LEFT) { followMe(); return true; }
      return false;
    }
    // One step is the same distance every way: half the shorter side, so left/right don't jump twice as far
    // as up/down on the wide panel.
    const int step = (w < h ? w : h) / 2;
    switch ((uint8_t)c) {
      case KEY_UP:    _view.pan(0, -step); break;
      case KEY_DOWN:  _view.pan(0, step);  break;
      case KEY_LEFT:  _view.pan(-step, 0); break;
      case KEY_RIGHT: _view.pan(step, 0);  break;
      default: return false;
    }
    _follow = false; _live_gps = false;
    return true;
  }

  int render(DisplayDriver& display) override {
    _w = display.width(); _h = display.height();
    display.setTextSize(1);
    if (the_mesh.mapUploadActive()) {
      closePack();
      _menu.active = false;
      char t[32]; snprintf(t, sizeof(t), "Receiving map %lu%%", (unsigned long)the_mesh.mapUploadProgress());
      display.setColor(UIColor::primary_txt);
      display.drawTextCentered(_w / 2, _h / 2, t);
      return 2000;
    }
    if (!_pack.ok()) { openPack(); if (_pack.ok()) centreStart(); }
    if (!_pack.ok()) { _menu.active = false; renderNoMap(display); return 5000; }

    int32_t lat = 0, lon = 0;
    const bool gps = _task->currentLocation(lat, lon);
    if (gps && _follow) {
      // Re-centre only once you are a fifth of the screen off centre: GPS wobble would otherwise shift the
      // whole map (and refresh the panel) on every fix.
      int32_t x, y; toWorld(lat, lon, _view.z, x, y);
      if (abs(x - _view.cx) > _w / 5 || abs(y - _view.cy) > _h / 5) { _view.cx = x; _view.cy = y; }
    }

    // The map: the area is white from startFrame(); draw the black pixels.
    uint8_t* buf = (uint8_t*)malloc(2 * tilemap::STRIP_BYTES);
    if (!buf) { message(display, "Map: out of memory"); return 5000; }
    display.setColor(UIColor::primary_txt);
    const int n = tilemap::render(_pack, _view, _w, _h, buf, buf + tilemap::STRIP_BYTES,
                                  [&](int x, int y) { display.fillRect(x, y, 1, 1); });
    free(buf);
    if (n < 0) _error = 1;

    if (_overlays) {
      drawTrail(display);
#if FEAT_ROUTES
      drawRoute(display);   // over the trail: where you walked it, the plan shows
#endif
      drawWaypoints(display);
    }
    drawContacts(display);
    if (_overlays) drawTarget(display);
    if (gps) drawMe(display, lat, lon);
    if (!_follow) drawCross(display);
    if (_overlays) drawGoalArrow(display, gps, lat, lon);
    drawScale(display);
    drawCorner(display);
    if (gps) drawHeading(display, lat, lon);
    if (_error) message(display, "Map read error");
    if (_menu.active) _menu.render(display);   // no faster redraw for it: a key draws the next frame
    // Following you: redraw on movement, or at the Map redraw interval (an unchanged frame doesn't refresh the panel).
    _redraw.drawn(gps, lat, lon, _task->trail());
    return _follow && gps ? MapRedraw::interval(_task->getNodePrefs()) : 60000;
  }

  bool redrawDue() override {
    if (!_follow || !_pack.ok()) return false;
    int32_t lat = 0, lon = 0;
    const bool gps = _task->currentLocation(lat, lon);
    return _redraw.due(_task->getNodePrefs(), gps, lat, lon, _task->trail());
  }

  // Home > Map page backdrop. previewBegin opens the pack for one frame and returns the zoom to draw at --
  // zfit, at most the pack's deepest -- or -1 (no pack, upload running, no heap, or no tile there). After a
  // zoom, previewDraw draws the w x h box at x, y centred on lat/lon and closes the pack again.
  int previewBegin(int zfit, int32_t lat, int32_t lon) {
    if (the_mesh.mapUploadActive()) return -1;
    void* probe = malloc(6144);   // the frame's buffers and the file, or leave the box blank
    if (!probe) return -1;
    free(probe);
    openPack();
    if (_pack.ok()) {
      const int z = zfit < _pack.maxZoom() ? zfit : _pack.maxZoom();
      int32_t x, y;
      tilemap::Entry e;
      toWorld(lat, lon, z, x, y);
      if (z >= _pack.minZoom() && tilemap::sourceFor(_pack, z, x >> 8, y >> 8, e)) return z;
    }
    closePack();
    return -1;
  }

  void previewDraw(DisplayDriver& d, int x, int y, int w, int h, int32_t lat, int32_t lon, int z) {
    tilemap::View v;
    v.z = z;
    toWorld(lat, lon, z, v.cx, v.cy);
    uint8_t* buf = (uint8_t*)malloc(2 * tilemap::STRIP_BYTES);
    if (buf) {
      d.setColor(UIColor::primary_txt);
      tilemap::render(_pack, v, w, h, buf, buf + tilemap::STRIP_BYTES, [&](int px, int py) { d.fillRect(x + px, y + py, 1, 1); });
      free(buf);
    }
    closePack();
  }

private:
  // LittleFS file as the pack's byte source.
  // A seek costs LittleFS v1 a walk of the file's block list, so a read that continues where the last one
  // ended skips it.
  struct FileSource : tilemap::PackSource {
    File* f = nullptr;
    uint32_t pos = 0xFFFFFFFF;
    bool readAt(uint32_t off, uint8_t* b, uint32_t n) override {
      if (!f) return false;
      if (off != pos && !f->seek(off)) { pos = 0xFFFFFFFF; return false; }
      const bool ok = f->read(b, n) == (int)n;
      pos = ok ? off + n : 0xFFFFFFFF;
      return ok;
    }
  };

  UITask* _task;
  File* _file = nullptr;      // open only while the map is shown
  FileSource _src;
  tilemap::TilePack _pack;
  tilemap::View _view;
  bool _follow = true, _live_gps = true, _zoom_mode = false;
  MapRedraw _redraw;          // what the last frame showed (Map redraw: On move)
  bool _overlays = true;      // route, trail, waypoints, target (the menu's switch; not saved)
  PopupMenu _menu;
  bool _goto = false;         // the menu is the Go to waypoint picker
  uint8_t _gn = 0, _gi[WAYPOINT_CAPACITY];   // its rows: waypoint indexes, nearest first
  char _gl[WAYPOINT_CAPACITY][24];           // and their labels (PopupMenu keeps pointers)
  uint8_t _rv[32];            // which 16-point blocks of the route's file reach the screen, for the view below
  int32_t _rv_cx = 0, _rv_cy = 0;
  uint32_t _rv_len = 0;
  uint16_t _rv_n = 0;
  int8_t _rv_z = -1, _rv_slot = -1;
  uint32_t _last_key_ms = 0;
  uint8_t _error = 0;
  int _w = 0, _h = 0;

  void closePack() {
    if (_file) { _file->close(); delete _file; _file = nullptr; }
    _src.f = nullptr;
    _pack = tilemap::TilePack();
  }

  void openPack() {
    closePack();
    DataStore* ds = the_mesh.getDataStore();
    FILESYSTEM* fs = ds ? ds->getSecondaryFS() : nullptr;
    if (!fs || !fs->exists(PATH)) return;
    _file = new File(ds->openRead(fs, PATH));
    if (!_file || !*_file) { closePack(); return; }
    _src.f = _file; _src.pos = 0;
    if (_pack.open(&_src, _file->size()) != tilemap::OpenResult::OK) closePack();
  }

  // Start on you at the most detailed zoom the pack has where you are; without a fix, the whole map.
  void centreStart() {
    int32_t lat, lon;
    if (_task->currentLocation(lat, lon)) {
      int best = _pack.minZoom();
      for (int z = _pack.maxZoom(); z >= _pack.minZoom(); z--) {
        int32_t x, y; toWorld(lat, lon, z, x, y);
        tilemap::Entry e;
        if (_pack.find(z, (uint32_t)(x >> 8), (uint32_t)(y >> 8), e)) { best = z; break; }
      }
      _view.z = best;
      toWorld(lat, lon, _view.z, _view.cx, _view.cy);
      _follow = true;
    } else {
      const int32_t* b = _pack.bbox();
      _view.z = _pack.minZoom() + 1 <= _pack.maxZoom() ? _pack.minZoom() + 1 : _pack.minZoom();
      toWorld((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, _view.z, _view.cx, _view.cy);
      _follow = false;
    }
  }

  // Back to me. After a pan the GPS is on its duty cycle, which drops the fix while it sleeps -- so without a
  // live fix, go to the last one; the next duty-cycle fix pulls the map onto you. GPS is not forced back on.
  void followMe() {
    int32_t lat, lon;
    uint32_t age;
    _follow = true;
    if (_task->currentLocation(lat, lon) || _task->lastFix(lat, lon, age)) toWorld(lat, lon, _view.z, _view.cx, _view.cy);
    else _task->showAlert("Waiting for GPS", 1200);
  }

  void zoom(int dz) {
    const int nz = _view.z + dz;
    if (nz < _pack.minZoom() || nz > _pack.maxZoom() + MAX_MAGNIFY) return;
    _view.zoomBy(dz);
  }

  // Web Mercator: degrees x 1e6 -> world pixels at zoom z (256 << z wide).
  // Single precision (the nRF52's FPU; no double maths library): about half a pixel at zoom 15 -- for
  // markers only, the tiles themselves are placed by integer maths in TileMap.h.
  static void toWorld(int32_t lat_e6, int32_t lon_e6, int z, int32_t& x, int32_t& y) {
    const float n = (float)(256L << z);
    float lat = lat_e6 * 1e-6f;
    if (lat > 85.05f) lat = 85.05f;
    if (lat < -85.05f) lat = -85.05f;
    const float s = sinf(lat * (float)M_PI / 180.0f);
    x = (int32_t)floorf(((float)lon_e6 * 1e-6f + 180.0f) / 360.0f * n);
    y = (int32_t)floorf((0.5f - logf((1.0f + s) / (1.0f - s)) / (4.0f * (float)M_PI)) * n);
  }

  bool toScreen(int32_t lat, int32_t lon, int& sx, int& sy) const {
    int32_t x, y; toWorld(lat, lon, _view.z, x, y);
    sx = (int)(x - _view.cx) + _w / 2; sy = (int)(y - _view.cy) + _h / 2;
    return sx >= 0 && sx < _w && sy >= 0 && sy < _h;
  }

  // Screen pixels of a point however far off the screen (a line's end).
  void project(int32_t lat, int32_t lon, int32_t& sx, int32_t& sy) const {
    toWorld(lat, lon, _view.z, sx, sy);
    sx += _w / 2 - _view.cx; sy += _h / 2 - _view.cy;
  }

  // Whether a lat/lon box (a trail's, a route's) reaches the screen: not, and its points needn't be projected.
  bool boxInView(int32_t s, int32_t w, int32_t n, int32_t e) const {
    int32_t x0, y0, x1, y1;
    project(n, w, x0, y0); project(s, e, x1, y1);
    return x1 >= -2 && x0 < _w + 2 && y1 >= -2 && y0 < _h + 2;
  }

  // The map's centre (the cross while panned) as lat/lon x 1e6: longitude exactly, latitude in floats.
  void centreLatLon(int32_t& lat, int32_t& lon) const {
    const int sh = 8 + _view.z;
    lon = (int32_t)((((int64_t)_view.cx * 360000000LL) >> sh) - 180000000LL);
    const float y = (float)_view.cy / (float)((int64_t)1 << sh);
    lat = (int32_t)lroundf(atanf(sinhf((float)M_PI * (1.0f - 2.0f * y))) * (180.0f / (float)M_PI) * 1e6f);
  }

  void openMenu() {
    const int sel = _menu.active ? _menu.selectedIndex() : 0;
    int32_t tl, tn;
    _menu.begin("Map", 3);
    _menu.addItem("Back to me");
    _menu.addItem("Mark here");
    _menu.addValueItem(_overlays ? "Overlays: ON" : "Overlays: OFF");
    _menu.addItem("Go to...");
    if (_task->activeTargetPos(tl, tn)) _menu.addItem("Stop going");
    _menu.setSelected(sel);
  }

  // Pick a saved waypoint to head for: nearest first with its distance (from you, else in saved order).
  void openGoto() {
    WaypointStore& wp = _task->waypoints();
    _gn = wp.count();
    if (_gn == 0) { _task->showAlert("No waypoints", 1200); return; }
    int32_t la, lo;
    const bool have = _task->currentLocation(la, lo);
    float dk[WAYPOINT_CAPACITY];
    for (int k = 0; k < _gn; k++) {
      const Waypoint& w = wp.at(k);
      dk[k] = have ? geo::haversineKm(la, lo, w.lat_1e6, w.lon_1e6) : 0;
      int j = k;
      while (j > 0 && dk[_gi[j - 1]] > dk[k]) { _gi[j] = _gi[j - 1]; j--; }
      _gi[j] = k;
    }
    _menu.begin("Go to", 3);
    for (int k = 0; k < _gn; k++) {
      const Waypoint& w = wp.at(_gi[k]);
      char dist[12] = "";
      if (have) geo::fmtDist(dist, sizeof(dist), dk[_gi[k]], _task->useImperial());
      snprintf(_gl[k], sizeof(_gl[k]), "%s %s", w.label[0] ? w.label : "(unnamed)", dist);
      _menu.addItem(_gl[k]);
    }
    _goto = true;
  }

  // A waypoint ("WP<n>") where you are while the map follows you, else at the cross.
  void markHere() {
    int32_t lat, lon;
    if (!_follow || !_task->currentLocation(lat, lon)) centreLatLon(lat, lon);
    _task->addWaypoint(lat, lon, "");
  }

  // ── Overlays ──────────────────────────────────────────────────────────────

  // A polyline drawn as its points come: each segment clipped to the screen and inked `width` px wide over a
  // white halo 2 px wider, and `core` px down its middle white again (a cased line; 0: none). The previous
  // segment's ink goes down again after this one's halo, so the halo doesn't nick the line at the joint.
  // `dash`: bit (i % 8) inks step i along the whole line (0xFF solid).
  // Points under 2 px from the last are skipped: a long trail zoomed out is mostly those.
  struct Pen {
    DisplayDriver& d;
    int w, h, width, core;
    uint8_t dash;
    bool down = false, prev = false;
    int32_t x = 0, y = 0, px = 0, py = 0;   // the last point; the previous segment's start
    uint32_t at = 0, prev_at = 0;           // steps along the line to this segment's / the previous one's start

    Pen(DisplayDriver& d_, int w_, int h_, int width_, uint8_t dash_, int core_ = 0)
      : d(d_), w(w_), h(h_), width(width_), core(core_), dash(dash_) {}

    void moveTo(int32_t nx, int32_t ny) { x = nx; y = ny; down = true; prev = false; }
    void lineTo(int32_t nx, int32_t ny) {
      if (!down) { moveTo(nx, ny); return; }
      const int32_t ax = nx > x ? nx - x : x - nx, ay = ny > y ? ny - y : y - ny;
      if (ax < 2 && ay < 2) return;
      seg(x, y, nx, ny, width + 2, 0xFF, 0, UIColor::window_bkg);
      if (prev) seg(px, py, x, y, width, dash, prev_at, UIColor::primary_txt);
      seg(x, y, nx, ny, width, dash, at, UIColor::primary_txt);
      if (core) {
        if (prev) seg(px, py, x, y, core, 0xFF, 0, UIColor::window_bkg);
        seg(x, y, nx, ny, core, 0xFF, 0, UIColor::window_bkg);
      }
      prev = true; px = x; py = y; prev_at = at;
      at += (uint32_t)(ax > ay ? ax : ay);
      x = nx; y = ny;
    }

    // Cohen-Sutherland against the screen (plus the halo's reach) in 64 bits -- an end zoomed thousands of
    // screens away neither overflows nor turns the line -- then Bresenham, a t x t square a step.
    void seg(int32_t x0_, int32_t y0_, int32_t x1_, int32_t y1_, int t, uint8_t bits, uint32_t phase, ColorVal c) {
      int64_t x0 = x0_, y0 = y0_, x1 = x1_, y1 = y1_;
      const int64_t xmin = -t, ymin = -t, xmax = w + t, ymax = h + t;
      auto code = [&](int64_t px_, int64_t py_) {
        return (px_ < xmin ? 1 : px_ > xmax ? 2 : 0) | (py_ < ymin ? 4 : py_ > ymax ? 8 : 0);
      };
      int c0 = code(x0, y0), c1 = code(x1, y1);
      for (int it = 0; c0 | c1; it++) {
        if ((c0 & c1) || it == 8) return;
        const int co = c0 ? c0 : c1;
        int64_t nx, ny;
        if (co & 8)      { nx = x0 + (x1 - x0) * (ymax - y0) / (y1 - y0); ny = ymax; }
        else if (co & 4) { nx = x0 + (x1 - x0) * (ymin - y0) / (y1 - y0); ny = ymin; }
        else if (co & 2) { ny = y0 + (y1 - y0) * (xmax - x0) / (x1 - x0); nx = xmax; }
        else             { ny = y0 + (y1 - y0) * (xmin - x0) / (x1 - x0); nx = xmin; }
        if (co == c0) {   // the dash keeps its place along the line past the part cut off
          const int64_t sx = nx > x0 ? nx - x0 : x0 - nx, sy = ny > y0 ? ny - y0 : y0 - ny;
          phase += (uint32_t)(sx > sy ? sx : sy);
          x0 = nx; y0 = ny; c0 = code(x0, y0);
        } else { x1 = nx; y1 = ny; c1 = code(x1, y1); }
      }
      d.setColor(c);
      int ix = (int)x0, iy = (int)y0;
      const int ex = (int)x1, ey = (int)y1;
      const int dx = abs(ex - ix), sx = ix < ex ? 1 : -1;
      const int dy = -abs(ey - iy), sy = iy < ey ? 1 : -1;
      int err = dx + dy;
      for (uint32_t i = phase; ; i++) {
        if (bits >> (i & 7) & 1) d.fillRect(ix - t / 2, iy - t / 2, t, t);
        if (ix == ex && iy == ey) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; ix += sx; }
        if (e2 <= dx) { err += dx; iy += sy; }
      }
    }
  };

  // An icon over a white outline of itself (a pixel all round), so it reads on the map.
  static void haloIcon(DisplayDriver& d, int cx, int cy, const MiniIcon& ic) {
    d.setColor(UIColor::window_bkg);
    for (int oy = -1; oy <= 1; oy++)
      for (int ox = -1; ox <= 1; ox++) if (ox || oy) miniIconDrawCentered(d, cx + ox, cy + oy, ic);
    d.setColor(UIColor::primary_txt);
    miniIconDrawCentered(d, cx, cy, ic);
  }

  // The trail, solid 3 px on a halo as on the Trail map and Home's mini map (breaks where it was paused), to where it really ends now (the simplifier's pending
  // point, as gfx::drawTrail).
  void drawTrail(DisplayDriver& d) {
    TrailStore& tr = _task->trail();
    int32_t s, w, n, e;
    if (!tr.boundingBox(s, w, n, e)) return;
    TrailPoint pend;
    const bool has_pend = tr.pendingPoint(pend);
    if (has_pend) {
      if (pend.lat_1e6 < s) s = pend.lat_1e6;  if (pend.lat_1e6 > n) n = pend.lat_1e6;
      if (pend.lon_1e6 < w) w = pend.lon_1e6;  if (pend.lon_1e6 > e) e = pend.lon_1e6;
    }
    if (!boxInView(s, w, n, e)) return;
    Pen pen(d, _w, _h, 3, 0xFF);   // 3 px solid, as the other maps
    for (int i = 0; i < tr.count(); i++) {
      const TrailPoint& p = tr.at(i);
      int32_t x, y; project(p.lat_1e6, p.lon_1e6, x, y);
      if (p.flags & TRAIL_FLAG_SEG_START) pen.moveTo(x, y); else pen.lineTo(x, y);
    }
    if (has_pend) { int32_t x, y; project(pend.lat_1e6, pend.lon_1e6, x, y); pen.lineTo(x, y); }
  }

#if FEAT_ROUTES
  // The route followed: RouteGuide's overview from RAM, or zoomed in past where that's as fine as the map's
  // pixels, every point of its file (read straight through: one seek). A square at its start, the flag (as
  // on the Trail map) at its end, in the direction followed.
  void drawRoute(DisplayDriver& d) {
    const RouteGuide& g = _task->core().guide;
    const int n = g.overviewCount();
    if (n < 2) return;
    const RouteInfo& ri = g.info();
    if (!boxInView(ri.min_lat, ri.min_lon, ri.max_lat, ri.max_lon)) return;
    Pen pen(d, _w, _h, 5, 0xFF, 1);   // cased: no road on the map looks like it
    const bool fine = ri.count > n && (float)ri.length_m / (n - 1) > ROUTE_OV_PX * metresPerPixel();
    if (!fine || !routeFromFile(g.slot(), pen)) {
      pen.down = false;
      for (int i = 0; i < n; i++) {
        int32_t la, lo, x, y;
        g.overviewPoint(i, la, lo);
        project(la, lo, x, y);
        pen.lineTo(x, y);
      }
    }
    int32_t la, lo, x, y;
    g.overviewPoint(g.reversed() ? n - 1 : 0, la, lo);
    project(la, lo, x, y);
    if (x >= -4 && x < _w + 4 && y >= -4 && y < _h + 4) {
      d.setColor(UIColor::window_bkg); d.fillRect(x - 4, y - 4, 9, 9);
      d.setColor(UIColor::primary_txt); d.drawRect(x - 3, y - 3, 7, 7);
    }
    g.overviewPoint(g.reversed() ? 0 : n - 1, la, lo);
    project(la, lo, x, y);
    if (x >= -4 && x < _w + 4 && y >= -4 && y < _h + 4) haloIcon(d, (int)x, (int)y, ICON_MAP_TARGET);
  }

  // The file's points in blocks of 16 (and the last point before): a block whose box misses the screen isn't
  // projected, and which blocks hit it is remembered for this view (32 B) so a redraw of it reads only those.
  // False: nothing was drawn (the overview takes over); a read that fails partway leaves what was drawn.
  bool routeFromFile(int slot, Pen& pen) {
    if (!PlannedRoutes::fs()) return false;
    char path[8]; PlannedRoutes::slotPath(slot, path, sizeof(path));
    File f = PlannedRoutes::openRead(path);
    if (!f) return false;
    RouteInfo ri;
    bool ok = PlannedRoutes::readInfo(f, ri) && f.seek(0);
    const int nb = (ri.count + 15) / 16;
    bool have = ok && nb <= (int)sizeof(_rv) * 8 && _rv_slot == slot && _rv_n == ri.count && _rv_len == ri.length_m &&
                _rv_z == _view.z && _rv_cx == _view.cx && _rv_cy == _view.cy;
    if (ok && !have) {
      _rv_slot = slot; _rv_n = ri.count; _rv_len = ri.length_m; _rv_z = _view.z; _rv_cx = _view.cx; _rv_cy = _view.cy;
      memset(_rv, 0, sizeof(_rv));
    }
    const bool mark = ok && !have && nb <= (int)sizeof(_rv) * 8;
    RoutePoint buf[17], last = {};
    bool gap = true, any = false;
    for (int b = 0; ok && b < nb; b++) {
      if (have && !(_rv[b >> 3] >> (b & 7) & 1)) { gap = true; continue; }
      const int i = b * 16, k = ri.count - i < 16 ? ri.count - i : 16;
      const bool pre = i > 0;
      if (pre && gap && !f.seek((i - 1) * sizeof(RoutePoint))) { ok = false; break; }
      const int rd = k + (pre && gap ? 1 : 0);
      if (pre && !gap) buf[0] = last;
      ok = f.read((uint8_t*)(buf + (pre && !gap ? 1 : 0)), rd * sizeof(RoutePoint)) == (int)(rd * sizeof(RoutePoint));
      if (!ok) break;
      const int m = k + (pre ? 1 : 0);
      last = buf[m - 1];
      if (!have) {
        int32_t s = buf[0].lat_1e6, n = s, w = buf[0].lon_1e6, e = w;
        for (int j = 1; j < m; j++) {
          const int32_t la = buf[j].lat_1e6, lo = buf[j].lon_1e6;
          if (la < s) s = la;  if (la > n) n = la;
          if (lo < w) w = lo;  if (lo > e) e = lo;
        }
        if (!boxInView(s, w, n, e)) { gap = true; continue; }
        if (mark) _rv[b >> 3] |= 1 << (b & 7);
      }
      for (int j = 0; j < m; j++) {
        if (j == 0 && pre && !gap) continue;   // the pen is already there
        int32_t x, y; project(buf[j].lat_1e6, buf[j].lon_1e6, x, y);
        if (j == 0 && pre) pen.moveTo(x, y); else pen.lineTo(x, y);
        any = true;
      }
      gap = false;
    }
    f.close();
    return ok || any;
  }
#endif

  // Saved waypoints on the screen: a hollow diamond (as on the Trail map); from LABEL_Z in, the name's first
  // characters beside it where they don't run into another name or off the screen.
  void drawWaypoints(DisplayDriver& d) {
    WaypointStore& wp = _task->waypoints();
    struct Box { int x, y, w, h; };
    Box placed[WaypointStore::CAPACITY < 16 ? WaypointStore::CAPACITY : 16];
    int np = 0;
    const int lh = d.getLineHeight();
    for (int i = 0; i < wp.count(); i++) {
      const Waypoint& p = wp.at(i);
      int x, y;
      if (!toScreen(p.lat_1e6, p.lon_1e6, x, y)) continue;
      haloIcon(d, x, y, ICON_MAP_WAYPOINT);
      if (_view.z < LABEL_Z || np >= (int)(sizeof(placed) / sizeof(placed[0]))) continue;
      char t[8];
      size_t k = strlen(p.label);
      if (k > sizeof(t) - 2) {   // 6 bytes, not cutting a UTF-8 letter
        k = sizeof(t) - 2;
        while (k > 0 && ((uint8_t)p.label[k] & 0xC0) == 0x80) k--;
      }
      memcpy(t, p.label, k); t[k] = '\0';
      if (!k) continue;
      const int tw = d.getTextWidth(t), r = miniIconScale(d) * ICON_MAP_WAYPOINT.w / 2 + 2;
      const int lx[2] = { x + r, x - r - tw };
      for (int c = 0; c < 2; c++) {
        Box b = { lx[c] - 1, y - lh / 2 - 1, tw + 2, lh + 2 };
        bool clash = b.x < 0 || b.x + b.w > _w || b.y < 0 || b.y + b.h > _h;
        for (int q = 0; q < np && !clash; q++)
          clash = b.x < placed[q].x + placed[q].w && placed[q].x < b.x + b.w &&
                  b.y < placed[q].y + placed[q].h && placed[q].y < b.y + b.h;
        if (clash) continue;
        d.setColor(UIColor::window_bkg); d.fillRect(b.x, b.y, b.w, b.h);
        d.setColor(UIColor::primary_txt); d.setCursor(lx[c], y - lh / 2); d.print(t);
        placed[np++] = b;
        break;
      }
    }
  }

  // The Locator target, the flag (as on the Trail and Home maps).
  void drawTarget(DisplayDriver& d) {
    int32_t la, lo;
    int x, y;
    if (_task->activeTargetPos(la, lo) && toScreen(la, lo, x, y)) haloIcon(d, x, y, ICON_MAP_TARGET);
  }

  // Where you're headed (the route's next bend, else the Locator target: UiCore::goalPos, as the compass),
  // when it's off the screen: an arrow on the edge towards it and how far it is -- from you while the map
  // follows you, else from the centre (the cross), where the arrow starts.
  void drawGoalArrow(DisplayDriver& d, bool gps, int32_t lat, int32_t lon) {
    int32_t la, lo, x, y;
    if (!_task->core().goalPos(la, lo)) return;
    project(la, lo, x, y);
    if (x >= 0 && x < _w && y >= 0 && y < _h) return;
    const float a = atan2f((float)(y - _h / 2), (float)(x - _w / 2));
    const int ex = _w / 2 + (int)(cosf(a) * (_w / 2 - 8)), ey = _h / 2 + (int)(sinf(a) * (_h / 2 - 8));
    drawArrow(d, ex, ey, a);
    if (!gps || !_follow) centreLatLon(lat, lon);
    char t[12];
    geo::fmtDist(t, sizeof(t), geo::haversineKm(lat, lon, la, lo), _task->useImperial());
    const int tw = d.getTextWidth(t), th = d.getLineHeight();
    textBox(d, ex - tw / 2 - (int)(cosf(a) * (tw / 2 + 10)), ey - th / 2 - (int)(sinf(a) * (th / 2 + 9)), t);
  }

  // Top left, with a Locator target set and a fix: how far and which way from you ("0.8mi NE").
  void drawHeading(DisplayDriver& d, int32_t lat, int32_t lon) {
    int32_t la, lo;
    if (!_task->activeTargetPos(la, lo)) return;
    char t[20];
    geo::fmtDist(t, sizeof(t), geo::haversineKm(lat, lon, la, lo), _task->useImperial());
    const size_t k = strlen(t);
    snprintf(t + k, sizeof(t) - k, " %s", geo::bearingCardinal(geo::bearingDeg(lat, lon, la, lo)));
    textBox(d, 2, 2, t);
  }

  // The cross at the centre while panned: where Mark here puts a waypoint.
  void drawCross(DisplayDriver& d) {
    const int cx = _w / 2, cy = _h / 2;
    d.setColor(UIColor::window_bkg);
    d.fillRect(cx - 8, cy - 2, 16, 4); d.fillRect(cx - 2, cy - 8, 4, 16);   // 2 px arms, open in the middle
    d.setColor(UIColor::primary_txt);
    d.fillRect(cx - 7, cy - 1, 5, 2); d.fillRect(cx + 2, cy - 1, 5, 2);
    d.fillRect(cx - 1, cy - 7, 2, 5); d.fillRect(cx - 1, cy + 2, 2, 5);
  }

  void textBox(DisplayDriver& d, int x, int y, const char* t) {
    const int tw = d.getTextWidth(t), th = d.getLineHeight();
    if (x + tw + 2 > _w) x = _w - tw - 2;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    if (y + th + 1 > _h) y = _h - th - 1;
    d.setColor(UIColor::window_bkg); d.fillRect(x - 1, y - 1, tw + 2, th + 2);
    d.setColor(UIColor::primary_txt); d.drawRect(x - 1, y - 1, tw + 2, th + 2);
    d.setCursor(x, y); d.print(t);
  }

  void drawContacts(DisplayDriver& d) {
    const int nc = the_mesh.getNumContacts();
    int drawn = 0;
    for (int i = 0; i < nc && drawn < MAX_PINS; i++) {
      ContactInfo ci;
      if (!the_mesh.getContactByIdx(i + MAX_ANON_CONTACTS, ci)) continue;
      if (ci.gps_lat == 0 && ci.gps_lon == 0) continue;
      int x, y;
      if (!toScreen(ci.gps_lat, ci.gps_lon, x, y)) continue;
      d.setColor(UIColor::window_bkg); d.fillRect(x - 5, y - 6, 11, 13);
      d.setColor(UIColor::primary_txt);
      for (int k = 0; k <= 4; k++) { d.fillRect(x - k, y - 4 + k, 2 * k + 1, 1); d.fillRect(x - k, y + 4 - k, 2 * k + 1, 1); }
      char label[8];
      strncpy(label, ci.name, sizeof(label) - 1); label[sizeof(label) - 1] = '\0';
      textBox(d, x + 7, y - d.getLineHeight() / 2, label);
      drawn++;
    }
  }

  void drawMe(DisplayDriver& d, int32_t lat, int32_t lon) {
    int x, y;
    if (toScreen(lat, lon, x, y)) {
      drawYou(d, x, y);
      return;
    }
    // Off screen: a filled arrowhead on the edge pointing to you.
    int32_t wx, wy; toWorld(lat, lon, _view.z, wx, wy);
    const float dx = (float)(wx - _view.cx), dy = (float)(wy - _view.cy);
    const float a = atan2f(dy, dx);
    drawArrow(d, _w / 2 + (int)(cosf(a) * (_w / 2 - 8)), _h / 2 + (int)(sinf(a) * (_h / 2 - 8)), a);
  }

  // A filled arrowhead with its tip at (ex, ey) pointing along a (radians), over a white outline.
  static void drawArrow(DisplayDriver& d, int ex, int ey, float a) {
    const float ca = cosf(a), sa = sinf(a);
    for (int pass = 0; pass < 2; pass++) {
      d.setColor(pass ? UIColor::primary_txt : UIColor::window_bkg);
      const int o = pass ? 0 : 1;
      for (int r = 0; r < 7; r++) {      // a short fan of lines makes the arrowhead
        const float bx = ex - ca * r, by = ey - sa * r;
        const float px = -sa * r * 0.6f, py = ca * r * 0.6f;
        int x0 = (int)(bx - px), y0 = (int)(by - py), x1 = (int)(bx + px), y1 = (int)(by + py);
        const int steps = abs(x1 - x0) > abs(y1 - y0) ? abs(x1 - x0) : abs(y1 - y0);
        for (int s = 0; s <= steps; s++) {
          const int xx = steps ? x0 + (x1 - x0) * s / steps : x0, yy = steps ? y0 + (y1 - y0) * s / steps : y0;
          d.fillRect(xx - o, yy - o, 1 + 2 * o, 1 + 2 * o);
        }
      }
    }
  }

  // Metres per pixel at the centre latitude.
  float metresPerPixel() const {
    const float n = (float)(256L << _view.z);
    const float lat = atanf(sinhf((float)M_PI * (1.0f - 2.0f * (float)_view.cy / n)));   // radians
    return 2.0f * (float)M_PI * 6378137.0f / n * cosf(lat);
  }

  void drawScale(DisplayDriver& d) {
    const float mpp = metresPerPixel();
    const bool imp = _task->useImperial();
    static const float IMP_M[] = { 15.24f, 30.48f, 76.2f, 152.4f, 304.8f, 402.3f, 804.7f, 1609.3f, 3218.7f, 8046.7f, 16093.4f, 32186.9f, 80467.2f };
    static const char* IMP_L[] = { "50 ft", "100 ft", "250 ft", "500 ft", "1000 ft", "1/4 mi", "1/2 mi", "1 mi", "2 mi", "5 mi", "10 mi", "20 mi", "50 mi" };
    static const float MET_M[] = { 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000 };
    static const char* MET_L[] = { "10 m", "20 m", "50 m", "100 m", "200 m", "500 m", "1 km", "2 km", "5 km", "10 km", "20 km", "50 km" };
    const float* M = imp ? IMP_M : MET_M; const char* const* L = imp ? IMP_L : MET_L;
    const int N = imp ? 13 : 12;
    const float target = 70.0f * mpp;
    int k = 0;
    for (int i = 0; i < N; i++) if (M[i] <= target) k = i;
    const int px = (int)(M[k] / mpp);
    const int th = d.getLineHeight();
    const int x0 = 3, y0 = _h - 4, tw = d.getTextWidth(L[k]);
    d.setColor(UIColor::window_bkg); d.fillRect(x0 - 2, y0 - th - 3, (px > tw ? px : tw) + 5, th + 7);
    d.setColor(UIColor::primary_txt);
    d.fillRect(x0, y0, px + 1, 2);
    d.fillRect(x0, y0 - 3, 1, 5); d.fillRect(x0 + px, y0 - 3, 1, 5);
    d.setCursor(x0, y0 - th - 1); d.print(L[k]);
  }

  void drawCorner(DisplayDriver& d) {
    char t[24];
    int src = -1;
    tilemap::Entry e;
    if (tilemap::sourceFor(_pack, _view.z, _view.cx >> 8, _view.cy >> 8, e)) src = e.z;
    // "z13", "z13<11" (a zoom 11 tile magnified), "[z13]" while the joystick zooms: 8 characters at most.
    int n = snprintf(t, sizeof(t), "%sz%d", _zoom_mode ? "[" : "", _view.z);
    if (src >= 0 && src != _view.z) n += snprintf(t + n, sizeof(t) - n, "<%d", src);
    if (_zoom_mode) snprintf(t + n, sizeof(t) - n, "]");
    textBox(d, _w - d.getTextWidth(t) - 3, 2, t);
  }

  void message(DisplayDriver& d, const char* t) {
    textBox(d, (_w - d.getTextWidth(t)) / 2, _h / 2 - d.getLineHeight() / 2, t);
  }

  void renderNoMap(DisplayDriver& d) {
    d.setColor(UIColor::primary_txt);
    const int lh = d.lineStep();
    d.drawTextCentered(_w / 2, _h / 2 - lh, "No map loaded");
    d.drawTextCentered(_w / 2, _h / 2, "Upload tiles over USB:");
    d.drawTextCentered(_w / 2, _h / 2 + lh, "upload_tiles.ps1");
  }
};
