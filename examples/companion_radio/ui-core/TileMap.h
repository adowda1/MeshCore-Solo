#pragma once
// Offline raster map tiles from the QSPI flash (FEAT_TILE_MAP): the pack reader and the tile renderer.
// Plain C++ with no Arduino includes, so the same code builds natively for tests.
//
// The pack ("MCMT" v1 or v2) is one file, /maps/tiles.mcmt, on the QSPI LittleFS. One file because LittleFS v1
// gives every file at least one 4 KB block, and because it uploads and verifies as a unit. Little-endian:
//   Header (64 B)
//     0  "MCMT"   4 u16 version (1, 2)   6 u16 header size (64)   8 u32 total length
//    12  u32 CRC-32 of bytes [64, total)          16 u16 tile count   18 u8 min zoom   19 u8 max zoom
//    20  u8 strip width px (32)   21 u8 strips per tile (8)   22 u8 bits/pixel (1)   23 u8 flags (0)
//    24  u32 index offset   28 u32 data offset   32 i32 south, west, north, east (deg x 1e6)
//    48  char[12] style name   60 u32 CRC-32 of header bytes [0, 60)
//   Index: tile count x 28 B, sorted by (z, x, y):
//     u8 z, u8 0, u16 x, u16 y, u16 0, u32 strip data offset (from data offset),
//     u16 len[8]: 0 = strip all white; bit 15 = stored raw (1024 B); else coded length
//   v2 only: the model, 1024 B (u8 per context, see cmDecode), right after the index.
//   Data: each tile's non-empty strips back to back.
// A tile is 256 x 256 px, 1 bit/px, column-major: byte (bx * 256 + y), bit (x % 8), set = black. Each 32 px
// wide strip (1024 B) is coded on its own (v1: an LZ4 block; v2: the context-model coder, about half the
// size), so a tile is read one 1 KB strip at a time, never 8 KB at once.
// The packer and the PC simulator that define the same format live outside this repo (tools/mcmt.py).
//
// Zoom on sparse coverage: every 256 px block of the view at zoom z shows the most detailed tile the pack
// has at or below z that contains it, magnified 2x per level it is coarser. Views are integer world pixels.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace tilemap {

static const uint32_t HEADER = 64, ENTRY = 28, STRIP_BYTES = 1024;
static const int STRIPS = 8, MAX_Z = 22;
static const uint16_t RAW_FLAG = 0x8000;
static const uint32_t MODEL_BYTES = 1024;     // v2: one context per 10-pixel neighbourhood

