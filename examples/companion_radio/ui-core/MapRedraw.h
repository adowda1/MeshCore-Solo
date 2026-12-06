#pragma once
// "Map redraw" setting, shared by the three map views (Trail map, Tools > Map, Home mini map).
// On move (0): the view sleeps (60 s) and redrawDue() wakes it once you, or the trail's end, have moved
// MOVE_M from what was last drawn, or the trail grew. A timed option: the view returns that interval.
#include <Arduino.h>
#include "../NodePrefs.h"
#include "../Trail.h"
#include "../GeoUtils.h"

struct MapRedraw {
  static const uint32_t MOVE_M = 10;
  static const uint32_t IDLE_MS = 60000;

  static bool onMove(const NodePrefs* p) { return !p || NodePrefs::mapRedrawSecs(p->map_redraw_idx) == 0; }
  // What render() returns for the map case.
  static int interval(const NodePrefs* p) {
    uint16_t s = p ? NodePrefs::mapRedrawSecs(p->map_redraw_idx) : 0;
    return s ? (int)s * 1000 : (int)IDLE_MS;
  }

  // What the last frame showed.
  void drawn(bool gps, int32_t lat, int32_t lon, const TrailStore& t) {
    _gps = gps; _lat = lat; _lon = lon;
    _count = t.count(); _seq = t.seq();
    TrailPoint pt;
    _pend = t.pendingPoint(pt);
    if (_pend) { _plat = pt.lat_1e6; _plon = pt.lon_1e6; }
  }

  // True when the frame is stale: polled every loop, so a 1 s throttle first.
  bool due(const NodePrefs* p, bool gps, int32_t lat, int32_t lon, const TrailStore& t) {
    if (!onMove(p)) return false;
    uint32_t now = millis();
    if (now - _last_ms < 1000) return false;
    _last_ms = now;
    if (gps != _gps) return true;
    if (gps && far(lat, lon, _lat, _lon)) return true;
    if ((uint32_t)t.count() != _count || t.seq() != _seq) return true;
    TrailPoint pt;
    bool pend = t.pendingPoint(pt);
    if (pend != _pend) return true;
    return pend && far(pt.lat_1e6, pt.lon_1e6, _plat, _plon);
  }

private:
  static bool far(int32_t la, int32_t lo, int32_t la2, int32_t lo2) {
    return geo::haversineKm(la, lo, la2, lo2) * 1000.0f >= (float)MOVE_M;
  }
  bool _gps = false, _pend = false;
  int32_t _lat = 0, _lon = 0, _plat = 0, _plon = 0;
  uint32_t _count = 0, _seq = 0, _last_ms = 0;
};
