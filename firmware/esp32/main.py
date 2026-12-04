"""MITTEN V2 firmware entry point with a hardware-independent stream loop."""

try:
    import uasyncio as asyncio
except ImportError:
    import asyncio

import gc

from utils.time import ticks_ms, ticks_diff
from config import FRAME_INCOMPLETE_TIMEOUT_MS


class StreamTransport:
    """Minimal byte-stream contract used by the protocol loop."""

    def read(self):
        raise NotImplementedError

    def write(self, data):
        raise NotImplementedError


class UartStreamTransport(StreamTransport):
    """Adapter around the protocol UART; local audio uses SPI and I2S."""

    def __init__(self, uart):
        self._uart = uart

    def read(self):
        if self._uart.any():
            return self._uart.read()
        return None

    def write(self, data):
        sent = 0
        while sent < len(data):
            count = self._uart.write(data[sent:])
            if not count:
                raise OSError("Protocol UART write failed")
            sent += count
        return sent


async def _yield_ms(milliseconds):
    if hasattr(asyncio, "sleep_ms"):
        await asyncio.sleep_ms(milliseconds)
    else:
        await asyncio.sleep(milliseconds / 1000.0)


async def main_loop(transport, max_iterations=None, sleep_ms=1, sensor_manager=None, audio_player=None, on_ready=None, preloaded_profile=None):
    """Own the byte transport; dispatcher owns the single runtime service graph."""
    gc.collect()
    from error.handler import ErrorHandler
    from protocol.commands import FirmwareDispatcher
    from protocol.envelopes import serialize_envelope
    from protocol.framing import NdjsonParser

    parser = NdjsonParser()
    def emit(envelope):
        if hasattr(gc, "mem_free"):
            gc.collect()
        transport.write(serialize_envelope(envelope))
    dispatcher = FirmwareDispatcher(emit=emit, sensor_manager=sensor_manager, audio_player=audio_player, preloaded_profile=preloaded_profile)
    dispatcher.startup()
    gc.collect()
    if hasattr(gc, "mem_free"):
        try:
            from relay_transport import init_rx_buf
            init_rx_buf(3072)
            gc.collect()
        except Exception:
            pass
    if on_ready is not None:
        await on_ready()
    idle_sleep = 10 if (sleep_ms == 1 and hasattr(gc, "mem_free")) else sleep_ms
    pending_since = None
    iterations = 0
    while max_iterations is None or iterations < max_iterations:
        iterations += 1
        chunk = transport.read()
        now = ticks_ms()
        if chunk:
            gc.collect()
            try:
                try:
                    result = parser.push(chunk)
                    chunk = None
                except Exception:
                    chunk = None
                    gc.collect()
                    result = None
                if result is not None:
                    pending_since = now if result.remaining else None
                    for item_type, item in result.items:
                        if item_type == "error":
                            if dispatcher.handshake_compatible:
                                emit(ErrorHandler.from_parse_error(item))
                            continue
                        try:
                            response = dispatcher.handle_request(item)
                        except Exception as error:
                            gc.collect()
                            response = ErrorHandler.from_exception(error, item.get("id") if isinstance(item, dict) else None)
                        if response is not None:
                            uncorrelated = response.get("event") == "protocol.error"
                            if dispatcher.handshake_compatible or not uncorrelated:
                                try:
                                    emit(response)
                                except MemoryError:
                                    gc.collect()
                        # Responses always precede state/progress notifications.
                        try:
                            dispatcher.flush_events()
                        except MemoryError:
                            gc.collect()
                        item = None
                        response = None
                    result = None
            finally:
                chunk = None
                if hasattr(transport, "release_rx"):
                    transport.release_rx()
                gc.collect()
        elif pending_since is not None and ticks_diff(now, pending_since) >= FRAME_INCOMPLETE_TIMEOUT_MS:
            error = parser.discard_incomplete()
            pending_since = None
            if error is not None and dispatcher.handshake_compatible:
                emit(ErrorHandler.from_parse_error(error))
        dispatcher.update(now)
        playing = False
        if audio_player is not None:
            try:
                playing = bool(audio_player.update(now))
            except Exception:
                # Audio errors must not stop protocol, capture, or recognition processing.
                pass
        await _yield_ms(1 if playing else idle_sleep)
    return dispatcher


# "relay": WebSocket vía Wi-Fi (default). "serial": Web Serial por USB (respaldo local).
TRANSPORT_MODE = "relay"


