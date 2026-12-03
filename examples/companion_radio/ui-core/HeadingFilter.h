#pragma once
// A compass heading from the GPS receiver's own speed and course over ground
// (NMEA RMC, once a second), for a compass that should feel live: each moving
// sample pulls the heading part of the way towards it -- an average of the
// direction as a vector (sin, cos), so 359 and 1 average to 0, not 180.
// Faster pulls harder: a bike's course is clean, a walk's wanders ±10-20°.
//
// Under MIN_KMH the receiver's course is noise (standing still it points
// anywhere), so those samples only update the speed: the last heading is held,
// and how long it's been held is there to show. After a stop of RESEED_MS the
// next moving sample starts afresh, so a turn made while standing shows at once
// instead of swinging round over several seconds.
//
// Pure (time passed in), so the host tests can drive it.

#include <math.h>
#include <stdint.h>

class HeadingFilter {
public:
  static constexpr float    MIN_KMH   = 1.8f;    // walking is 4-5
  static constexpr uint32_t LIVE_MS   = 3000;    // no moving sample this long: held
  static constexpr uint32_t RESEED_MS = 5000;

  void add(float kmh, float course_deg, uint32_t now) {
    _kmh = kmh; _kmh_ms = now; _have_kmh = true;
    if (!(kmh >= MIN_KMH)) return;
    const float a = course_deg * (float)M_PI / 180.0f, x = sinf(a), y = cosf(a);
    if (_deg < 0 || now - _ms > RESEED_MS) { _x = x; _y = y; }
    else { const float k = gain(kmh); _x += k * (x - _x); _y += k * (y - _y); }
    _ms = now;
    // Two samples near opposite (a U-turn) can all but cancel: keep the last
    // heading until the next one settles it, rather than a random angle.
    if (_x * _x + _y * _y < 0.01f) return;
    float d = atan2f(_x, _y) * 180.0f / (float)M_PI;
    if (d < 0) d += 360.0f;
    _deg = (int)(d + 0.5f) % 360;
  }

  // The heading 0..359, false before the first moving sample.
  bool heading(int& deg) const { if (_deg < 0) return false; deg = _deg; return true; }
  // How long since the last moving sample (ms); the heading is held past LIVE_MS.
  uint32_t ageMs(uint32_t now) const { return now - _ms; }
  bool held(uint32_t now) const { return ageMs(now) >= LIVE_MS; }
  // The receiver's last speed, false when there's none within LIVE_MS.
  bool speed(float& kmh, uint32_t now) const {
    if (!_have_kmh || now - _kmh_ms >= LIVE_MS) return false;
    kmh = _kmh; return true;
  }

  // How far one sample pulls: 0.3 at walking pace up to 0.8 at 22 km/h+.
  static float gain(float kmh) {
    const float k = 0.3f + (kmh - MIN_KMH) * 0.025f;
    return k < 0.3f ? 0.3f : k > 0.8f ? 0.8f : k;
  }

private:
  float    _x = 0, _y = 0;      // the smoothed direction, (sin, cos)
  int      _deg = -1;           // -1 = never moved
  uint32_t _ms = 0;             // last moving sample
  float    _kmh = 0;
  uint32_t _kmh_ms = 0;
  bool     _have_kmh = false;
};
