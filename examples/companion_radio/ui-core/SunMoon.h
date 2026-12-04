#pragma once
// Sun and Moon times for a place and a day, from the clock alone (no almanac,
// no network). Pure math, no Arduino or display: host-tested in
// test/test_sun_moon against a reference almanac.
//
// Sun: the NOAA solar calculator (mean longitude / anomaly, equation of centre,
// declination, equation of time), the event hour angle refined three times at
// the event's own instant. Good to about a minute at mid latitudes.
// Moon: Schlyter's low-precision position (only the biggest perturbation terms, about
// 0.3 deg) -- phase to a fraction of a percent; rise / set found by stepping the
// altitude hour by hour and refining the crossing, good to a minute or two.
//
// All times are unix UTC seconds; 0 means "doesn't happen". lat / lon are
// degrees, north / east positive. The caller turns them into local time.

#include <stdint.h>
#include <math.h>

namespace sunmoon {

static const double J2000_UNIX = 946728000.0;   // 2000-01-01 12:00 UTC
static const float  PI_F  = 3.14159265f;
static const float  D2R   = PI_F / 180.0f;

// Degrees (any size, reduced in double so the big angle rates keep their
// precision) to radians.
static inline float rad(double deg) { deg -= 360.0 * (long)(deg / 360.0); return (float)deg * D2R; }

// asin / acos by atan2 (already linked for the compass): saves two libm routines.
static inline float asin2(float x) { return atan2f(x, sqrtf(1 - x * x)); }
static inline float acos2(float x) { return atan2f(sqrtf(1 - x * x), x); }

struct SunEq { float decl, eot_s; };   // declination (rad), equation of time (seconds)

static inline SunEq sunEq(uint32_t t) {
  const double d = ((double)t - J2000_UNIX) / 86400.0;
  const float L0 = rad(280.46646 + 0.98564736 * d);
  const float M  = rad(357.52911 + 0.98560028 * d);
  const float om = rad(125.04 - 0.05295377 * d);
  const float C = sinf(M) * 1.9146f + sinf(2 * M) * 0.019993f;
  const float lam = L0 + (C - 0.00569f - 0.00478f * sinf(om)) * D2R;
  const float eps = (23.4393f + 0.00256f * cosf(om)) * D2R;
  SunEq q;
  q.decl = asin2(sinf(eps) * sinf(lam));
  const float e = 0.016709f, y = 0.043031f;   // y: tan^2(eps / 2), steady to 1e-5
  const float eot = y * sinf(2 * L0) - 2 * e * sinf(M) + 4 * e * y * sinf(M) * cosf(2 * L0);   // later terms: under a second
  q.eot_s = eot / D2R * 240.0f;   // radians -> degrees -> 4 min per degree
  return q;
}

struct Sun {
  uint32_t noon, rise, set, dawn, dusk;   // dawn / dusk: civil twilight (sun 6 deg down)
  uint8_t  polar;                         // 0 normal, 1 sun stays down, 2 sun stays up
};

// The sun's day around `t_mid` (any instant of the local day, say its middle).
static inline Sun sunDay(uint32_t t_mid, float lat, float lon) {
  Sun s = { 0, 0, 0, 0, 0, 0 };
  const int32_t lon_s = (int32_t)lroundf(lon * 240.0f);                    // east of Greenwich
  const int64_t base = ((int64_t)t_mid + lon_s) / 86400 * 86400 + 43200 - lon_s;   // mean solar noon
  float eot = 0;
  for (int i = 0; i < 2; i++) eot = sunEq((uint32_t)(base - (int32_t)eot)).eot_s;
  const int64_t noon = base - (int32_t)lroundf(eot);
  s.noon = (uint32_t)noon;
  const float sl = sinf(lat * D2R), cl = cosf(lat * D2R);
  static const float COSZ[2] = { -0.014544f, -0.104528f };   // 90.833 and 96 deg from the zenith
  for (int k = 0; k < 4; k++) {
    const float cz = COSZ[k >> 1];
    const int dir = (k & 1) ? 1 : -1;
    int64_t t = noon;
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
      const SunEq q = sunEq((uint32_t)t);
      const float c = (cz - sl * sinf(q.decl)) / (cl * cosf(q.decl));
      if (c > 1.0f || c < -1.0f) {
        ok = false;
        if (k < 2) s.polar = c > 1.0f ? 1 : 2;
        break;
      }
      const float ha = acos2(c) / D2R * 240.0f;   // seconds of time from solar noon
      t = base - (int32_t)lroundf(q.eot_s) + dir * (int32_t)lroundf(ha);
    }
    if (!ok) continue;
    uint32_t* out = k == 0 ? &s.rise : k == 1 ? &s.set : k == 2 ? &s.dawn : &s.dusk;
    *out = (uint32_t)t;
  }
  return s;
}

// ── Moon ────────────────────────────────────────────────────────────────────
struct MoonPos { float ra, dec, elong; };   // radians; elong = moon's longitude minus the sun's

