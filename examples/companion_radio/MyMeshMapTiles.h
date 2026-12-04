#pragma once
// Map tile pack upload over the companion protocol (FEAT_TILE_MAP): CMD_MAP_TILES. Included at the bottom of
// MyMesh.cpp, after all class definitions (as MyMeshRoutes.h). The pack format: ui-core/TileMap.h.
// Client: upload_tiles.ps1 (Windows PowerShell 5.1) / upload_tiles.py, outside this repo.
//
// The QSPI chip can't hold two packs, so an upload first deletes the old one, then writes /maps/tiles.tmp
// in order and only renames it to /maps/tiles.mcmt once its header and CRC-32 check out: a cut-off upload
// leaves no map rather than a broken one. All values little-endian. Replies: RESP_CODE_MAP_TILES with the
// sub-command echoed, or RESP_CODE_OK / RESP_CODE_ERR.
//
//   0 INFO                    -> [sub] [ver] [have] [size:4] [crc:4] [tiles:2] [free_kb:4] [max_data]
//                                (ver 2: this firmware also reads MCMT v2 packs; uploaders refuse a v2 pack
//                                 below that, because BEGIN deletes the installed map)
//   1 BEGIN [size:4] [crc:4]  -> [sub] [free_kb:4]     (deletes the old pack; ERR TABLE_FULL if no room)
//   2 DATA  [offset:4] bytes  -> OK                     (offset == bytes written so far, else the upload ends)
//   3 END                     -> [sub] [result]         (0 = verified and installed; else ERR FILE_IO)
//   4 ABORT                   -> OK
//   5 DELETE                  -> OK
//   6 CHECK                   -> decodes every strip of the installed pack (see below)

#if FEAT_TILE_MAP
#include "ui-core/TileMap.h"

#define RESP_CODE_MAP_TILES  0x7C

namespace maptiles_cmd {
  enum : uint8_t { INFO = 0, BEGIN = 1, DATA = 2, END = 3, ABORT = 4, DELETE = 5, CHECK = 6 };
  static const uint8_t PROTO_VER = 2;
  static const int MAX_DATA = MAX_FRAME_SIZE - 6;
  static const char* PACK = "/maps/tiles.mcmt";
  static const char* TEMP = "/maps/tiles.tmp";
  static const uint32_t SPARE_KB = 64;     // left free for contact saves and message history after the pack
  // The pack may not take the room 500 saved messages and the contacts need later, even when an upload
  // happens while Keep messages is off: 412 LittleFS blocks (storage audit in the maps tools repo).
  static const uint32_t MAX_PACK = 1684288;

  static const uint32_t STALL_MS = 30000;  // no DATA for this long: the upload is dropped (cable pulled)

  struct Upload {
    File* f = nullptr;
    uint32_t size = 0, crc = 0, written = 0, last_ms = 0;
    bool booted = false;
    bool active() const { return f != nullptr; }
  };
  static Upload up;

  inline void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (v >> (8 * i)) & 0xFF; }
  inline uint32_t get32(const uint8_t* p) { return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

  struct FileSrc : tilemap::PackSource {
    File* f;
    bool readAt(uint32_t off, uint8_t* b, uint32_t n) override { return f->seek(off) && f->read(b, n) == (int)n; }
  };
}

// The map screen's open pack must be closed before the file is deleted (defined in UITask.cpp).
__attribute__((weak)) void tilemapReleasePack() {}

// A half-written temp file would hold up to the pack's size of the chip that contacts and messages need.
void MyMesh::mapUploadPoll() {
  using namespace maptiles_cmd;
  FILESYSTEM* fs = _store ? _store->getSecondaryFS() : nullptr;
  if (!fs) return;
  if (!up.booted) { up.booted = true; if (!up.active() && fs->exists(TEMP)) fs->remove(TEMP); }
  if (up.active() && millis() - up.last_ms > STALL_MS) {
    up.f->close(); delete up.f; up.f = nullptr;
    if (fs->exists(TEMP)) fs->remove(TEMP);
  }
}

bool MyMesh::mapUploadActive() const { return maptiles_cmd::up.active(); }
uint32_t MyMesh::mapUploadProgress() const {
  using namespace maptiles_cmd;
  return up.active() && up.size ? (uint32_t)((uint64_t)up.written * 100 / up.size) : 0;
}