async def _run(transport, sensors, player, board=None, init_hardware=None, preloaded_profile=None):
    """Wi-Fi corre como tarea aparte; sin red el guante sigue reconociendo y reproduciendo."""
    from wifi_manager import WifiManager, CONNECTED, resolve_ap_password
    ap_password = resolve_ap_password(board)
    if TRANSPORT_MODE == "relay":
        from relay_transport import RelayTransport, RELAY_URL
        relay_url = (board.get("relay_url") if isinstance(board, dict) else None) or RELAY_URL
        relay = RelayTransport(lambda: wifi.state == CONNECTED, url=relay_url)
        wifi = WifiManager(ap_password=ap_password, on_form=relay.handle_form)
        asyncio.create_task(wifi.run())
        asyncio.create_task(relay.run())
        # On MicroPython ESP32, let Wi-Fi + TLS complete before importing hardware
        # and protocol modules so mbedTLS gets contiguous C heap before GC expands.
        if hasattr(gc, "mem_free"):
            started = ticks_ms()
            while ticks_diff(ticks_ms(), started) < 30000:
                if getattr(relay, "state", None) in ("ONLINE", "UNPAIRED") or getattr(wifi, "state", None) == "PROVISIONING":
                    break
                await _yield_ms(100)
        transport = relay
    else:
        wifi = WifiManager(ap_password=ap_password)
        asyncio.create_task(wifi.run())
    guard_done = None
    async def _release_guard():
        if guard_done is not None and not guard_done[0]:
            guard_done[0] = True
            await _yield_ms(120)
            try:
                import _thread
                _thread.stack_size(0)
            except Exception:
                pass
    if init_hardware is not None:
        # On ESP32 MicroPython, hold a contiguous 12 KB block of ESP-IDF internal heap
        # across hardware init, protocol imports, startup profile load, and RX buf alloc
        # so I2S DMA + lwIP TX always keep contiguous DMA-capable C heap after startup.
        if TRANSPORT_MODE == "relay" and hasattr(gc, "mem_free"):
            try:
                import _thread
                import time
                guard_done = [False]
                def _hold_idf():
                    while not guard_done[0]:
                        time.sleep_ms(20)
                _thread.stack_size(9216)
                _thread.start_new_thread(_hold_idf, ())
                await _yield_ms(50)
            except Exception:
                guard_done = None
        try:
            _, sensors, player = init_hardware()
            gc.collect()
            if guard_done is not None:
                import protocol.commands
                gc.collect()
                import protocol.envelopes
                import protocol.framing
                gc.collect()
        except Exception:
            await _release_guard()
            raise
    gc.collect()
    try:
        if guard_done is not None or preloaded_profile is not None:
            await main_loop(transport, sensor_manager=sensors, audio_player=player, on_ready=_release_guard, preloaded_profile=preloaded_profile)
        else:
            await main_loop(transport, sensor_manager=sensors, audio_player=player)
    finally:
        await _release_guard()
        if init_hardware is not None and player is not None:
            try:
                player.deinitialize()
            except Exception:
                pass


def _preload_gestures_json():
    """Load compact recognition stubs from gestures.json using only built-in ujson (zero extra imports before Wi-Fi/TLS)."""
    try:
        import ujson as _json
    except ImportError:
        import json as _json
    try:
        with open("gestures.json", "rb") as f:
            first = f.readline()
            if not first:
                return None
            st = first.decode("utf-8").strip()
            if not st.endswith("["):
                return None
            m = _json.loads(st + "]}")
            gs = []
            while True:
                buf = b""
                skip = False
                while True:
                    ch = f.read(128)
                    if not ch:
                        break
                    nl = ch.find(b"\n")
                    if nl != -1:
                        rem = len(ch) - (nl + 1)
                        if rem:
                            f.seek(f.tell() - rem)
                        if not skip:
                            buf += ch[:nl]
                        break
                    if not skip:
                        buf += ch
                        idx = buf.find(b'"samples"')
                        if idx != -1:
                            buf = buf[:idx] + b'"samples":[[0,0,0,0,0,0,0]]}}'
                            skip = True
                r = buf.decode("utf-8").strip()
                if not r or r == "]}":
                    break
                if r[0] == ",":
                    r = r[1:]
                g = _json.loads(r)
                s = g["data"]["summary"]
                gs.append({"id": g["id"], "audioTrack": g["audioTrack"],
                           "data": {"summary": {"min": s["min"], "max": s["max"]}}})
            if len(gs) == m.get("gestureCount"):
                return {"version": 1, "profileId": m["profileId"],
                        "profileRevision": m["profileRevision"],
                        "gestureCount": len(gs), "gestures": gs}
    except Exception:
        return None


def main():
    import os
    from hardware_config import BOARD
    if TRANSPORT_MODE == "relay" and hasattr(gc, "mem_free"):
        gc.collect()
        preloaded = _preload_gestures_json()
        gc.collect()
        if hasattr(gc, "threshold"):
            gc.threshold(4096)
        def _init_hw():
            from hardware import create_hardware
            return create_hardware(BOARD)
        asyncio.run(_run(None, None, None, board=BOARD, init_hardware=_init_hw, preloaded_profile=preloaded))
        return
    from hardware import create_hardware
    transport, sensors, player = create_hardware(BOARD)
    gc.collect()
    if hasattr(gc, "threshold"):
        gc.threshold(4096)
    try:
        # UART0 is also the MicroPython REPL on the board's USB serial bridge.
        # Give that port exclusively to the NDJSON protocol before Web Serial connects.
        # En modo relay el REPL queda disponible: el protocolo no usa el UART.
        if TRANSPORT_MODE != "relay":
            os.dupterm(None)
        asyncio.run(_run(transport, sensors, player, board=BOARD))
    finally:
        try:
            if player is not None:
                player.deinitialize()
        except Exception:
            pass


if __name__ == "__main__":
    main()
