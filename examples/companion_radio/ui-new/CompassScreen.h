#pragma once
// Tools › Compass. A heading-up compass card, as if held in the hand: it turns
// under a fixed mark at the top (the way you're going), N picked out in black.
// Beside it (under it on a portrait panel): the heading in large figures with
// its 16-point name, the speed, and the GPS state.
//
// There is no magnetometer: the heading is the GPS receiver's own course over
// ground (CourseEngine::liveHeading(), the RMC course smoothed by
// HeadingFilter), so it needs you moving -- about 2 km/h or more. Standing
// still the last one is held: the ring dotted, the mark hollow, and "Held 20s"
// under the figures. Before there has ever been one, a hint to walk.
//
// Redraws: a frame every half second while moving (a fix shows soon after it
// comes), a second otherwise; the e-ink skips a frame that's unchanged
// (EinkGfxDisplay's frame hash), so the panel refreshes only when something on
// it moves. The heading moves in steps of STEP_DEG or more and the speed in
// whole units, so a walk's wavering doesn't refresh it every fix. The screen
// asks for live frames (UIScreen::liveFrames()): no full-refresh flash every
// ten frames while you walk with it. The GPS stays awake while it's open
// (UITask's keep-awake list).
//
// With somewhere to go (the next bend of a route followed or of Track back, else
// the Locator target) its flag sits on the card at its bearing; without a
// heading its bearing is spelled out instead.

#include "../GeoUtils.h"
#include "icons.h"     // miniIconScale(), the goal's flag
#include "InfoKit.h"   // info::circle / line / arrow

class CompassScreen : public UIScreen {
  UITask* _task;
  int _shown = -1;   // the heading on screen, -1 = none

  // A walk's course wavers a degree or two from fix to fix: a move smaller
  // than this leaves the figures, and so the panel, alone.
  static const int STEP_DEG = 3;

  // Where you're headed, if anywhere: its bearing from here.
  bool goalBearing(int& deg) const {
    int32_t la, lo, mla, mlo;
    if (!_task->currentLocation(mla, mlo) || !_task->core().goalPos(la, lo)) return false;
    deg = geo::bearingDeg(mla, mlo, la, lo);
    return true;
  }