void MyMesh::handleMapTilesCommand(const uint8_t* frame, size_t len) {
  using namespace maptiles_cmd;
  if (len < 2) { writeErrFrame(ERR_CODE_ILLEGAL_ARG); return; }
  FILESYSTEM* fs = _store->getSecondaryFS();
  if (!fs) { writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); return; }
  const uint8_t sub = frame[1];
  int i = 0;
  auto endUpload = [&](bool remove_temp) {
    if (up.f) { up.f->close(); delete up.f; up.f = nullptr; }
    if (remove_temp && fs->exists(TEMP)) fs->remove(TEMP);
  };
  auto freeKb = [&]() -> uint32_t {
    const uint32_t total = _store->getStorageTotalKb(), used = _store->getStorageUsedKb();
    return total > used ? total - used : 0;
  };

  if (sub == INFO) {
    tilemap::TilePack p;
    FileSrc src; File* f = nullptr;
    if (!up.active() && fs->exists(PACK)) {
      f = new File(_store->openRead(fs, PACK));
      if (f && *f) { src.f = f; p.open(&src, f->size()); }
    }
    out_frame[i++] = RESP_CODE_MAP_TILES; out_frame[i++] = INFO; out_frame[i++] = PROTO_VER;
    out_frame[i++] = p.ok() ? 1 : 0;
    put32(&out_frame[i], p.ok() ? p.size() : 0); i += 4;
    uint8_t h[16] = {};
    if (p.ok()) src.readAt(0, h, 16);
    put32(&out_frame[i], p.ok() ? get32(h + 12) : 0); i += 4;
    out_frame[i++] = p.count() & 0xFF; out_frame[i++] = p.count() >> 8;
    put32(&out_frame[i], freeKb()); i += 4;
    out_frame[i++] = (uint8_t)MAX_DATA;
    if (f) { f->close(); delete f; }
    _serial->writeFrame(out_frame, i);

  } else if (sub == BEGIN) {
    if (len < 10) { writeErrFrame(ERR_CODE_ILLEGAL_ARG); return; }
    endUpload(true);
    tilemapReleasePack();
    if (fs->exists(PACK)) fs->remove(PACK);
    const uint32_t size = get32(&frame[2]);
    if (size < tilemap::HEADER || size > MAX_PACK || ((size + 1023) / 1024) + SPARE_KB > freeKb()) {
      writeErrFrame(ERR_CODE_TABLE_FULL); return;
    }
    if (!fs->exists("/maps")) fs->mkdir("/maps");
    up.f = new File(fs->open(TEMP, FILE_O_WRITE));
    if (!up.f || !*up.f) { endUpload(true); writeErrFrame(ERR_CODE_FILE_IO_ERROR); return; }
    up.size = size; up.crc = get32(&frame[6]); up.written = 0; up.last_ms = millis();
    out_frame[i++] = RESP_CODE_MAP_TILES; out_frame[i++] = BEGIN;
    put32(&out_frame[i], freeKb()); i += 4;
    _serial->writeFrame(out_frame, i);

  } else if (sub == DATA) {
    if (!up.active()) { writeErrFrame(ERR_CODE_BAD_STATE); return; }
    if (len < 6) { endUpload(true); writeErrFrame(ERR_CODE_ILLEGAL_ARG); return; }
    const uint32_t off = get32(&frame[2]);
    const uint32_t n = len - 6;
    if (off != up.written || up.written + n > up.size) { endUpload(true); writeErrFrame(ERR_CODE_ILLEGAL_ARG); return; }
    if (up.f->write(&frame[6], n) != n) { endUpload(true); writeErrFrame(ERR_CODE_FILE_IO_ERROR); return; }
    up.written += n; up.last_ms = millis();
    writeOKFrame();

  } else if (sub == END) {
    if (!up.active()) { writeErrFrame(ERR_CODE_BAD_STATE); return; }
    const bool complete = up.written == up.size;
    endUpload(false);
    bool ok = false;
    if (complete) {
      File* f = new File(_store->openRead(fs, TEMP));
      if (f && *f) {
        FileSrc src; src.f = f;
        tilemap::TilePack p;
        uint8_t* buf = (uint8_t*)malloc(tilemap::STRIP_BYTES);
        ok = buf && p.open(&src, f->size()) == tilemap::OpenResult::OK && p.verifyBody(buf, tilemap::STRIP_BYTES);
        uint8_t h[16];
        ok = ok && src.readAt(0, h, 16) && get32(h + 12) == up.crc;
        free(buf);
        f->close();
      }
      delete f;
    }
    if (ok) ok = fs->rename(TEMP, PACK);
    if (!ok) { if (fs->exists(TEMP)) fs->remove(TEMP); writeErrFrame(ERR_CODE_FILE_IO_ERROR); return; }
    out_frame[i++] = RESP_CODE_MAP_TILES; out_frame[i++] = END; out_frame[i++] = 0;
    _serial->writeFrame(out_frame, i);

  } else if (sub == ABORT) {
    endUpload(true);
    writeOKFrame();

  } else if (sub == CHECK) {
    // Reads every strip of the installed pack as the map screen does (reads that continue where the last one
    // ended skip the seek) and reports the first failure: [sub] [result] [tile:2] [strip] [stage] [len:2]
    // [pos:4] [decoder:4] [strips_ok:4] [ms:4] [pack version]. result 0 = all good; stage 1 = read,
    // 2 = decode, 3 = bad length. ms: time for the whole pass (reads + decodes).
    if (up.active() || !fs->exists(PACK)) { writeErrFrame(ERR_CODE_NOT_FOUND); return; }
    tilemapReleasePack();
    File* f = new File(_store->openRead(fs, PACK));
    struct SeqSrc : tilemap::PackSource {
      File* f; uint32_t pos = 0; uint32_t fails = 0;
      bool readAt(uint32_t off, uint8_t* b, uint32_t n) override {
        if (off != pos && !f->seek(off)) { pos = 0xFFFFFFFF; return false; }
        const int got = f->read(b, n);
        pos = got == (int)n ? off + n : 0xFFFFFFFF;
        return got == (int)n;
      }
    } src;
    src.f = f;
    tilemap::TilePack p;
    uint8_t* buf = (uint8_t*)malloc(2 * tilemap::STRIP_BYTES);
    tilemap::CmWork* cw = nullptr;
    uint8_t result = 0, s_bad = 0, stage = 0; uint16_t t_bad = 0, len_bad = 0;
    uint32_t pos_bad = 0, ok_count = 0; int32_t lz = 0;
    const uint32_t t0 = millis();
    if (!f || !*f || !buf) result = 1;
    else if (p.open(&src, f->size()) != tilemap::OpenResult::OK) result = 2;
    else if (p.version() == 2 && (!(cw = (tilemap::CmWork*)malloc(sizeof(tilemap::CmWork))) || !p.loadModel(*cw))) result = 1;
    else {
      for (uint16_t t = 0; t < p.count() && !result; t++) {
#ifdef NRF52_PLATFORM
        NRF_WDT->RR[0] = 0x6E524635UL;   // a whole v2 pack takes ~30 s+ to decode: past the 30 s watchdog
#endif
        tilemap::Entry e;
        if (!p.at(t, e)) { result = 3; t_bad = t; break; }
        uint32_t pos = p.dataOffset() + e.data_off;
        for (int s = 0; s < tilemap::STRIPS && !result; s++) {
          const uint16_t L = e.len[s];
          const uint32_t n = L & 0x7FFF;
          if (L == 0) continue;
          if (n > tilemap::STRIP_BYTES || pos + n > p.size()) { result = 4; stage = 3; }
          else if (L & 0x8000) { if (!src.readAt(pos, buf, n)) { result = 4; stage = 1; } }
          else if (!src.readAt(pos, buf + tilemap::STRIP_BYTES, n)) { result = 4; stage = 1; }
          else if ((lz = tilemap::decodeStrip(p.version(), buf + tilemap::STRIP_BYTES, n, buf, cw)) != (int)tilemap::STRIP_BYTES) { result = 4; stage = 2; }
          if (result) { t_bad = t; s_bad = s; len_bad = L; pos_bad = pos; }
          else ok_count++;
          pos += n;
        }
      }
    }
    const uint32_t ms = millis() - t0;
    free(buf); free(cw);
    if (f) { f->close(); delete f; }
    out_frame[i++] = RESP_CODE_MAP_TILES; out_frame[i++] = CHECK; out_frame[i++] = result;
    out_frame[i++] = t_bad & 0xFF; out_frame[i++] = t_bad >> 8; out_frame[i++] = s_bad; out_frame[i++] = stage;
    out_frame[i++] = len_bad & 0xFF; out_frame[i++] = len_bad >> 8;
    put32(&out_frame[i], pos_bad); i += 4; put32(&out_frame[i], (uint32_t)lz); i += 4;
    put32(&out_frame[i], ok_count); i += 4;
    put32(&out_frame[i], ms); i += 4; out_frame[i++] = (uint8_t)p.version();
    _serial->writeFrame(out_frame, i);

  } else if (sub == DELETE) {
    endUpload(true);
    tilemapReleasePack();
    if (fs->exists(PACK)) fs->remove(PACK);
    writeOKFrame();

  } else {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
  }
}
#endif
