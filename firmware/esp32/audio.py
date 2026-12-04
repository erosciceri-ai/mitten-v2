"""Local PCM WAV playback from SPI microSD through MAX98357A I2S."""

import struct

RATE = 16000
BLOCK_BYTES = 512
MOUNT = "/mitten_audio"


def track_path(track):
    if not isinstance(track, int) or isinstance(track, bool) or track < 1 or track > 50:
        return None
    return MOUNT + "/audio/%04d.wav" % track


def read_wav_header(src):
    src.seek(0, 2)
    file_size = src.tell()
    src.seek(0)
    header = src.read(12)
    if len(header) != 12 or header[:4] != b"RIFF" or header[8:] != b"WAVE":
        raise ValueError("Expected RIFF/WAVE")
    end = struct.unpack("<I", header[4:8])[0] + 8
    if end > file_size or end < 12:
        raise ValueError("Truncated RIFF")
    valid_format = False
    while src.tell() + 8 <= end:
        chunk = src.read(8)
        tag, size = chunk[:4], struct.unpack("<I", chunk[4:])[0]
        next_chunk = src.tell() + size + (size & 1)
        if next_chunk > end:
            raise ValueError("Chunk exceeds RIFF bounds")
        if tag == b"fmt ":
            fmt = src.read(16)
            if size < 16 or valid_format or len(fmt) != 16:
                raise ValueError("Invalid WAV format chunk")
            if struct.unpack("<HHIIHH", fmt) != (1, 1, RATE, RATE * 2, 2, 16):
                raise ValueError("Expected PCM16 mono 16000 Hz WAV")
            valid_format = True
        elif tag == b"data":
            if not valid_format or size == 0 or size % 2:
                raise ValueError("Expected aligned PCM data after fmt")
            return size
        src.seek(next_chunk)
    raise ValueError("Missing WAV data")


