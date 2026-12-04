"""Gesture validator for staging.

Validates gesture metadata and data per gesture-format.md.
Uses a compact validator on MicroPython to stay within ESP32 RAM limits.
"""

import gc
import math

_COMPACT_MPY = hasattr(gc, "mem_free")


def _is_vec7(v):
    return isinstance(v, (list, tuple)) and len(v) == 7 and all(
        isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x) for x in v
    )


def _compact_validate_data(data):
    if not isinstance(data, dict) or data.get("version") != 1 or data.get("dimensions") != 7:
        return False, ["Invalid gesture data header"]
    summary = data.get("summary")
    if not isinstance(summary, dict):
        return False, ["Missing summary"]
    for k in ("min", "max", "mean"):
        if not _is_vec7(summary.get(k)):
            return False, ["Invalid summary." + k]
    samples = data.get("samples")
    if not isinstance(samples, list) or not samples:
        return False, ["Missing samples"]
    return True, []


def _compact_validate_gesture(gesture):
    if not isinstance(gesture, dict):
        return False, ["Gesture must be an object"]
    gid = gesture.get("id")
    if type(gid) is not int or gid < 1:
        return False, ["Invalid gesture.id"]
    name = gesture.get("name")
    if not isinstance(name, str) or not 1 <= len(name.strip()) <= 60:
        return False, ["Invalid gesture.name"]
    track = gesture.get("audioTrack")
    if type(track) is not int or not 1 <= track <= 50:
        return False, ["Invalid gesture.audioTrack"]
    return _compact_validate_data(gesture.get("data"))


if _COMPACT_MPY:
    validate_gesture = _compact_validate_gesture
    validate_gesture_data = _compact_validate_data
else:
    from validation.gesture import validate_gesture, validate_gesture_data


def validate_gesture_for_staging(gesture):
    """Validate a complete gesture for staging.

    Returns (True, None) on success, (False, error_message) on failure.
    """
    valid, errors = validate_gesture(gesture)
    if valid:
        return True, None
    return False, "; ".join(errors)