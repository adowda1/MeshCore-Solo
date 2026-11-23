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
//   1 BEGIN [size:4] [crc:4]  -> [sub] [free_kb:4]     (deletes the old pack; ERR TABLE_FULL if no room)
//   2 DATA  [offset:4] bytes  -> OK                     (offset == bytes written so far, else the upload ends)
//   3 END                     -> [sub] [result]         (0 = verified and installed; else ERR FILE_IO)
//   4 ABORT                   -> OK
//   5 DELETE                  -> OK

#if FEAT_TILE_MAP
#include "ui-core/TileMap.h"

#define RESP_CODE_MAP_TILES  0x7C

namespace maptiles_cmd {
  enum : uint8_t { INFO = 0, BEGIN = 1, DATA = 2, END = 3, ABORT = 4, DELETE = 5 };
  static const uint8_t PROTO_VER = 1;
  static const int MAX_DATA = MAX_FRAME_SIZE - 6;
  static const char* PACK = "/maps/tiles.mcmt";
  static const char* TEMP = "/maps/tiles.tmp";
  static const uint32_t SPARE_KB = 64;     // left free for contact saves and message history after the pack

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
    if (size < tilemap::HEADER || ((size + 1023) / 1024) + SPARE_KB > freeKb()) {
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
