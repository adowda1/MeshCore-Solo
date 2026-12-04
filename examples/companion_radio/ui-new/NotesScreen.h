#pragma once
// Tools > System > Notes (FEAT_TILE_MAP): offline text notes from /notes/notes.txt on the QSPI flash, uploaded
// over USB with the map's uploader (MyMeshMapTiles.h, target 1). Included by UITask.cpp after TileMapScreen.h.
//
// File: "# Title" starts a topic, "## Sub" a sub-section (underlined), the rest is plain text, word-wrapped here.
// Keys: topic list -- Up/Down move, Enter opens, Back leaves. Reading -- Down/Enter next page, Up previous page,
// Back to the topics.
//
// Memory: only a topic index (MAX_TOPICS file offsets) is kept. The file is opened for each read (a topic's title,
// or one page of at most 511 bytes into FullscreenMsgView's wrap scratch) and closed again, so the QSPI chip is
// idle between key presses. Nothing redraws on a timer: the panel only changes when a key does.

class NotesScreen : public UIScreen {
public:
  static constexpr const char* PATH = "/notes/notes.txt";
  static const int MAX_TOPICS = 40;

  explicit NotesScreen(UITask* task) : _task(task) {}

  void onShow() override {
    _view = false; _sel = _scroll = 0; _n = 0; _size = 0; _synth = false;
    DataStore* ds = the_mesh.getDataStore();
    FILESYSTEM* fs = ds ? ds->getSecondaryFS() : nullptr;
    if (!fs || !fs->exists(PATH)) return;
    File f = ds->openRead(fs, PATH);
    if (f) {
      _size = f.size();
      uint8_t b[256]; uint32_t o = 0, ls = 0; bool bol = true, capped = false, pre = false; char c0 = 0; int pos = 0;
      int n = f.read(b, 3);
      if (n == 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) o = 3;   // UTF-8 BOM
      const uint32_t base = o;
      if (f.seek(o))
        for (; (n = f.read(b, sizeof(b))) > 0; o += n)
          for (int k = 0; k < n; k++) {
            if (bol) { ls = o + k; c0 = b[k]; pos = 1; bol = false; if (c0 > ' ' && c0 != '#' && !_n) pre = true; }
            else if (pos++ == 1 && c0 == '#') {
              if (b[k] != ' ') { if (!_n) pre = true; }
              else {
                if (!_n && pre) { _off[_n++] = base; _synth = true; }   // text before the first "# ": topic "Notes"
                if (_n < MAX_TOPICS) _off[_n++] = ls;
                else if (!capped) { _off[MAX_TOPICS] = ls; capped = true; }   // where the last kept topic ends
              }
            }
            if (b[k] == '\n') bol = true;
          }
      if (!_n && pre) { _off[_n++] = base; _synth = true; }   // no "# " lines: the whole file is one topic
      if (!capped) _off[_n] = _size;
    }
    f.close();
  }

  bool handleInput(char c) override {
    if (c == KEY_CANCEL) {
      if (_view) _view = false; else _task->leaveTool();
      return true;
    }
    if (!_n) return false;
    if (!_view) {
      if (c == KEY_UP)   { _sel = _sel > 0 ? _sel - 1 : _n - 1; return true; }
      if (c == KEY_DOWN) { _sel = _sel < _n - 1 ? _sel + 1 : 0; return true; }
      if (c == KEY_ENTER) { openTopic(); return true; }
      return false;
    }
    if (c == KEY_UP) { _req = -1; return true; }
    if (c == KEY_DOWN || c == KEY_ENTER) { if (_more) _req = 1; return true; }
    return false;
  }

