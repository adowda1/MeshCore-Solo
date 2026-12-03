#include <gtest/gtest.h>

// The compass's heading smoothing (ui-core/HeadingFilter.h): the receiver's
// course over ground averaged as a direction, so it wraps through north.
#include "../../examples/companion_radio/ui-core/HeadingFilter.h"

namespace {

int heading(const HeadingFilter& f) { int d = -1; f.heading(d); return d; }
// Smallest angle between two headings.
int apart(int a, int b) { int d = ((a - b) % 360 + 360) % 360; return d > 180 ? 360 - d : d; }

TEST(HeadingFilter, NothingUntilMoving) {
  HeadingFilter f;
  int d;
  f.add(0.5f, 123.0f, 1000);   // standing: the course is noise
  EXPECT_FALSE(f.heading(d));
  float kmh;
  EXPECT_TRUE(f.speed(kmh, 1000));   // the speed is still there to show
  f.add(4.5f, 123.0f, 2000);
  EXPECT_TRUE(f.heading(d));
  EXPECT_EQ(d, 123);
}

TEST(HeadingFilter, AveragesAcrossNorth) {
  HeadingFilter f;
  uint32_t t = 1000;
  for (int i = 0; i < 20; i++, t += 1000) f.add(5.0f, i % 2 ? 350.0f : 10.0f, t);
  EXPECT_LE(apart(heading(f), 0), 5);   // a plain average of 350 and 10 would say 180
}

TEST(HeadingFilter, TurnsThroughNorthTheShortWay) {
  HeadingFilter f;
  uint32_t t = 1000;
  f.add(5.0f, 340.0f, t);
  for (int i = 0; i < 10; i++) {
    t += 1000;
    f.add(5.0f, 20.0f, t);
    const int h = heading(f);
    EXPECT_TRUE(h >= 340 || h <= 20) << h;   // never via south
  }
  EXPECT_LE(apart(heading(f), 20), 2);
}

TEST(HeadingFilter, HoldsWhenStopped) {
  HeadingFilter f;
  f.add(5.0f, 90.0f, 1000);
  for (uint32_t t = 2000; t <= 10000; t += 1000) f.add(0.3f, 270.0f, t);   // stopped, course wandering
  EXPECT_EQ(heading(f), 90);
  EXPECT_TRUE(f.held(10000));
  EXPECT_EQ(f.ageMs(10000), 9000u);
}

TEST(HeadingFilter, StartsAfreshAfterAStop) {
  HeadingFilter f;
  f.add(5.0f, 90.0f, 1000);
  f.add(5.0f, 200.0f, 1000 + HeadingFilter::RESEED_MS + 1000);   // turned while standing
  EXPECT_EQ(heading(f), 200);
}

TEST(HeadingFilter, SmoothsOneStraySample) {
  HeadingFilter f;
  uint32_t t = 1000;
  for (int i = 0; i < 5; i++, t += 1000) f.add(4.0f, 45.0f, t);
  f.add(4.0f, 135.0f, t);   // one fix 90 degrees off
  const int h = heading(f);
  EXPECT_GT(h, 45);
  EXPECT_LT(h, 90);   // pulled, not swung
}

TEST(HeadingFilter, SpeedGoesStale) {
  HeadingFilter f;
  f.add(5.0f, 0.0f, 1000);
  float kmh;
  EXPECT_TRUE(f.speed(kmh, 2000));
  EXPECT_FLOAT_EQ(kmh, 5.0f);
  EXPECT_FALSE(f.speed(kmh, 1000 + HeadingFilter::LIVE_MS));
}

}  // namespace