class _SpiSDCard:
    """Pure-SPI SD/SDHC block device fallback when ESP-IDF machine.SDCard rejects a card."""

    def __init__(self, spi, cs, baudrate=4000000):
        self.spi = spi
        self.cs = cs
        self.cs.init(self.cs.OUT, value=1)
        self.cmdbuf = bytearray(6)
        self.tokenbuf = bytearray(1)
        self.cdv = 1
        self.sectors = 0
        self.spi.init(baudrate=400000, polarity=0, phase=0)
        self._init_card(baudrate)

    def _init_card(self, baudrate):
        import time
        self.cs(1)
        for _ in range(16):
            self.spi.write(b"\xff")
        for _ in range(5):
            if self._cmd(0, 0, 0x95) == 1:
                break
        else:
            raise OSError("no SD card")
        r = self._cmd(8, 0x01AA, 0x87, 4)
        if r != 1:
            raise OSError("CMD8")
        for _ in range(100):
            self._cmd(55, 0, 0x65)
            if self._cmd(41, 0x40000000, 0x77) == 0:
                break
            time.sleep_ms(10)
        else:
            raise OSError("ACMD41")
        ocr = bytearray(4)
        if self._cmd(58, 0, 0xFD, release=False) != 0:
            self.cs(1)
            raise OSError("CMD58")
        self.spi.readinto(ocr, 0xFF)
        self.cs(1)
        self.spi.write(b"\xff")
        self.cdv = 1 if (ocr[0] & 0x40) else 512
        if self._cmd(9, 0, 0, release=False) != 0:
            self.cs(1)
            raise OSError("CMD9")
        csd = bytearray(16)
        self._readinto(csd)
        if csd[0] & 0xC0 == 0x40:
            self.sectors = ((((csd[7] & 0x3F) << 16) | (csd[8] << 8) | csd[9]) + 1) * 1024
        else:
            c_size = ((csd[6] & 0x03) << 10) | (csd[7] << 2) | ((csd[8] & 0xC0) >> 6)
            self.sectors = (c_size + 1) * (1 << ((((csd[9] & 0x03) << 1) | ((csd[10] & 0x80) >> 7)) + 2)) * (1 << ((csd[5] & 0x0F) - 9))
        if self.cdv == 512 and self._cmd(16, 512, 0) != 0:
            raise OSError("CMD16")
        self.spi.init(baudrate=baudrate, polarity=0, phase=0)

    def _cmd(self, cmd, arg, crc, final=0, release=True):
        self.cs(0)
        buf = self.cmdbuf
        buf[0] = 0x40 | cmd
        buf[1] = (arg >> 24) & 0xFF
        buf[2] = (arg >> 16) & 0xFF
        buf[3] = (arg >> 8) & 0xFF
        buf[4] = arg & 0xFF
        buf[5] = crc
        self.spi.write(buf)
        if cmd == 12:
            self.spi.readinto(self.tokenbuf, 0xFF)
        for _ in range(100):
            self.spi.readinto(self.tokenbuf, 0xFF)
            resp = self.tokenbuf[0]
            if not (resp & 0x80):
                for _ in range(final):
                    self.spi.write(b"\xff")
                if release:
                    self.cs(1)
                    self.spi.write(b"\xff")
                return resp
        self.cs(1)
        self.spi.write(b"\xff")
        return -1

    def _readinto(self, buf):
        self.cs(0)
        for _ in range(10000):
            self.spi.readinto(self.tokenbuf, 0xFF)
            if self.tokenbuf[0] == 0xFE:
                break
        else:
            self.cs(1)
            raise OSError("SD read timeout")
        self.spi.readinto(buf, 0xFF)
        self.spi.write(b"\xff\xff")
        self.cs(1)
        self.spi.write(b"\xff")

    def _write_block(self, token, buf, release=True):
        self.cs(0)
        self.spi.write(b"\xff")
        self.spi.read(1, token)
        self.spi.write(buf)
        self.spi.write(b"\xff\xff")
        if (self.spi.read(1, 0xFF)[0] & 0x1F) != 0x05:
            self.cs(1)
            self.spi.write(b"\xff")
            raise OSError("SD write rejected")
        for _ in range(100000):
            if self.spi.read(1, 0xFF)[0] != 0:
                break
        else:
            self.cs(1)
            raise OSError("SD write timeout")
        if release:
            self.cs(1)
            self.spi.write(b"\xff")

    def _write_token(self, token):
        self.cs(0)
        self.spi.write(b"\xff")
        self.spi.read(1, token)
        self.spi.write(b"\xff")
        for _ in range(100000):
            if self.spi.read(1, 0xFF)[0] != 0:
                break
        self.cs(1)
        self.spi.write(b"\xff")

    def readblocks(self, block_num, buf):
        nblocks = len(buf) // 512
        if nblocks == 1:
            if self._cmd(17, block_num * self.cdv, 0, release=False) != 0:
                self.cs(1)
                raise OSError(5)
            self._readinto(buf)
        else:
            if self._cmd(18, block_num * self.cdv, 0, release=False) != 0:
                self.cs(1)
                raise OSError(5)
            mv = memoryview(buf)
            offset = 0
            while nblocks:
                self._readinto(mv[offset:offset + 512])
                offset += 512
                nblocks -= 1
            self._cmd(12, 0, 0xFF)

    def writeblocks(self, block_num, buf):
        nblocks = len(buf) // 512
        if nblocks == 1:
            if self._cmd(24, block_num * self.cdv, 0, release=False) != 0:
                self.cs(1)
                raise OSError(5)
            self._write_block(0xFE, buf, release=True)
        else:
            if self._cmd(25, block_num * self.cdv, 0, release=False) != 0:
                self.cs(1)
                raise OSError(5)
            mv = memoryview(buf)
            offset = 0
            while nblocks:
                self._write_block(0xFC, mv[offset:offset + 512], release=False)
                offset += 512
                nblocks -= 1
            self._write_token(0xFD)

    def ioctl(self, op, arg):
        if op == 4:
            return self.sectors
        if op == 5:
            return 512

    def deinit(self):
        try:
            self.cs(1)
        except Exception:
            pass
        try:
            self.spi.deinit()
        except Exception:
            pass