  // 16 points (WSW): finer than geo::bearingCardinal's 8, for a compass.
  static const char* point16(int deg) {
    static const char* const P[16] = { "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                       "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW" };
    return P[((deg * 2 + 22) / 45) % 16];
  }

  void gpsState(char* b, int n, bool fix) const {
    UiCore& c = _task->core();
    const int sats = c.course.satellites();
    if (!c.gpsAvailable())    snprintf(b, n, "No GPS");
    else if (!c.gpsEnabled()) snprintf(b, n, "GPS off");
    else if (!fix)            snprintf(b, n, "No fix");
    else if (sats > 0)        snprintf(b, n, "%d sats", sats);
    else                      snprintf(b, n, "GPS fix");
  }

  static void fmtHeld(char* b, int n, uint32_t ms) {
    const unsigned long s = ms / 1000;
    if (s < 10)        snprintf(b, n, "Held");
    else if (s < 60)   snprintf(b, n, "Held %lus", s / 10 * 10);   // tens: a refresh every 10 s, not every 1
    else if (s < 3600) snprintf(b, n, "Held %lum", s / 60);
    else               snprintf(b, n, "Held %luh", s / 3600);
  }

  static int px(int cx, float r, float a) { return cx + (int)lroundf(r * sinf(a)); }
  static int py(int cy, float r, float a) { return cy - (int)lroundf(r * cosf(a)); }

  // Centred in [x0, x0 + w), ellipsized past it.
  static void centred(DisplayDriver& d, int x0, int w, int y, const char* s) {
    const int tw = d.getTextWidth(s);
    if (tw <= w) { d.setCursor(x0 + (w - tw) / 2, y); d.print(s); }
    else d.drawTextEllipsized(x0, y, w, s);
  }

  static int markH(DisplayDriver& d) { return 3 * miniIconScale(d) + 2; }

  // The card round (cx, cy), radius r, heading-up: `hdg` under the fixed mark
  // over the ring's top. Held: the ring dotted and the mark hollow.
  void drawCard(DisplayDriver& d, int cx, int cy, int r, int hdg, bool held, bool have_goal, int goal) {
    const int s = miniIconScale(d), t = d.sepH(), lh = d.getLineHeight(), cw = d.getCharWidth();
    const float k = (float)M_PI / 180.0f;
    if (held) info::circle(d, cx, cy, r, 3);
    else { info::circle(d, cx, cy, r); info::circle(d, cx, cy, r - t); }

    // Ticks every 30 degrees, longer at N E S W.
    const int major = 4 * s + 1, minor = 2 * s;
    for (int deg = 0; deg < 360; deg += 30) {
      const float a = (deg - hdg) * k;
      const int len = deg % 90 ? minor : major;
      info::line(d, px(cx, r - 1, a), py(cy, r - 1, a), px(cx, r - len, a), py(cy, r - len, a));
    }
    // N E S W inside the ticks; N white on black, the one to find at a glance.
    const int rl = r - major - 2 - (cw > lh ? cw : lh) / 2;
    static const char* const L[4] = { "N", "E", "S", "W" };
    for (int i = 0; i < 4; i++) {
      const float a = (i * 90 - hdg) * k;
      const int x = px(cx, rl, a) - cw / 2, y = py(cy, rl, a) - lh / 2;
      if (i == 0) { d.fillRect(x - 2, y - 1, cw + 4, lh + 2); d.setColor(UIColor::window_bkg); }
      d.setCursor(x, y);
      d.print(L[i]);
      d.setColor(UIColor::primary_txt);
    }
    // The goal's flag, a line inside the letters at its bearing.
    if (have_goal) {
      const int iw = ICON_MAP_TARGET.w * s;
      const float a = (goal - hdg) * k;
      const int rg = rl - lh > iw ? rl - lh : rl;
      const int x = px(cx, rg, a) - iw / 2, y = py(cy, rg, a) - lh / 2;
      d.setColor(UIColor::window_bkg);
      d.fillRect(x - s, y, iw + 2 * s, lh);
      d.setColor(UIColor::primary_txt);
      miniIconDraw(d, x, y, ICON_MAP_TARGET);
    }
    // You, at the centre, going up.
    info::arrow(d, cx, cy, r / 4, 0);
    // The mark over the ring's top: a triangle, its tip on the ring.
    const int h = markH(d);
    for (int i = 0; i < h; i++) {
      const int half = h - 1 - i, y = cy - r - h + i;
      if (held && i > 0 && half > 0) { d.fillRect(cx - half, y, 1, 1); d.fillRect(cx + half, y, 1, 1); }
      else d.fillRect(cx - half, y, 2 * half + 1, 1);
    }
  }

public:
  CompassScreen(UITask* task) : _task(task) {}
  void onShow() override { _shown = -1; }
  bool liveFrames() const override { return true; }

  int render(DisplayDriver& d) override {
    d.setTextSize(1);
    d.setColor(UIColor::primary_txt);
    drawScreenHeader(d, "Compass");

    const int W = d.width(), H = d.height(), top = d.listStart();
    const int step = d.lineStep(), cw = d.getCharWidth();
    CourseEngine& ce = _task->core().course;

    int32_t lat, lon;
    const bool fix = _task->currentLocation(lat, lon);
    int hdg;
    uint32_t age = 0;
    const bool have = ce.liveHeading(hdg, age);
    const bool held = age >= HeadingFilter::LIVE_MS;
    int goal;
    const bool have_goal = goalBearing(goal);
    char st[24];
    gpsState(st, sizeof(st), fix);

    if (!have) {   // nothing yet: what it takes to get one
      _shown = -1;
      char tg[24] = "";
      if (have_goal) snprintf(tg, sizeof(tg), "Target %d %s", goal, geo::bearingCardinal(goal));
      const char* lines[4] = { fix ? "Walk a few steps" : "No GPS fix",
                               fix ? "to get a heading" : (strcmp(st, "No fix") ? st : "Searching..."),
                               fix ? st : "", tg };
      int y = top + (H - top - 4 * step) / 2;
      for (int i = 0; i < 4; i++, y += step) {
        if (i == 2) y += step / 2;   // a gap under the message
        centred(d, 2, W - 4, y, lines[i]);
      }
      return 1000;
    }
    if (_shown < 0 || held || abs(geo::turnDeg(hdg, _shown)) >= STEP_DEG) _shown = hdg;

    // The lines beside the card: speed, GPS state, held.
    char spd[16] = "", hl[16] = "";
    float kmh;
    if (ce.groundSpeed(kmh)) {
      const bool imp = _task->useImperial();
      const int v = kmh < HeadingFilter::MIN_KMH ? 0 : (int)(kmh * (imp ? 0.621371f : 1.0f) + 0.5f);
      snprintf(spd, sizeof(spd), "%d %s", v, imp ? "mph" : "km/h");
    }
    if (held) fmtHeld(hl, sizeof(hl), age);
    const char* small[3] = { spd, st, hl };

    // The figures: the largest that fit, the worst case ("359", "WSW") so
    // nothing shifts as the heading turns. A portrait panel sets them under
    // the card, as wide as the screen; a landscape one beside it.
    const bool stacked = H > W;
    const int mh = markH(d);
    int r = stacked ? (W - 6) / 2 : (H - top - mh - 2) / 2;
    if (!stacked && r > W / 4) r = W / 4;
    const int col_x = stacked ? 2 : 3 + 2 * r + 2 * cw / 3 + 2;
    const int col_w = W - col_x - 2;
    static const uint8_t SIZES[4][2] = { { 3, 2 }, { 2, 2 }, { 2, 1 }, { 1, 1 } };
    int big = 1, card = 1, num_w = 0, deg_r = 2, line_w = 0, big_h = 0, card_h = 0, block_h = 0;
    for (int i = 0; i < 4; i++) {
      big = SIZES[i][0]; card = SIZES[i][1];
      d.setTextSize(big);
      num_w = d.getTextWidth("359"); big_h = d.getLineHeight();
      d.setTextSize(card);
      card_h = d.getLineHeight();
      deg_r = big_h / 10 < 2 ? 2 : big_h / 10;
      line_w = num_w + 2 * deg_r + 4 + 4 + d.getTextWidth("WSW");
      block_h = big_h + 3 + 3 * step;
      d.setTextSize(1);
      if (line_w <= col_w && (stacked || block_h <= H - top)) break;
    }
    if (stacked) {   // the card as large as what's left over the figures allows
      const int rmax = (H - top - mh - block_h - 8) / 2;
      if (r > rmax) r = rmax;
    }
    const int cx = stacked ? W / 2 : 3 + r;
    const int cy = top + mh + r + (stacked ? 1 : (H - top - mh - 2 * r - 1) / 2);
    drawCard(d, cx, cy, r, _shown, held, have_goal, goal);

    const int area_y = stacked ? cy + r + 4 : top;
    int y = area_y + (H - area_y - block_h) / 2;
    int x = col_x + (col_w - line_w) / 2;
    char num[8];
    snprintf(num, sizeof(num), "%d", _shown);
    d.setTextSize(big);
    d.setCursor(x + num_w - d.getTextWidth(num), y);   // right-aligned: the digits don't wander
    d.print(num);
    x += num_w + 2;
    info::circle(d, x + deg_r, y + deg_r + 1, deg_r);   // the degree sign
    if (deg_r >= 3) info::circle(d, x + deg_r, y + deg_r + 1, deg_r - 1);
    x += 2 * deg_r + 2 + 4;
    d.setTextSize(card);
    d.setCursor(x, y + big_h - card_h);   // on the figures' baseline
    d.print(point16(_shown));
    d.setTextSize(1);
    y += big_h + 3;
    for (int i = 0; i < 3; i++, y += step) centred(d, col_x, col_w, y, small[i]);
    return held ? 1000 : 500;
  }

  bool handleInput(char c) override {
    if (c == KEY_CANCEL) { _task->leaveTool(); return true; }
    return true;
  }
};
