# Pre-build: patch this env's own copy of CustomLFS (oltaco/CustomLFS 0.2.3, in .pio/libdeps/<env>) so a failed
# QSPI mount no longer formats the chip (MeshCore #3441: one bad mount at boot erased every contact -- and now
# the map). The mount is retried; a chip is formatted only when it holds no LittleFS at all (factory-new, or
# another firmware's leftovers). Other boards keep the stock library. Idempotent: patched once, then skipped.
Import("env")
from pathlib import Path

MARK = "MeshCore #3441"
OLD = """  // Mount filesystem
  if (!Adafruit_LittleFS::begin(&_lfs_config)) {
    Serial.println("Mount failed, formatting...");"""
NEW = """  // Mount filesystem. MeshCore #3441: one failed mount is not proof the chip is empty -- formatting here
  // erased every contact. Retry; format only a chip with no LittleFS on it (the "littlefs" superblock magic).
  bool mounted = false;
  for (int attempt = 0; attempt < 3 && !mounted; attempt++) {
    if (attempt) delay(100);
    mounted = Adafruit_LittleFS::begin(&_lfs_config);
  }
  if (!mounted) {
    uint8_t probe[256];
    bool has_lfs = false, read_ok = true;
    for (lfs_block_t blk = 0; blk < 2 && !has_lfs; blk++) {
      if (_qspi_read(&_lfs_config, blk, 0, probe, sizeof(probe)) != 0) { read_ok = false; break; }
      for (size_t k = 0; k + 8 <= sizeof(probe); k++) if (memcmp(probe + k, "littlefs", 8) == 0) { has_lfs = true; break; }
    }
    if (has_lfs || !read_ok) {
      Serial.println("Mount failed; the flash holds a filesystem: NOT formatting (MeshCore #3441)");
      _mount_refused = true;
      return false;
    }
    Serial.println("Mount failed, no filesystem on the chip: formatting...");"""
HDR_OLD = """  bool isReady() const { return _qspi_initialized && !_operation_pending; }"""
HDR_NEW = """  bool isReady() const { return _qspi_initialized && !_operation_pending; }
  // MeshCore #3441 patch: begin() failed on a chip that holds a filesystem and did not format it.
  bool mountRefused() const { return _mount_refused; }
  bool _mount_refused = false;"""

for lib in Path(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV")).glob("CustomLFS*"):
    for f, old, new in ((lib / "src/CustomLFS_QSPIFlash.cpp", OLD, NEW), (lib / "src/CustomLFS_QSPIFlash.h", HDR_OLD, HDR_NEW)):
        s = f.read_text()
        if MARK in s or "_mount_refused" in s:
            continue
        if s.count(old) != 1:
            raise SystemExit(f"patch_customlfs: {f} is not the CustomLFS 0.2.3 this patch was written for")
        f.write_text(s.replace(old, new))
        print(f"patch_customlfs: patched {f.name}")
