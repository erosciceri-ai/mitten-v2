"""Compact O(1)-RAM sync & profile loader for MicroPython ESP32."""

import gc
import math
import os

try:
    import ujson as json
except ImportError:
    import json

from protocol.envelopes import build_event, is_valid_request_id
from storage.files import compact_dumps, file_exists, safe_remove, sync_filesystem
from utils.time import ticks_diff, ticks_ms

_REV = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._:-"


def _vec7(v):
    return isinstance(v, (list, tuple)) and len(v) == 7 and all(
        isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x) for x in v
    )


def _val_g(g):
    if not isinstance(g, dict):
        return False
    gid, name, tr = g.get("id"), g.get("name"), g.get("audioTrack")
    if type(gid) is not int or gid < 1 or not isinstance(name, str) or not 1 <= len(name.strip()) <= 60:
        return False
    if type(tr) is not int or not 1 <= tr <= 50:
        return False
    d = g.get("data")
    if not isinstance(d, dict) or d.get("version") != 1 or d.get("dimensions") != 7:
        return False
    s = d.get("summary")
    if not isinstance(s, dict) or not (_vec7(s.get("min")) and _vec7(s.get("max")) and _vec7(s.get("mean"))):
        return False
    sm = d.get("samples")
    return isinstance(sm, list) and bool(sm)


def _stub(g):
    s = g["data"]["summary"]
    return {"id": g["id"], "audioTrack": g["audioTrack"], "data": {"summary": {"min": s["min"], "max": s["max"]}}}


def _write_g(f, g):
    d = g["data"]
    s = d["summary"]
    f.write('{"id":%d,"name":%s,"audioTrack":%d,"data":{' % (g["id"], json.dumps(g["name"]), g["audioTrack"]))
    first = True
    for k, v in d.items():
        if k in ("summary", "samples"):
            continue
        if not first:
            f.write(",")
        f.write(json.dumps(k) + ":" + json.dumps(v))
        first = False
    if not first:
        f.write(",")
    f.write('"summary":{"min":' + json.dumps(s["min"]) + ',"max":' + json.dumps(s["max"]) + ',"mean":' + json.dumps(s["mean"]))
    raw = g.pop("_raw_samples", None)
    if isinstance(raw, tuple):
        buf, st, en = raw
        f.write('},"samples":')
        for off in range(st, en, 128):
            f.write(bytes(buf[off:min(off + 128, en)]).decode("ascii"))
        f.write("}}\n")
        return
    f.write('},"samples":[')
    for i, row in enumerate(d["samples"]):
        f.write(("," if i else "") + json.dumps(row))
    f.write("]}}\n")


def _strip_s(raw):
    k = raw.find('"samples"')
    if k == -1:
        return raw
    s = raw.find("[", k + 9)
    if s == -1:
        return raw
    dep = 0
    for i in range(s, len(raw)):
        c = raw[i]
        if c == "[":
            dep += 1
        elif c == "]":
            dep -= 1
            if dep == 0:
                return raw[:s] + ("[[0,0,0,0,0,0,0]]" if raw[s + 1:i].strip() else "[]") + raw[i + 1:]
    return raw


def _read_gesture_line_no_samples(f):
    """Read one NDJSON gesture line in binary mode, skipping the huge samples array."""
    buf = b""
    skipping = False
    while True:
        ch = f.read(128)
        if not ch:
            break
        nl = ch.find(b"\n")
        if nl != -1:
            part = ch[:nl]
            rem = len(ch) - (nl + 1)
            if rem:
                f.seek(f.tell() - rem)
            if not skipping:
                buf += part
            break
        if not skipping:
            buf += ch
            idx = buf.find(b'"samples"')
            if idx != -1:
                buf = buf[:idx] + b'"samples":[[0,0,0,0,0,0,0]]}}'
                skipping = True
    return buf.decode("utf-8")


def _read_p(path):
    if not file_exists(path):
        return None
    try:
        with open(path, "rb") as f:
            first = f.readline()
            if not first:
                return None
            st = first.decode("utf-8").strip()
            if not st.endswith("["):
                return None
            m = json.loads(st + "]}")
            if (not isinstance(m, dict) or m.get("version") != 1
                    or not isinstance(m.get("profileId"), str)
                    or not isinstance(m.get("profileRevision"), str)
                    or type(m.get("gestureCount")) is not int or m["gestureCount"] < 0):
                return None
            gs = []
            while True:
                r = _read_gesture_line_no_samples(f).strip()
                if not r or r == "]}":
                    break
                if r[0] == ",":
                    r = r[1:]
                r = _strip_s(r)
                gc.collect()
                g = json.loads(r)
                r = None
                if not _val_g(g):
                    return None
                gs.append(_stub(g))
                g = None
                gc.collect()
            if len(gs) != m["gestureCount"]:
                return None
            return {"version": 1, "profileId": m["profileId"], "profileRevision": m["profileRevision"],
                    "gestureCount": len(gs), "gestures": gs}
    except Exception:
        return None


