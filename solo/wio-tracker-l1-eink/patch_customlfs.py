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

# --- QSPI power (nRF52840 anomaly 122: "QSPI uses current after being disabled") -------------------------------
# The library activates QSPI in begin() and never lets it go. With QSPI_POWER_SAVE=1 every LittleFS read /
# prog / erase / sync wakes it first (enable, ACTIVATE with a timeout -> an I/O error, never a hang; flash out
# of deep power-down 0xAB) and puts it back after (wait for WIP clear; flash into deep power-down 0xB9;
# DEACTIVATE; Nordic's workaround write to 0x40029054 -- 0x40029010, the other address Nordic gives, is
# TASKS_DEACTIVATE itself; then disable). UNTESTED ON HARDWARE: if storage misbehaves, build with
# -D QSPI_POWER_SAVE=0 and the library runs exactly as before.
PMARK = "anomaly 122"
POWER = [
  ("src/CustomLFS_QSPIFlash.h", """  bool _mount_refused = false;""", """  bool _mount_refused = false;
  // nRF52840 anomaly 122 patch (QSPI_POWER_SAVE): wake before each access, sleep after.
  bool qspiWake();
  void qspiSleep();
  void qspiPinWake();
  bool _qspi_asleep = false;"""),
  # A chip in deep power-down doesn't drive its data line, so the status byte the QSPI peripheral reads on
  # ACTIVATE is noise -- often "busy" -- and waitForQSPIReady() then times out before anything can send it 0xAB.
  # Found on hardware: with USB power the chip stays asleep across resets and re-flashes, so every boot failed
  # until power was pulled. Release it on the bare pins first, while the peripheral is still off.
  ("src/CustomLFS_QSPIFlash.cpp", """  // Initialize QSPI with event handler
  nrfx_err_t err = nrfx_qspi_init(&_qspi_config, qspi_event_handler, this);""",
   """  // Out of deep power-down on the bare pins, before the peripheral asks the chip for its status (anomaly 122 patch)
  qspiPinWake();

  // Initialize QSPI with event handler
  nrfx_err_t err = nrfx_qspi_init(&_qspi_config, qspi_event_handler, this);"""),
  # A reset (reboot, UF2 flash, watchdog) leaves the chip in deep power-down, where it answers the JEDEC ID
  # with FF FF FF: release it before detectChip(), whatever state it was left in.
  ("src/CustomLFS_QSPIFlash.cpp", """  // Detect flash chip
  if (!detectChip()) {""", """  // Detect flash chip -- first out of deep power-down, in case qspiSleep() left it there before a reset
  {
    nrf_qspi_cinstr_conf_t wake = { .opcode = 0xAB, .length = NRF_QSPI_CINSTR_LEN_1B, .io2_level = true,
                                    .io3_level = true, .wipwait = false, .wren = false };
    nrfx_qspi_cinstr_xfer(&wake, NULL, NULL);
    delayMicroseconds(50);
  }
  if (!detectChip()) {"""),
  ("src/CustomLFS_QSPIFlash.cpp", """  bool result = fs->qspiRead(addr, buffer, size);""",
   """  bool result = fs->qspiWake() && fs->qspiRead(addr, buffer, size);
  fs->qspiSleep();"""),
  ("src/CustomLFS_QSPIFlash.cpp", """  bool result = fs->qspiErase(addr);""",
   """  bool result = fs->qspiWake() && fs->qspiErase(addr);
  fs->qspiSleep();"""),
  ("src/CustomLFS_QSPIFlash.cpp", """  bool result = fs->qspiWrite(addr, buffer, size);""",
   """  bool result = fs->qspiWake() && fs->qspiWrite(addr, buffer, size);
  fs->qspiSleep();"""),
  ("src/CustomLFS_QSPIFlash.cpp", """  return fs->qspiWaitReady(5000) ? 0 : -1;  // 5 second timeout""",
   """  bool ok = fs->qspiWake() && fs->qspiWaitReady(5000);  // 5 second timeout
  fs->qspiSleep();
  return ok ? 0 : -1;"""),
  ("src/CustomLFS_QSPIFlash.cpp", """    Serial.println("Filesystem mounted");
  }
  
  return true;
}""", """    Serial.println("Filesystem mounted");
  }
  qspiSleep();   // anomaly 122 patch: idle from here on until LittleFS needs it
  return true;
}

#ifndef QSPI_POWER_SAVE
#define QSPI_POWER_SAVE 1
#endif

// Release from deep power-down (0xAB) by hand, SPI mode 0, with the QSPI peripheral disabled (its pins are
// plain GPIO then). CS, SCK, WP# (IO2) and HOLD# (IO3) are left driven idle -- CS high -- so the bus doesn't
// float while the peripheral is off; the peripheral takes the pins back when it is enabled.
void CustomLFS_QSPIFlash::qspiPinWake()
{
  const uint32_t cs = _qspi_config.pins.csn_pin, sck = _qspi_config.pins.sck_pin, io0 = _qspi_config.pins.io0_pin,
                 io2 = _qspi_config.pins.io2_pin, io3 = _qspi_config.pins.io3_pin;
  nrf_gpio_pin_set(cs);    nrf_gpio_cfg_output(cs);
  nrf_gpio_pin_clear(sck); nrf_gpio_cfg_output(sck);
  nrf_gpio_pin_set(io2);   nrf_gpio_cfg_output(io2);
  nrf_gpio_pin_set(io3);   nrf_gpio_cfg_output(io3);
  nrf_gpio_pin_clear(io0); nrf_gpio_cfg_output(io0);
  delayMicroseconds(1);
  nrf_gpio_pin_clear(cs);
  delayMicroseconds(1);
  for (int b = 7; b >= 0; b--) {
    nrf_gpio_pin_write(io0, (0xAB >> b) & 1);
    delayMicroseconds(1);
    nrf_gpio_pin_set(sck);
    delayMicroseconds(1);
    nrf_gpio_pin_clear(sck);
  }
  delayMicroseconds(1);
  nrf_gpio_pin_set(cs);
  nrf_gpio_cfg_default(io0);
  delayMicroseconds(50);                            // tRES1, with margin
}

// nRF52840 anomaly 122 patch: see patch_customlfs.py in the MeshCore-Solo maps fork.
bool CustomLFS_QSPIFlash::qspiWake()
{
#if QSPI_POWER_SAVE
  if (!_qspi_asleep) return true;
  qspiPinWake();                                    // awake before ACTIVATE reads its status (see begin())
  nrf_qspi_enable(NRF_QSPI);
  NRF_QSPI->TASKS_ACTIVATE = 1;
  // Ready in microseconds; waitForQSPIReady() polls in whole milliseconds, too slow for every access.
  const uint32_t t0 = millis();
  while (!((NRF_QSPI->STATUS & 0x08) && !(NRF_QSPI->STATUS & 0x01000000))) {
    if (millis() - t0 > 2000) return false;         // an I/O error, not a hang
    delayMicroseconds(5);
  }
  nrf_qspi_cinstr_conf_t cfg = { .opcode = 0xAB, .length = NRF_QSPI_CINSTR_LEN_1B, .io2_level = true,
                                 .io3_level = true, .wipwait = false, .wren = false };
  if (nrfx_qspi_cinstr_xfer(&cfg, NULL, NULL) != NRFX_SUCCESS) return false;   // release from deep power-down
  delayMicroseconds(50);                            // tRES1, with margin
  _qspi_asleep = false;
#endif
  return true;
}

void CustomLFS_QSPIFlash::qspiSleep()
{
#if QSPI_POWER_SAVE
  if (_qspi_asleep || !_qspi_initialized || _operation_pending) return;
  qspiWaitReady(100);                               // no program / erase still running in the chip
  nrf_qspi_cinstr_conf_t cfg = { .opcode = 0xB9, .length = NRF_QSPI_CINSTR_LEN_1B, .io2_level = true,
                                 .io3_level = true, .wipwait = false, .wren = false };
  nrfx_qspi_cinstr_xfer(&cfg, NULL, NULL);          // flash into deep power-down
  NRF_QSPI->TASKS_DEACTIVATE = 1;                   // = *(volatile uint32_t *)0x40029010 = 1 (Nordic's step 1)
  *(volatile uint32_t *)0x40029054ul = 1ul;         // Nordic's anomaly 122 workaround, step 2
  nrf_qspi_disable(NRF_QSPI);
  _qspi_asleep = true;
#endif
}"""),
  # nrfx_qspi_read/write take only a word-aligned RAM buffer (and word-aligned address and length) and refuse
  # anything else. LittleFS v1 hands a large read straight to the driver in the caller's own buffer, from
  # wherever its cache left off -- so a file read starting at an odd offset fails. Found on hardware: map
  # strips at odd offsets read as errors. Go through an aligned bounce buffer instead.
  ("src/CustomLFS_QSPIFlash.cpp", """bool CustomLFS_QSPIFlash::qspiRead(uint32_t addr, void *buffer, uint32_t size)
{
  if (!_qspi_initialized || !buffer || size == 0) {
    return false;
  }
""", """bool CustomLFS_QSPIFlash::qspiRead(uint32_t addr, void *buffer, uint32_t size)
{
  if (!_qspi_initialized || !buffer || size == 0) {
    return false;
  }
  if (((uintptr_t)buffer & 3) || (addr & 3) || (size & 3)) {   // nrfx: word-aligned buffer, address and length
    static uint32_t bounce[64];
    uint8_t* out = (uint8_t*)buffer;
    while (size) {
      const uint32_t a0 = addr & ~3ul, skip = addr - a0;
      const uint32_t n = size < sizeof(bounce) - skip ? size : sizeof(bounce) - skip;
      if (!qspiRead(a0, bounce, (skip + n + 3) & ~3ul)) return false;
      memcpy(out, (uint8_t*)bounce + skip, n);
      out += n; addr += n; size -= n;
    }
    return true;
  }
"""),
  ("src/CustomLFS_QSPIFlash.cpp", """bool CustomLFS_QSPIFlash::qspiWrite(uint32_t addr, const void *buffer, uint32_t size)
{
  if (!_qspi_initialized || !buffer || size == 0) {
    return false;
  }
""", """bool CustomLFS_QSPIFlash::qspiWrite(uint32_t addr, const void *buffer, uint32_t size)
{
  if (!_qspi_initialized || !buffer || size == 0) {
    return false;
  }
  if (((uintptr_t)buffer & 3) && !(addr & 3) && !(size & 3)) {   // nrfx: word-aligned buffer (LittleFS's
    static uint32_t bounce[64];                                    // address and length always are)
    const uint8_t* in = (const uint8_t*)buffer;
    while (size) {
      const uint32_t n = size < sizeof(bounce) ? size : sizeof(bounce);
      memcpy(bounce, in, n);
      if (!qspiWrite(addr, bounce, n)) return false;
      in += n; addr += n; size -= n;
    }
    return true;
  }
"""),
]

for lib in Path(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV")).glob("CustomLFS*"):
    for f, old, new in ((lib / "src/CustomLFS_QSPIFlash.cpp", OLD, NEW), (lib / "src/CustomLFS_QSPIFlash.h", HDR_OLD, HDR_NEW)):
        s = f.read_text()
        if MARK in s or "_mount_refused" in s:
            continue
        if s.count(old) != 1:
            raise SystemExit(f"patch_customlfs: {f} is not the CustomLFS 0.2.3 this patch was written for")
        f.write_text(s.replace(old, new))
        print(f"patch_customlfs: patched {f.name}")
    for rel, old, new in POWER:
        f = lib / rel
        s = f.read_text()
        if new in s:
            continue
        if s.count(old) != 1:
            raise SystemExit(f"patch_customlfs: {f} does not match the anomaly 122 patch")
        f.write_text(s.replace(old, new))
    print("patch_customlfs: anomaly 122 power patch in place")