static inline MoonPos moonPos(uint32_t t) {
  const double d = ((double)t - J2000_UNIX) / 86400.0 + 1.5;   // Schlyter's epoch, 1999-12-31 0h
  const float N = rad(125.1228 - 0.0529538083 * d), w = rad(318.0634 + 0.1643573223 * d);
  const float M = rad(115.3654 + 13.0649929509 * d), Ms = rad(356.0470 + 0.9856002585 * d);
  const float Ls = rad(638.9874 + 0.98564736 * d), Lm = N + w + M;
  const float D = Lm - Ls, F = Lm - N, e = 0.0549f;
  float E = M + e * sinf(M) * (1 + e * cosf(M));
  E -= (E - e * sinf(E) - M) / (1 - e * cosf(E));
  const float v = atan2f(sqrtf(1 - e * e) * sinf(E), cosf(E) - e) + w;
  const float ci = 0.995972f, si = 0.089672f;   // inclination 5.1454 deg
  const float xh = cosf(N) * cosf(v) - sinf(N) * sinf(v) * ci;
  const float yh = sinf(N) * cosf(v) + cosf(N) * sinf(v) * ci;
  const float zh = sinf(v) * si;
  float lon = atan2f(yh, xh), lat = atan2f(zh, sqrtf(xh * xh + yh * yh));
  lon += D2R * (-1.274f * sinf(M - 2 * D) + 0.658f * sinf(2 * D) - 0.186f * sinf(Ms) - 0.059f * sinf(2 * M - 2 * D)
                - 0.057f * sinf(M - 2 * D + Ms) + 0.053f * sinf(M + 2 * D));
  lat += D2R * (-0.173f * sinf(F - 2 * D));
  const float eps = rad(23.4393 - 3.563e-7 * d);
  const float cb = cosf(lat);
  MoonPos p;
  p.ra  = atan2f(cb * sinf(lon) * cosf(eps) - sinf(lat) * sinf(eps), cb * cosf(lon));
  p.dec = asin2(cb * sinf(lon) * sinf(eps) + sinf(lat) * cosf(eps));
  p.elong = lon - (Ls + D2R * (1.915f * sinf(Ms) + 0.020f * sinf(2 * Ms)));
  return p;
}

static const char* const PHASE_NAME[8] = { "New moon", "Waxing crescent", "First quarter", "Waxing gibbous",
                                           "Full moon", "Waning gibbous", "Last quarter", "Waning crescent" };

// Illuminated share of the disc (0..100) and the phase's index into PHASE_NAME.
static inline void moonPhase(uint32_t t, int& pct, int& idx) {
  const MoonPos p = moonPos(t);
  pct = (int)lroundf((1 - cosf(p.elong)) * 50.0f);
  float diff = p.elong / D2R;
  diff -= 360.0f * floorf(diff / 360.0f);
  const int q = (int)((diff + 9.0f) / 90.0f);
  idx = (diff + 9.0f - q * 90.0f < 18.0f) ? (q % 4) * 2 : ((int)(diff / 90.0f) % 4) * 2 + 1;
}

// Moon's altitude's sine, less the rise / set threshold (the centre +0.125 deg
// up: the upper limb, refraction and parallax together).
static inline float moonAlt(uint32_t t, float sl, float cl, float lon) {
  const MoonPos p = moonPos(t);
  const float gmst = rad(280.46061837 + 360.98564736629 * (((double)t - J2000_UNIX) / 86400.0));
  return sl * sinf(p.dec) + cl * cosf(p.dec) * cosf(gmst + lon * D2R - p.ra) - 0.002182f;
}

// The first moonrise and moonset in [t0, t1) (0: none then).
static inline void moonRiseSet(uint32_t t0, uint32_t t1, float lat, float lon, uint32_t& rise, uint32_t& set) {
  rise = set = 0;
  const float sl = sinf(lat * D2R), cl = cosf(lat * D2R);
  uint32_t ta = t0;
  float fa = moonAlt(ta, sl, cl, lon);
  while (ta < t1 && !(rise && set)) {
    uint32_t tb = ta + 3600 < t1 ? ta + 3600 : t1;
    float fb = moonAlt(tb, sl, cl, lon);
    if ((fa < 0) != (fb < 0)) {
      uint32_t a = ta, b = tb;
      float ga = fa, gb = fb;
      for (int i = 0; i < 3; i++) {   // regula falsi: the altitude is near enough a straight line over an hour
        const uint32_t m = a + (uint32_t)lroundf((float)(b - a) * ga / (ga - gb));
        const float gm = moonAlt(m, sl, cl, lon);
        if ((gm < 0) == (ga < 0)) { a = m; ga = gm; } else { b = m; gb = gm; }
      }
      const uint32_t t = a + (uint32_t)lroundf((float)(b - a) * ga / (ga - gb));
      if (fb >= 0) { if (!rise && t < t1) rise = t; } else if (!set && t < t1) set = t;
    }
    ta = tb; fa = fb;
    if (tb == t1) break;
  }
}

}  // namespace sunmoon