def load_compact_profile():
    safe_remove("gestures.staging")
    p = _read_p("gestures.json")
    if p is not None:
        safe_remove("gestures.json.tmp")
        safe_remove("gestures.json.bak")
        return p
    for c in ("gestures.json.bak", "gestures.json.tmp"):
        p = _read_p(c)
        if p is None:
            continue
        try:
            if file_exists("gestures.json"):
                os.remove("gestures.json")
            os.rename(c, "gestures.json")
            sync_filesystem()
        except OSError:
            return p
        safe_remove("gestures.json.tmp")
        safe_remove("gestures.json.bak")
        return p
    safe_remove("gestures.json.tmp")
    return None


def _err(code, msg):
    return {"ok": False, "error": {"code": code, "message": msg}}


class _PM:
    def __init__(self):
        self.current = None

    @property
    def profile_id(self):
        return self.current.get("profileId") if self.current else None

    @property
    def profile_revision(self):
        return self.current.get("profileRevision") if self.current else None

    @property
    def gesture_count(self):
        return self.current.get("gestureCount", 0) if self.current else 0

    def set_profile(self, p):
        self.current = p


class CompactSyncManager:
    def __init__(self, state_machine, emit_callback=None):
        self._sm = state_machine
        self._emit = emit_callback
        self.profile_manager = _PM()
        self._reset()

    def _reset(self):
        self._sid = self._pid = self._prev = self._ts = None
        self._exp = self._rcv = 0
        self._ids = set()
        self._tr = set()
        self._rec = []

    def _drop(self, idle=False):
        safe_remove("gestures.staging")
        self._reset()
        if idle and self._sm.current == "SYNCING":
            self._sm.transition("IDLE", "sync.failed")

    def begin(self, sync_id, profile_id, profile_revision, gesture_count):
        rev_ok = (isinstance(profile_revision, str) and 1 <= len(profile_revision) <= 128
                  and all(c in _REV for c in profile_revision))
        if (not is_valid_request_id(sync_id) or not is_valid_request_id(profile_id)
                or not rev_ok or isinstance(gesture_count, bool) or not isinstance(gesture_count, int)):
            return _err("INVALID_PAYLOAD", "Invalid sync.begin")
        if gesture_count > 50:
            return _err("PROFILE_TOO_LARGE", "Too many gestures")
        if gesture_count < 0:
            return _err("INVALID_PAYLOAD", "Negative count")
        if self._sm.current != "IDLE":
            return _err("INVALID_STATE", "Not IDLE")
        if self._sid is not None:
            return _err("SYNC_FAILED", "Sync active")
        safe_remove("gestures.staging")
        try:
            with open("gestures.staging", "w") as f:
                f.write(compact_dumps({"version": 1, "profileId": profile_id,
                                       "profileRevision": profile_revision, "expectedGestureCount": gesture_count}) + "\n")
        except OSError:
            return _err("SYNC_FAILED", "Staging error")
        self._sid, self._pid, self._prev, self._exp = sync_id, profile_id, profile_revision, gesture_count
        self._rcv, self._ids, self._tr, self._rec, self._ts = 0, set(), set(), [], ticks_ms()
        self._sm.transition("SYNCING", "sync.begin")
        return {"ok": True, "accepted": True, "syncId": sync_id, "expectedGestureCount": gesture_count,
                "receivedCount": 0, "nextIndex": 0, "idleTimeoutMs": 10000}

    def gesture(self, sync_id, index, gesture):
        if self._sid is None:
            return _err("SYNC_NOT_ACTIVE", "No active sync")
        if sync_id != self._sid:
            return _err("SYNC_ID_MISMATCH", "Sync ID mismatch")
        if isinstance(index, bool) or not isinstance(index, int) or index < 0:
            return _err("INVALID_PAYLOAD", "Invalid index")
        if index != self._rcv or self._rcv >= self._exp:
            self._drop(True)
            return _err("SYNC_SEQUENCE_INVALID", "Sequence error")
        if not _val_g(gesture):
            self._drop(True)
            return _err("GESTURE_INVALID", "Invalid gesture")
        gid, tr = gesture["id"], gesture["audioTrack"]
        if gid in self._ids:
            self._drop(True)
            return _err("DUPLICATE_GESTURE_ID", "Duplicate ID")
        if tr in self._tr:
            self._drop(True)
            return _err("GESTURE_INVALID", "Duplicate track")
        try:
            gc.collect()
            with open("gestures.staging", "a") as f:
                _write_g(f, gesture)
        except OSError:
            self._drop(True)
            return _err("STORAGE_ERROR", "Write failed")
        self._rec.append(_stub(gesture))
        self._rcv += 1
        self._ids.add(gid)
        self._tr.add(tr)
        self._ts = ticks_ms()
        gc.collect()
        return {"ok": True, "syncId": sync_id, "receivedCount": self._rcv, "nextIndex": self._rcv}

    def commit(self, sync_id):
        if self._sid is None:
            return _err("SYNC_NOT_ACTIVE", "No active sync")
        if sync_id != self._sid:
            return _err("SYNC_ID_MISMATCH", "Sync ID mismatch")
        if self._rcv != self._exp:
            self._drop(True)
            return _err("SYNC_INCOMPLETE", "Sync incomplete")
        pid, prev, exp, rec = self._pid, self._prev, self._exp, self._rec
        try:
            gc.collect()
            with open("gestures.staging", "r") as src:
                hdr = json.loads(src.readline())
                if hdr.get("profileId") != pid or hdr.get("profileRevision") != prev or hdr.get("expectedGestureCount") != exp:
                    raise ValueError("hdr")
                with open("gestures.json.tmp", "w") as dst:
                    dst.write('{"version":1,"profileId":%s,"profileRevision":%s,"gestureCount":%d,"gestures":[\n'
                              % (compact_dumps(pid), compact_dumps(prev), exp))
                    cnt, start = 0, True
                    while True:
                        ch = src.read(256)
                        if not ch:
                            break
                        pos, n = 0, len(ch)
                        while pos < n:
                            nl = ch.find("\n", pos)
                            if nl == -1:
                                part = ch[pos:]
                                if part:
                                    if start:
                                        if cnt:
                                            dst.write(",")
                                        cnt += 1
                                        start = False
                                    dst.write(part)
                                break
                            part = ch[pos:nl]
                            if part or not start:
                                if start:
                                    if cnt:
                                        dst.write(",")
                                    cnt += 1
                                dst.write(part + "\n")
                                start = True
                            pos = nl + 1
                    if cnt != exp:
                        raise ValueError("cnt")
                    dst.write("]}\n")
            if file_exists("gestures.json"):
                safe_remove("gestures.json.bak")
                os.rename("gestures.json", "gestures.json.bak")
            os.rename("gestures.json.tmp", "gestures.json")
            safe_remove("gestures.json.bak")
            safe_remove("gestures.staging")
            sync_filesystem()
        except Exception:
            safe_remove("gestures.json.tmp")
            self._drop(True)
            return _err("STORAGE_ERROR", "Promote failed")
        self.profile_manager.set_profile({"version": 1, "profileId": pid, "profileRevision": prev,
                                          "gestureCount": exp, "gestures": rec})
        self._reset()
        self._sm.transition("IDLE", "sync.commit")
        return {"ok": True, "committed": True, "syncId": sync_id,
                "activeProfile": {"profileId": pid, "profileRevision": prev, "gestureCount": exp}}

    def abort(self, sync_id):
        if self._sid is None:
            return _err("SYNC_NOT_ACTIVE", "No active sync")
        if sync_id != self._sid:
            return _err("SYNC_ID_MISMATCH", "Sync ID mismatch")
        self._drop(False)
        self._sm.transition("IDLE", "sync.abort")
        return {"ok": True, "aborted": True, "syncId": sync_id}

    def check_timeout(self, now=None):
        now = ticks_ms() if now is None else now
        if self._ts is not None and ticks_diff(now, self._ts) >= 10000 and self._sm.current == "SYNCING":
            sid = self._sid
            if self._emit:
                self._emit(build_event("sync.failed", {"syncId": sid, "error": {"code": "SYNC_TIMEOUT", "message": "Timeout"}}))
            self._drop(True)

    def get_status(self):
        if self._sm.current == "SYNCING" and self._sid is not None:
            return {"activeSync": {"syncId": self._sid, "profileId": self._pid, "profileRevision": self._prev,
                                   "expectedGestureCount": self._exp, "receivedCount": self._rcv, "nextIndex": self._rcv}}
        return {"activeSync": None}