class AudioPlayer:
    """Cooperatively streams bounded PCM blocks; one block is submitted per update."""

    def __init__(self, machine, board):
        self.machine = machine
        self.board = board
        self.card = None
        self.mounted = False
        self.sd_pin = None
        self.i2s = None
        self.source = None
        self.remaining = 0
        self.pending = None
        self.pending_offset = 0
        self.nonblocking = False
        self._i2s_busy = False
        self._last_buf = None
        self.drain_until = None

    def initialize(self, safe_sd_pin=None):
        import machine as _machine
        from machine import Pin
        import vfs
        cfg = self.board
        self.sd_pin = safe_sd_pin if safe_sd_pin is not None else Pin(cfg["amp_sd_pin"], Pin.OUT, value=0)
        try:
            SDCard = None if cfg.get("sd_driver") == "spi" else getattr(_machine, "SDCard", None)
            mounted = False
            if SDCard is not None:
                try:
                    self.card = SDCard(slot=2, sck=Pin(cfg["sd_sck"]), miso=Pin(cfg["sd_miso"]),
                                       mosi=Pin(cfg["sd_mosi"]), cs=Pin(cfg["sd_cs"]), freq=4000000)
                    vfs.mount(vfs.VfsFat(self.card), MOUNT, readonly=True)
                    mounted = True
                except Exception:
                    if self.card is not None:
                        try:
                            self.card.deinit()
                        except Exception:
                            pass
                        self.card = None
                    if not hasattr(_machine, "SPI"):
                        raise
            if not mounted:
                SPI = getattr(_machine, "SPI", None)
                if SPI is None:
                    raise OSError("No SDCard or SPI driver")
                spi = SPI(2, baudrate=400000, sck=Pin(cfg["sd_sck"]),
                          mosi=Pin(cfg["sd_mosi"]), miso=Pin(cfg["sd_miso"]))
                try:
                    self.card = _SpiSDCard(spi, Pin(cfg["sd_cs"]), baudrate=4000000)
                except Exception:
                    try:
                        spi.deinit()
                    except Exception:
                        pass
                    raise
                vfs.mount(vfs.VfsFat(self.card), MOUNT, readonly=True)
            self.mounted = True
        except Exception:
            self.deinitialize()
            return False
        return True

    def remount(self, writable):
        """Alterna el montaje FAT entre solo lectura y escritura; falla si se está reproduciendo."""
        if not self.mounted or self.source is not None:
            return False
        import gc
        import vfs
        try:
            vfs.umount(MOUNT)
            gc.collect()
            vfs.mount(vfs.VfsFat(self.card), MOUNT, readonly=not writable)
            gc.collect()
            return True
        except Exception:
            try:
                gc.collect()
                vfs.mount(vfs.VfsFat(self.card), MOUNT, readonly=True)
            except Exception:
                self.mounted = False
            return False

    def suspend(self):
        """Desmonta temporalmente VfsFat para liberar ~4 KB de RAM durante sync.*."""
        if not self.mounted or self.source is not None:
            return False
        import gc
        import vfs
        try:
            vfs.umount(MOUNT)
            self.mounted = False
            gc.collect()
            return True
        except Exception:
            return False

    def resume(self):
        """Vuelve a montar VfsFat en solo lectura tras finalizar sync.*."""
        if self.mounted or self.card is None:
            return self.mounted
        import gc
        import vfs
        try:
            gc.collect()
            vfs.mount(vfs.VfsFat(self.card), MOUNT, readonly=True)
            self.mounted = True
            return True
        except Exception:
            return False

    def is_playing(self):
        return self.source is not None

    def request_track(self, track):
        """Open and start a valid track without streaming the entire file inline."""
        path = track_path(track)
        if path is None or not self.mounted or self.source is not None:
            return False
        try:
            src = open(path, "rb")
            try:
                size = read_wav_header(src)
                from machine import I2S, Pin
                cfg = self.board
                self.i2s = I2S(0, sck=Pin(cfg["i2s_bclk"]), ws=Pin(cfg["i2s_lrc"]),
                               sd=Pin(cfg["i2s_din"]), mode=I2S.TX, bits=16,
                               format=I2S.MONO, rate=RATE, ibuf=2048)
                import gc
                try:
                    if hasattr(gc, "mem_free"):
                        def _on_i2s_done(_i2s):
                            self._i2s_busy = False
                        self.i2s.irq(_on_i2s_done)
                        self._i2s_async_irq = True
                    else:
                        self.i2s.irq(lambda *args: None)
                        self._i2s_async_irq = False
                    self.nonblocking = True
                except (AttributeError, NotImplementedError):
                    self.nonblocking = False
                    self._i2s_async_irq = False
                self._i2s_busy = False
                self.source = src
                self.remaining = size
                self.pending = None
                self.pending_offset = 0
                self.drain_until = None
                self.sd_pin.value(1)
                return True
            except Exception:
                src.close()
                raise
        except Exception:
            self._stop()
            return False

    def update(self, now=None):
        if self.source is None:
            return False
        try:
            # Overlap SPI microSD read with active I2S DMA so there is zero gap when DMA IRQ fires.
            if self.pending is None and self.remaining:
                amount = min(self.remaining, BLOCK_BYTES)
                self.pending = self.source.read(amount)
                if len(self.pending) != amount:
                    raise OSError("Unexpected end of WAV data")
                self.remaining -= amount
            if self._i2s_busy:
                return True
            if self.pending is not None:
                if getattr(self, "_i2s_async_irq", False):
                    self._i2s_busy = True
                    count = self.i2s.write(memoryview(self.pending)[self.pending_offset:])
                    if count is None or count < 0 or count % 2 or count > len(self.pending) - self.pending_offset:
                        self._i2s_busy = False
                        raise OSError("I2S write failed")
                    if count == 0:
                        self._i2s_busy = False
                        return True
                    self.pending_offset += count
                    if self.pending_offset == len(self.pending):
                        self.pending_offset = 0
                        # Keep self.pending referenced until _on_i2s_done clears _i2s_busy
                        self._last_buf = self.pending
                        self.pending = None
                    return True
                count = self.i2s.write(memoryview(self.pending)[self.pending_offset:])
                if count is None or count < 0 or count % 2 or count > len(self.pending) - self.pending_offset:
                    raise OSError("I2S write failed")
                if count == 0:
                    if self.nonblocking:
                        return True
                    raise OSError("I2S write made no progress")
                self.pending_offset += count
                if self.pending_offset == len(self.pending):
                    self.pending = None
                    self.pending_offset = 0
                return True
            if self.remaining:
                return True
            if self.drain_until is None:
                if now is None:
                    import time
                    now = time.ticks_ms()
                import time
                if hasattr(time, "ticks_add"):
                    self.drain_until = time.ticks_add(now, 310)
                else:
                    self.drain_until = now + 310
                return True
            if now is None:
                import time
                now = time.ticks_ms()
            import time
            elapsed = (time.ticks_diff(now, self.drain_until)
                       if hasattr(time, "ticks_diff") else now - self.drain_until)
            if elapsed >= 0:
                self._stop()
            return True
        except Exception:
            self._stop()
            return False

    def _stop(self):
        if self.sd_pin is not None:
            try:
                self.sd_pin.value(0)
            except Exception:
                pass
        if self.source is not None:
            try:
                self.source.close()
            except Exception:
                pass
            self.source = None
        if self.i2s is not None:
            try:
                self.i2s.deinit()
            except Exception:
                pass
            self.i2s = None
        self.remaining = 0
        self.pending = None
        self.pending_offset = 0
        self.nonblocking = False
        self._i2s_busy = False
        self._last_buf = None
        self.drain_until = None

    def deinitialize(self):
        self._stop()
        import vfs
        if self.mounted:
            try:
                vfs.umount(MOUNT)
            finally:
                self.mounted = False
        if self.card is not None:
            try:
                self.card.deinit()
            finally:
                self.card = None
