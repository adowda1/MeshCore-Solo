#include <gtest/gtest.h>

// Sunrise / sunset / moon times (ui-core/SunMoon.h) against a reference almanac
// (astral for the sun, ephem for the moon), Villa Rica GA (33.732, -84.919).
// Each row: local day start / end (UTC), then the reference sunrise, sunset,
// civil dawn, dusk, solar noon, moonrise, moonset and the moon's illuminated %
// at the day's middle. Rows cover summer, winter and the spring DST change.
#include "../../examples/companion_radio/ui-core/SunMoon.h"

namespace {

const float LAT = 33.732f, LON = -84.919f;

struct Row { uint32_t t0, t1, rise, set, dawn, dusk, noon, mrise, mset; int pct; };
const Row ROWS[] = {
  { 1782014400u, 1782100800u, 1782037790u, 1782089595u, 1782036011u, 1782091374u, 1782063683u, 1782063224u, 1782018756u, 48 },
  { 1796274000u, 1796360400u, 1796300897u, 1796337039u, 1796299226u, 1796338710u, 1796318956u, 1796282601u, 1796324752u, 25 },
  { 1772946000u, 1773028800u, 1772971163u, 1773013310u, 1772969642u, 1773014833u, 1772992232u, 0u,          1772979985u, 75 },
};

TEST(SunMoon, SunTimesWithinTwoMinutes) {
  for (const Row& r : ROWS) {
    const sunmoon::Sun s = sunmoon::sunDay((r.t0 + r.t1) / 2, LAT, LON);
    EXPECT_NEAR((double)s.rise, (double)r.rise, 120);
    EXPECT_NEAR((double)s.set,  (double)r.set,  120);
    EXPECT_NEAR((double)s.dawn, (double)r.dawn, 120);
    EXPECT_NEAR((double)s.dusk, (double)r.dusk, 120);
    EXPECT_NEAR((double)s.noon, (double)r.noon, 120);
    EXPECT_EQ(s.polar, 0);
  }
}

TEST(SunMoon, MoonRiseSetAndIllumination) {
  for (const Row& r : ROWS) {
    uint32_t rise, set;
    sunmoon::moonRiseSet(r.t0, r.t1, LAT, LON, rise, set);
    if (r.mrise) EXPECT_NEAR((double)rise, (double)r.mrise, 180); else EXPECT_EQ(rise, 0u);
    EXPECT_NEAR((double)set, (double)r.mset, 180);
    int pct, idx;
    sunmoon::moonPhase((r.t0 + r.t1) / 2, pct, idx);
    EXPECT_NEAR(pct, r.pct, 2);
  }
}

TEST(SunMoon, PhaseNames) {
  int pct, idx;
  sunmoon::moonPhase(1782057600u, pct, idx);   // 2026-06-21 16:00 UTC, six hours before first quarter
  EXPECT_STREQ(sunmoon::PHASE_NAME[idx], "First quarter");
}

TEST(SunMoon, PolarDayAndNight) {
  // Tromso (69.65 N, 18.96 E): the midnight sun in June, the polar night in December.
  sunmoon::Sun s = sunmoon::sunDay(1782043200u, 69.65f, 18.96f);
  EXPECT_EQ(s.polar, 2);
  EXPECT_EQ(s.rise, 0u);
  s = sunmoon::sunDay(1796284542u, 69.65f, 18.96f);
  EXPECT_EQ(s.polar, 1);
  EXPECT_EQ(s.set, 0u);
}

}  // namespace