  int render(DisplayDriver& display) override {
    display.setTextSize(1);
    display.setColor(UIColor::primary_txt);
    if (the_mesh.mapUploadActive()) {
      _wasUp = true;
      display.drawTextCentered(display.width() / 2, display.height() / 2, "Receiving...");
      return 2000;
    }
    if (_wasUp) { _wasUp = false; onShow(); }   // an upload just ended: index the new file
    if (!_n) {
      drawScreenHeader(display, "Notes");
      display.drawTextCentered(display.width() / 2, display.height() / 2 - display.lineStep(), "No notes loaded");
      display.drawTextCentered(display.width() / 2, display.height() / 2, "Upload over USB");
      return 60000;
    }
    if (!_view) {
      drawScreenHeader(display, "Notes");
      drawList(display, _n, _sel, _scroll, [&](int i, int y, bool sel, int reserve) {
        char t[48];
        title(i, t, sizeof(t));
        drawRowSelection(display, y, sel, reserve);
        display.drawTextEllipsized(2, y, display.width() - 4 - reserve, t);
      });
      return 60000;
    }

    drawScreenHeader(display, _title);
    const int lineH = display.lineStep(), y0 = display.listStart();
    int visible = display.listVisible(lineH);
    if (visible > 12) visible = 12;
    if (visible < 1) visible = 1;
    const int reserve = scrollIndicatorColWidth(display), max_px = display.width() - 6 - reserve;
    int used = 0;
    if (_req > 0 && _more) _top += page(display, _top, max_px, visible, used);
    else if (_req < 0 && _top > _start) {   // back one page: walk forward from the start to the page before this one
      uint32_t t = _start;
      for (;;) {
        const uint32_t nt = t + page(display, t, max_px, visible, used);
        if (nt >= _top || nt == t) break;
        t = nt;
      }
      _top = t;
    }
    _req = 0;
    int lc = 0;
    if (_top < _end) lc = pageLines(display, _top, max_px, visible, used);
    _more = _top + used < _end;
    for (int i = 0; i < lc; i++) {
      const char* s = s_wrap_lines[i];
      const int y = y0 + i * lineH;
      if (s[0] == '#' && s[1] == '#' && s[2] == ' ') {   // sub-section: underlined
        s += 3;
        display.setCursor(2, y); display.print(s);
        display.fillRect(2, y + lineH - 2, display.getTextWidth(s), 1);
      } else { display.setCursor(2, y); display.print(s); }
    }
    drawScrollIndicatorPx(display, y0, visible * lineH, _end - _start, used, _top - _start);
    return 60000;
  }

private:
  UITask* _task;
  uint32_t _off[MAX_TOPICS + 1];       // file offset of each "# " line, then where the last topic ends
  uint32_t _size = 0, _start = 0, _top = 0, _end = 0;   // reading: the topic's text, and the page shown
  uint8_t _n = 0, _sel = 0;
  int8_t _req = 0;            // page asked for by a key, done in render() (it needs the display's metrics)
  int _scroll = 0;
  bool _view = false, _more = false, _synth = false, _wasUp = false;   // _synth: topic 0 = text before the first "# "
  char _title[40];

  // Up to n bytes at off; NUL-terminated. The file is open only for this call.
  int readAt(uint32_t off, char* b, int n) {
    DataStore* ds = the_mesh.getDataStore();
    FILESYSTEM* fs = ds ? ds->getSecondaryFS() : nullptr;
    int got = 0;
    if (fs) {
      File f = ds->openRead(fs, PATH);
      if (f && f.seek(off)) got = f.read((uint8_t*)b, n);
      f.close();
    }
    if (got < 0) got = 0;
    b[got] = '\0';
    return got;
  }

  void title(int i, char* t, int n) {
    if (_synth && i == 0) { snprintf(t, n, "Notes"); return; }
    char b[48];
    readAt(_off[i] + 2, b, sizeof(b) - 1);
    char* e = strpbrk(b, "\r\n");
    if (e) *e = '\0';
    snprintf(t, n, "%s", b);
  }

  void openTopic() {
    title(_sel, _title, sizeof(_title));
    _start = _off[_sel];
    if (!(_synth && _sel == 0)) {
      char b[96];
      uint32_t p = _start;
      int n = 0, k = 0;
      for (int r = 0; r < 6; r++) {   // to the end of the title line, however long (bounded)
        n = readAt(p, b, sizeof(b) - 1);
        for (k = 0; k < n && b[k] != '\n'; k++) {}
        if (k < n || !n) break;
        p += n;
      }
      p += k;
      n = readAt(p, b, sizeof(b) - 1);
      for (k = 0; k < n && (b[k] == '\n' || b[k] == '\r'); k++) {}   // the text starts after any blank lines
      _start = p + k;
    }
    _top = _start;
    _end = _off[_sel + 1];
    char t[64];   // trailing blank lines would make an empty last page
    const uint32_t m = _end > _start ? (_end - _start < sizeof(t) - 1 ? _end - _start : sizeof(t) - 1) : 0;
    const int tn = m ? readAt(_end - m, t, m) : 0;
    for (int k = tn; k > 0 && (t[k - 1] == '\n' || t[k - 1] == '\r' || t[k - 1] == ' '); k--) _end--;
    _view = true; _more = false; _req = 0;
  }

  // One page of lines from `top` into s_wrap_lines; `used` = bytes they cover.
  int pageLines(DisplayDriver& d, uint32_t top, int max_px, int visible, int& used) {
    used = 0;
    const uint32_t left = top < _end ? _end - top : 0;
    const int n = readAt(top, s_wrap_trans, left < sizeof(s_wrap_trans) - 1 ? (int)left : (int)sizeof(s_wrap_trans) - 1);
    int lc = FullscreenMsgView::wrapLines(d, s_wrap_trans, max_px, s_wrap_lines, visible, &used);
    // The buffer ended inside the last line: leave that line for the next page.
    if (n == (int)sizeof(s_wrap_trans) - 1 && top + n < _end && used >= n - 1 && lc > 1)
      lc = FullscreenMsgView::wrapLines(d, s_wrap_trans, max_px, s_wrap_lines, lc - 1, &used);
    return lc;
  }
  int page(DisplayDriver& d, uint32_t top, int max_px, int visible, int& used) {
    pageLines(d, top, max_px, visible, used);
    return used;
  }
};
