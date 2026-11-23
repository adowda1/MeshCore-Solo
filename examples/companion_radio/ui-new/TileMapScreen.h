#pragma once
// Tools › Map (FEAT_TILE_MAP): offline raster map from the tile pack on the QSPI flash (/maps/tiles.mcmt,
// ui-core/TileMap.h), with you, your contacts and a scale bar on top. Included by UITask.cpp.
//
// Keys -- MOVE mode (the default): up/down/left/right move half a screen; Enter switches to ZOOM mode.
//         ZOOM mode: up zooms in, down zooms out, left jumps back to you; Enter returns to MOVE.
//         Hold Enter: back to you. Back leaves the map.
// Each part of the screen shows the most detailed tile the pack has there; past it, tiles are magnified
// (up to MAX_MAGNIFY zoom levels). The corner shows the zoom ("z13"), "<11" when the tile under the centre
// is a magnified zoom 11 one, and brackets ("[z13]") while the joystick is in ZOOM mode.
//
// Memory: the two 1 KB strip buffers are taken from the heap only while a frame is drawn, and the pack
// file is open only while the map is the current screen (closed by onHide()).

#include "../ui-core/TileMap.h"
#include <math.h>

class TileMapScreen : public UIScreen {
public:
  static constexpr const char* PATH = "/maps/tiles.mcmt";
  static const int MAX_MAGNIFY = 2;
  static const int MAX_PINS = 24;

  explicit TileMapScreen(UITask* task) : _task(task) {}

  // GPS stays on (not duty-cycled) while the map follows you, for 3 minutes after the last key (UITask).
  bool wantsLiveGps() const { return _pack.ok() && _follow && millis() - _last_key_ms < 180000UL; }

  void onShow() override {
    _last_key_ms = millis();
    _zoom_mode = false;
    _error = 0;
    openPack();
    _follow = true;
    if (_pack.ok()) centreStart();
  }

  // Called by UITask::setCurrScreen when another screen takes over.
  void onHide() { closePack(); }

  bool handleInput(char c) override {
    _last_key_ms = millis();
    if (c == KEY_CANCEL) { _task->leaveTool(); return true; }
    if (!_pack.ok()) return false;
    const int w = _w > 0 ? _w : 250, h = _h > 0 ? _h : 122;
    if (c == KEY_ENTER) { _zoom_mode = !_zoom_mode; return true; }
    if (c == KEY_CONTEXT_MENU) { followMe(); return true; }
    if (_zoom_mode) {
      if (c == KEY_UP)   { zoom(+1); return true; }
      if (c == KEY_DOWN) { zoom(-1); return true; }
      if (c == KEY_LEFT) { followMe(); return true; }
      return false;
    }
    switch ((uint8_t)c) {
      case KEY_UP:    _view.pan(0, -h / 2); break;
      case KEY_DOWN:  _view.pan(0, h / 2);  break;
      case KEY_LEFT:  _view.pan(-w / 2, 0); break;
      case KEY_RIGHT: _view.pan(w / 2, 0);  break;
      default: return false;
    }
    _follow = false;
    return true;
  }

  int render(DisplayDriver& display) override {
    _w = display.width(); _h = display.height();
    display.setTextSize(1);
    if (the_mesh.mapUploadActive()) {
      closePack();
      char t[32]; snprintf(t, sizeof(t), "Receiving map %lu%%", (unsigned long)the_mesh.mapUploadProgress());
      display.setColor(UIColor::primary_txt);
      display.drawTextCentered(_w / 2, _h / 2, t);
      return 2000;
    }
    if (!_pack.ok()) { openPack(); if (_pack.ok()) centreStart(); }
    if (!_pack.ok()) { renderNoMap(display); return 5000; }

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

    drawContacts(display);
    if (gps) drawMe(display, lat, lon);
    drawScale(display);
    drawCorner(display);
    if (_error) message(display, "Map read error");
    // Following you: look again every few seconds (an unchanged frame doesn't refresh the panel).
    return _follow && gps ? 5000 : 60000;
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
  bool _follow = true, _zoom_mode = false;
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

  void followMe() {
    int32_t lat, lon;
    if (_task->currentLocation(lat, lon)) { _follow = true; toWorld(lat, lon, _view.z, _view.cx, _view.cy); }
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
      d.setColor(UIColor::window_bkg); d.fillRect(x - 6, y - 6, 13, 13);
      d.setColor(UIColor::primary_txt);
      d.drawRect(x - 5, y - 5, 11, 11); d.drawRect(x - 4, y - 4, 9, 9);   // a square ring: crisp on 1-bit
      d.fillRect(x - 1, y - 1, 3, 3);
      return;
    }
    // Off screen: a filled arrowhead on the edge pointing to you.
    int32_t wx, wy; toWorld(lat, lon, _view.z, wx, wy);
    const float dx = (float)(wx - _view.cx), dy = (float)(wy - _view.cy);
    const float a = atan2f(dy, dx);
    const float ex = _w / 2 + cosf(a) * (_w / 2 - 8), ey = _h / 2 + sinf(a) * (_h / 2 - 8);
    d.setColor(UIColor::primary_txt);
    for (int r = 0; r < 7; r++) {      // a short fan of lines makes the arrowhead
      const float bx = ex - cosf(a) * r, by = ey - sinf(a) * r;
      const float px = -sinf(a) * r * 0.6f, py = cosf(a) * r * 0.6f;
      int x0 = (int)(bx - px), y0 = (int)(by - py), x1 = (int)(bx + px), y1 = (int)(by + py);
      const int steps = abs(x1 - x0) > abs(y1 - y0) ? abs(x1 - x0) : abs(y1 - y0);
      for (int s = 0; s <= steps; s++) {
        const int xx = steps ? x0 + (x1 - x0) * s / steps : x0, yy = steps ? y0 + (y1 - y0) * s / steps : y0;
        d.fillRect(xx, yy, 1, 1);
      }
    }
  }

  void drawScale(DisplayDriver& d) {
    // Metres per pixel at the centre latitude.
    const float n = (float)(256L << _view.z);
    const float lat = atanf(sinhf((float)M_PI * (1.0f - 2.0f * (float)_view.cy / n)));   // radians
    const float mpp = 2.0f * (float)M_PI * 6378137.0f / n * cosf(lat);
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