inline uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// CRC-32 (IEEE, as zlib), bitwise: no table in flash. Feed it in pieces with the running value.
inline uint32_t crc32(uint32_t crc, const uint8_t* p, uint32_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

// Raw LZ4 block decoder, written from the LZ4 block format description: a sequence is a token (high nibble
// literal count, low nibble match length - 4; 15 means more length bytes follow, each added until one is
// not 255), the literals, then a 2-byte little-endian match offset and the match. The last sequence has
// literals only. Returns bytes written, or -1 on any malformed or overflowing input.
inline int lz4Decode(const uint8_t* src, uint32_t srcLen, uint8_t* dst, uint32_t dstCap) {
  const uint8_t* s = src; const uint8_t* const se = src + srcLen;
  uint8_t* d = dst; uint8_t* const de = dst + dstCap;
  while (s < se) {
    const uint8_t token = *s++;
    uint32_t lit = token >> 4;
    if (lit == 15) {
      uint8_t b;
      do { if (s >= se) return -1; b = *s++; lit += b; } while (b == 255);
    }
    if (lit > (uint32_t)(se - s) || lit > (uint32_t)(de - d)) return -1;
    memcpy(d, s, lit); d += lit; s += lit;
    if (s == se) break;                      // last sequence: literals only
    if (se - s < 2) return -1;
    const uint32_t off = s[0] | (s[1] << 8); s += 2;
    if (off == 0 || off > (uint32_t)(d - dst)) return -1;
    uint32_t len = (token & 15) + 4;
    if ((token & 15) == 15) {
      uint8_t b;
      do { if (s >= se) return -1; b = *s++; len += b; } while (b == 255);
    }
    if (len > (uint32_t)(de - d)) return -1;
    const uint8_t* m = d - off;
    while (len--) *d++ = *m++;               // byte by byte: an overlapping match repeats
  }
  return (int)(d - dst);
}

// v2 strip decoder: a context-model binary arithmetic decoder (JBIG-like; the encoder and the full spec are
// tools/mcmt.py, notes/codec_v2.md in the maps tools repo). Pixels are decoded row by row (y 0..255), each row
// left to right (x 0..31). A pixel's context is 10 decoded neighbours, white outside the strip:
//     row y-2:      x-1 x x+1          -> bits 9..7 (lowest x lowest)
//     row y-1:  x-2 x-1 x x+1 x+2      -> bits 6..2
//     row y:    x-2 x-1                -> bits 1..0
// Each context keeps a 16-bit probability p/65536 that the pixel is white, started from the pack's model
// (p = model * 256 + 128) at every strip and moved 1/32 of the way to the coded value after each pixel. The
// range decoder is LZMA's (bound = (range >> 16) * p; one byte in whenever range < 2^24); bytes past the end
// read as zero, since the encoder drops up to 4 trailing zeros. About 35-40 cycles a pixel on the M4 (from the
// compiled loop): ~5 ms a strip at 64 MHz, against ~1 ms for LZ4.
// Returns 1024, or -1 if it read more than 4 bytes past the end (a wrong length).
struct CmWork { uint16_t p[MODEL_BYTES]; uint8_t model[MODEL_BYTES]; };   // 3 KB, per frame

inline int cmDecode(const uint8_t* src, uint32_t srcLen, uint8_t* dst, CmWork& w) {
  uint16_t* const t = w.p;
  for (uint32_t c = 0; c < MODEL_BYTES; c++) t[c] = (uint16_t)(w.model[c] << 8 | 128);
  uint32_t s = 0, code = 0, range = 0xFFFFFFFFu;
  for (int k = 0; k < 4; k++, s++) code = code << 8 | (s < srcLen ? src[s] : 0);
  uint32_t r1 = 0, r2 = 0;                   // the rows above: bit x = pixel x
  for (int y = 0; y < 256; y++) {
    uint32_t cur = 0;
    for (int x = 0; x < 32; x++) {
      const uint32_t f2 = (x >= 1 ? r2 >> (x - 1) : r2 << 1) & 7;
      const uint32_t f1 = (x >= 2 ? r1 >> (x - 2) : r1 << (2 - x)) & 31;
      const uint32_t f0 = (x >= 2 ? cur >> (x - 2) : cur << (2 - x)) & 3;
      uint16_t* const pp = &t[f2 << 7 | f1 << 2 | f0];
      const uint32_t p = *pp, bound = (range >> 16) * p;
      if (code < bound) { range = bound; *pp = (uint16_t)(p + ((65536 - p) >> 5)); }
      else { code -= bound; range -= bound; *pp = (uint16_t)(p - (p >> 5)); cur |= 1u << x; }
      while (range < (1u << 24)) { range <<= 8; code = code << 8 | (s < srcLen ? src[s] : 0); s++; }
    }
    dst[y] = (uint8_t)cur; dst[256 + y] = (uint8_t)(cur >> 8);
    dst[512 + y] = (uint8_t)(cur >> 16); dst[768 + y] = (uint8_t)(cur >> 24);
    r2 = r1; r1 = cur;
  }
  return s <= srcLen + 4 ? (int)STRIP_BYTES : -1;
}

// One coded strip (n bytes in src, not raw) into dst (1024 B), by pack version. w: the v2 work area with the
// pack's model loaded (TilePack::loadModel); unused by v1.
inline int decodeStrip(uint16_t version, const uint8_t* src, uint32_t n, uint8_t* dst, CmWork* w) {
  if (version == 1) return lz4Decode(src, n, dst, STRIP_BYTES);
  return w ? cmDecode(src, n, dst, *w) : -1;
}

// Where the pack's bytes come from: a LittleFS file on the device, a host file in tests.
struct PackSource {
  virtual bool readAt(uint32_t off, uint8_t* buf, uint32_t n) = 0;
  virtual ~PackSource() {}
};

struct Entry {
  uint8_t z = 0; uint16_t x = 0, y = 0;
  uint32_t data_off = 0;
  uint16_t len[STRIPS] = {};
};

enum class OpenResult : uint8_t { OK, NO_FILE, BAD_HEADER, BAD_VERSION, BAD_LENGTH, BAD_CRC };

class TilePack {
public:
  // Checks the header (magic, version 1 or 2, its own CRC) and that the file is as long as the header says. The
  // body CRC is checked by verifyBody() -- once after an upload, not at every boot (1.45 MB to read).
  OpenResult open(PackSource* src, uint32_t file_size) {
    _src = nullptr;
    uint8_t h[HEADER];
    if (!src || file_size < HEADER || !src->readAt(0, h, HEADER)) return OpenResult::BAD_HEADER;
    if (memcmp(h, "MCMT", 4) != 0) return OpenResult::BAD_HEADER;
    _ver = rd16(h + 4);
    if ((_ver != 1 && _ver != 2) || rd16(h + 6) != HEADER) return OpenResult::BAD_VERSION;
    if (rd32(h + 60) != crc32(0, h, 60)) return OpenResult::BAD_HEADER;
    _total = rd32(h + 8); _crc = rd32(h + 12); _count = rd16(h + 16);
    _zmin = h[18]; _zmax = h[19]; _index = rd32(h + 24); _data = rd32(h + 28);
    for (int i = 0; i < 4; i++) _bbox[i] = (int32_t)rd32(h + 32 + 4 * i);
    if (_total != file_size || _zmax > MAX_Z || _zmin > _zmax || h[20] != 32 || h[21] != STRIPS || h[22] != 1 ||
        _index != HEADER || _data != HEADER + (uint32_t)_count * ENTRY + (_ver == 2 ? MODEL_BYTES : 0) ||
        _data > _total)
      return OpenResult::BAD_LENGTH;
    _src = src;
    // Per-zoom ranges of the sorted index (first entry, count): one pass, 9 entries per read. (A read per
    // entry cost LittleFS v1 a block-list walk each: 3,390 flash reads for 315 tiles; this is ~35.)
    memset(_zfirst, 0, sizeof(_zfirst)); memset(_zcount, 0, sizeof(_zcount));
    uint8_t chunk[9 * ENTRY];
    for (uint16_t i = 0; i < _count; ) {
      const uint16_t k = _count - i < 9 ? _count - i : 9;
      if (!_src->readAt(_index + (uint32_t)i * ENTRY, chunk, k * ENTRY)) { _src = nullptr; return OpenResult::BAD_LENGTH; }
      for (uint16_t j = 0; j < k; j++, i++) {
        const uint8_t z = chunk[j * ENTRY];
        if (z > MAX_Z) { _src = nullptr; return OpenResult::BAD_LENGTH; }
        if (_zcount[z]++ == 0) _zfirst[z] = i;
      }
    }
    return OpenResult::OK;
  }

  // Streams the body through CRC-32 using the caller's buffer (the strip buffer will do).
  bool verifyBody(uint8_t* buf, uint32_t buf_len) {
    if (!_src) return false;
    uint32_t c = 0;
    for (uint32_t off = HEADER; off < _total; ) {
      uint32_t n = _total - off < buf_len ? _total - off : buf_len;
      if (!_src->readAt(off, buf, n)) return false;
      c = crc32(c, buf, n); off += n;
    }
    return c == _crc;
  }

  bool ok() const { return _src != nullptr; }
  uint16_t version() const { return _ver; }
  uint32_t dataOffset() const { return _data; }
  // v2: the pack's model into w, once per frame before strip(). One 1 KB read.
  bool loadModel(CmWork& w) const {
    return _src && _ver == 2 && _src->readAt(_index + (uint32_t)_count * ENTRY, w.model, MODEL_BYTES);
  }
  bool hasZoom(int z) const { return z >= 0 && z <= MAX_Z && _zcount[z] > 0; }
  int minZoom() const { return _zmin; }
  int maxZoom() const { return _zmax; }
  uint16_t count() const { return _count; }
  uint32_t size() const { return _total; }
  const int32_t* bbox() const { return _bbox; }   // south, west, north, east (deg x 1e6)

  // Entry i of the index (0 .. count-1), in (z, x, y) order.
  bool at(uint16_t i, Entry& e) const {
    uint8_t b[ENTRY];
    if (!_src || i >= _count || !_src->readAt(_index + (uint32_t)i * ENTRY, b, ENTRY)) return false;
    e.z = b[0]; e.x = rd16(b + 2); e.y = rd16(b + 4); e.data_off = rd32(b + 8);
    for (int s = 0; s < STRIPS; s++) e.len[s] = rd16(b + 12 + 2 * s);
    return true;
  }

  // Binary search within that zoom's run of the index.
  bool find(int z, uint32_t x, uint32_t y, Entry& e) const {
    if (!_src || !hasZoom(z)) return false;
    int lo = _zfirst[z], hi = _zfirst[z] + _zcount[z] - 1;
    uint8_t b[ENTRY];
    while (lo <= hi) {
      const int mid = (lo + hi) / 2;
      if (!_src->readAt(_index + (uint32_t)mid * ENTRY, b, ENTRY)) return false;
      const uint32_t mx = rd16(b + 2), my = rd16(b + 4);
      if (mx == x && my == y) {
        e.z = b[0]; e.x = (uint16_t)mx; e.y = (uint16_t)my; e.data_off = rd32(b + 8);
        for (int s = 0; s < STRIPS; s++) e.len[s] = rd16(b + 12 + 2 * s);
        return true;
      }
      if (mx < x || (mx == x && my < y)) lo = mid + 1; else hi = mid - 1;
    }
    return false;
  }

  // Strip s of a tile into out (1024 B). in: a 1024 B scratch for the compressed bytes. w: v2 only, the work
  // area with the model loaded. Returns false if the strip is blank (out untouched) or unreadable; *bad is
  // set on a read or decode error.
  bool strip(const Entry& e, int s, uint8_t* out, uint8_t* in, bool* bad = nullptr, CmWork* w = nullptr) const {
    if (bad) *bad = false;
    const uint16_t L = e.len[s];
    if (L == 0) return false;
    uint32_t pos = _data + e.data_off;
    for (int i = 0; i < s; i++) pos += e.len[i] & 0x7FFF;
    const uint32_t n = L & 0x7FFF;
    bool good;
    if (n > STRIP_BYTES || pos + n > _total) good = false;
    else if (L & RAW_FLAG) good = n == STRIP_BYTES && _src->readAt(pos, out, STRIP_BYTES);
    else good = _src->readAt(pos, in, n) && decodeStrip(_ver, in, n, out, w) == (int)STRIP_BYTES;
    if (!good && bad) *bad = true;
    return good;
  }

private:
  PackSource* _src = nullptr;
  uint32_t _total = 0, _crc = 0, _index = 0, _data = 0;
  uint16_t _count = 0, _ver = 0;
  uint8_t _zmin = 0, _zmax = 0;
  int32_t _bbox[4] = {};
  uint16_t _zfirst[MAX_Z + 1] = {}, _zcount[MAX_Z + 1] = {};
};

// The view: zoom z, centre in world pixels at that zoom (the world is 256 << z pixels wide).
struct View {
  int z = 12;
  int32_t cx = 0, cy = 0;
  void pan(int32_t dx, int32_t dy) { cx += dx; cy += dy; }
  void zoomBy(int dz) {             // about the centre
    if (dz > 0) { cx <<= dz; cy <<= dz; } else { cx >>= -dz; cy >>= -dz; }
    z += dz;
  }
};

// The best tile for the view block (z, bx, by): the most detailed one present at or below z.
inline bool sourceFor(const TilePack& p, int z, int32_t bx, int32_t by, Entry& e) {
  for (int zs = z < p.maxZoom() ? z : p.maxZoom(); zs >= p.minZoom(); zs--) {
    const int f = z - zs;
    if (p.hasZoom(zs) && p.find(zs, (uint32_t)(bx >> f), (uint32_t)(by >> f), e)) return true;
  }
  return false;
}

// The drawing loop of render(); cw: the v2 work area with the model loaded (nullptr for v1).
template <class Ink>
int renderWith(const TilePack& p, const View& v, int w, int h, uint8_t* strip, uint8_t* scratch, CmWork* cw, Ink ink) {
  const int32_t left = v.cx - w / 2, top = v.cy - h / 2;
  const int32_t world = (int32_t)256 << v.z;
  int decoded = 0;
  for (int32_t by = top >> 8; by <= (top + h - 1) >> 8; by++) {
    if (by < 0 || (by << 8) >= world) continue;
    for (int32_t bx = left >> 8; bx <= (left + w - 1) >> 8; bx++) {
      if (bx < 0 || (bx << 8) >= world) continue;
      Entry e;
      if (!sourceFor(p, v.z, bx, by, e)) continue;
      const int f = v.z - e.z;
      // Screen columns/rows of this view block
      const int x0 = (int)((bx << 8) - left), y0 = (int)((by << 8) - top);
      const int xa = x0 < 0 ? 0 : x0, xb = x0 + 256 > w ? w : x0 + 256;
      const int ya = y0 < 0 ? 0 : y0, yb = y0 + 256 > h ? h : y0 + 256;
      const int32_t tile_px0 = (int32_t)e.x << 8, tile_py0 = (int32_t)e.y << 8;
      for (int s = 0; s < STRIPS; s++) {
        // World x at zoom z covered by this strip: [(tile_px0 + 32s) << f, (tile_px0 + 32s + 32) << f)
        const int32_t wx0 = (tile_px0 + 32 * s) << f, wx1 = (tile_px0 + 32 * s + 32) << f;
        int sa = (int)(wx0 - left), sb = (int)(wx1 - left);
        if (sa < xa) sa = xa;
        if (sb > xb) sb = xb;
        if (sa >= sb) continue;
        bool bad = false;
        if (!p.strip(e, s, strip, scratch, &bad, cw)) { if (bad) return -1; continue; }
        decoded++;
        for (int sx = sa; sx < sb; sx++) {
          const int tx = (int)(((left + sx) >> f) - tile_px0) - 32 * s;   // 0..31 within the strip
          const uint8_t* col = strip + (tx >> 3) * 256;
          const uint8_t bit = (uint8_t)(1 << (tx & 7));
          for (int sy = ya; sy < yb; sy++) {
            const int ty = (int)(((top + sy) >> f) - tile_py0);
            if (col[ty] & bit) ink(sx, sy);
          }
        }
      }
    }
  }
  return decoded;
}

// Draws the map into a w x h area: ink(x, y) is called for every black pixel, in strip order, each pixel at
// most once (the caller clears the area to white first). strip/scratch: two 1024 B buffers; a v2 pack also
// takes a 3 KB CmWork from the heap for the frame. Returns the number of strips decoded, or -1 on a
// read/decode error or no memory (what was drawn so far stays).
template <class Ink>
int render(const TilePack& p, const View& v, int w, int h, uint8_t* strip, uint8_t* scratch, Ink ink) {
  if (!p.ok()) return 0;
  if (p.version() == 1) return renderWith(p, v, w, h, strip, scratch, nullptr, ink);
  CmWork* cw = (CmWork*)malloc(sizeof(CmWork));
  const int n = cw && p.loadModel(*cw) ? renderWith(p, v, w, h, strip, scratch, cw, ink) : -1;
  free(cw);
  return n;
}

}  // namespace tilemap
