"""
NDJSON framing parser for MITTEN Protocol V2.

Handles incremental parsing of NDJSON frames from a byte stream.
Compatible with CPython and MicroPython.

Algorithm (per docs/protocol.md section 4):
1. Accumulate bytes in a buffer.
2. Find the next LF byte.
3. If no LF, save the fragment for the next read.
4. If LF found, extract everything before it as a line.
5. Strip trailing CR if present.
6. Validate the byte length against maxMessageBytes.
7. Decode as UTF-8 (strict).
8. Parse JSON.
9. Continue with remaining bytes.
"""

from config import (
    BOOTSTRAP_MAX_MESSAGE_BYTES,
    CR_BYTE,
    FRAME_DELIMITER,
)
import gc
import json

_MPY = hasattr(gc, "mem_free")


def _extract_raw_samples(line, line_len=None):
    """Replace 'samples':[...] with a tiny stub before json.loads on MicroPython (zero-copy raw slice)."""
    n = len(line) if line_len is None else line_len
    key = b'"samples"'
    k = line.find(key, 0, n)
    if k == -1:
        return line, None
    i = k + len(key)
    while i < n and line[i] in (32, 9, 10, 13):
        i += 1
    if i >= n or line[i] != 58:
        return line, None
    i += 1
    while i < n and line[i] in (32, 9, 10, 13):
        i += 1
    if i >= n or line[i] != 91:
        return line, None
    start = i
    depth = 0
    while i < n:
        c = line[i]
        if c == 91:
            depth += 1
        elif c == 93:
            depth -= 1
            if depth == 0:
                end = i + 1
                has_item = False
                for j in range(start + 1, end - 1):
                    if line[j] not in (32, 9, 10, 13):
                        has_item = True
                        break
                stub = b"[[0,0,0,0,0,0,0]]" if has_item else b"[]"
                patched = bytes(line[:start]) + stub + bytes(line[end:n])
                return patched, (line, start, end)
        i += 1
    return line, None


class ParseResult:
    """Result of parsing a chunk of bytes.

    Attributes:
        frames: list of successfully parsed dicts
        errors: list of error dicts with "type" and "message"
        remaining: bytes not yet processed (partial frames)
    """
    def __init__(self, frames=None, errors=None, remaining=None, items=None):
        self.frames = frames if frames is not None else []
        self.errors = errors if errors is not None else []
        self.remaining = remaining if remaining is not None else b""
        self.items = items if items is not None else []


class NdjsonParser:
    """
    Incremental NDJSON parser.

    Usage:
        parser = NdjsonParser()  # uses BOOTSTRAP_MAX_MESSAGE_BYTES
        result = parser.push(chunk)
        for frame in result.frames:
            handle(frame)
        for error in result.errors:
            handle_error(error)
    """

    def __init__(self, max_message_bytes=None):
        """Initialize parser. Defaults to BOOTSTRAP_MAX_MESSAGE_BYTES."""
        if max_message_bytes is None:
            max_message_bytes = BOOTSTRAP_MAX_MESSAGE_BYTES
        if (isinstance(max_message_bytes, bool)
                or not isinstance(max_message_bytes, int)
                or max_message_bytes <= 0):
            raise ValueError("max_message_bytes must be a positive integer")
        self.max_message_bytes = max_message_bytes
        self._pending = bytearray()
        self._discarding_oversized = False

    def push(self, chunk):
        """
        Feed a chunk of bytes to the parser.

        Returns a ParseResult with:
        - frames: list of parsed dicts
        - errors: list of error dicts {"type": str, "message": str}
        - remaining: pending bytes for next iteration
        """
        frames = []
        errors = []
        items = []

        static_len = None
        if isinstance(chunk, tuple):
            chunk, static_len = chunk
        elif not isinstance(chunk, (bytes, bytearray)):
            chunk = bytes(chunk)
        elif not _MPY and isinstance(chunk, bytearray):
            chunk = bytes(chunk)

        if self._discarding_oversized:
            delimiter_idx = chunk.find(FRAME_DELIMITER, 0, static_len) if static_len is not None else chunk.find(FRAME_DELIMITER)
            if delimiter_idx == -1:
                # Still discarding; no LF found
                return ParseResult(frames, errors, b"", items)

            self._discarding_oversized = False
            # Skip the discarded bytes up to and including LF
            if static_len is not None:
                chunk = bytes(chunk[delimiter_idx + 1:static_len])
                static_len = None
            else:
                chunk = chunk[delimiter_idx + 1:]

        # Combine pending buffer with new chunk
        if self._pending:
            buffer = bytes(self._pending) + (bytes(chunk[:static_len]) if static_len is not None else chunk)
            self._pending = bytearray()
            static_len = None
        else:
            buffer = chunk
        chunk = None

        while (static_len > 0) if static_len is not None else (len(buffer) > 0):
            buf_len = static_len if static_len is not None else len(buffer)
            delimiter_idx = buffer.find(FRAME_DELIMITER, 0, buf_len)

            if delimiter_idx == -1:
                # No LF found; check if the pending data is already too large
                possible_split_crlf = (
                    buf_len == self.max_message_bytes + 1
                    and buffer[buf_len - 1] == CR_BYTE
                )
                if buf_len > self.max_message_bytes and not possible_split_crlf:
                    error = {
                        "type": "MESSAGE_TOO_LARGE",
                        "message": "Frame exceeds maxMessageBytes (%d > %d)" % (
                            buf_len, self.max_message_bytes
                        ),
                    }
                    errors.append(error)
                    items.append(("error", error))
                    self._discarding_oversized = True
                else:
                    self._pending.extend(memoryview(buffer)[:buf_len] if static_len is not None else buffer)
                break

            line_end = delimiter_idx
            # Strip trailing CR if present
            if line_end > 0 and buffer[line_end - 1] == CR_BYTE:
                line_end -= 1

            if static_len is not None and delimiter_idx == buf_len - 1:
                line = buffer
                line_len = line_end
                buffer = b""
                static_len = None
            elif _MPY and isinstance(buffer, bytearray) and delimiter_idx == buf_len - 1:
                for idx in range(line_end, buf_len):
                    buffer[idx] = 32
                line = buffer
                buffer = b""
                line_len = line_end
            else:
                line = buffer[:line_end]
                buffer = buffer[delimiter_idx + 1:buf_len]
                static_len = None
                line_len = len(line)

            # Check size limit
            if line_len > self.max_message_bytes:
                error = {
                    "type": "MESSAGE_TOO_LARGE",
                    "message": "Frame exceeds maxMessageBytes (%d > %d)" % (
                        line_len, self.max_message_bytes
                    ),
                }
                errors.append(error)
                items.append(("error", error))
                continue

            # Skip empty or whitespace-only lines
            if self._is_blank(line, line_len):
                continue

            raw_samples = None
            if _MPY and line_len > 512 and line.find(b'"sync.gesture"', 0, line_len) != -1:
                line, raw_samples = _extract_raw_samples(line, line_len)
                line_len = len(line)
                gc.collect()

            # Decode UTF-8
            try:
                if line_len != len(line):
                    decoded = str(memoryview(line)[:line_len], "utf-8")
                else:
                    decoded = line.decode("utf-8")
            except UnicodeDecodeError as e:
                error = {
                    "type": "INVALID_UTF8",
                    "message": "Invalid UTF-8 frame: %s" % str(e),
                }
                errors.append(error)
                items.append(("error", error))
                continue
            line = None
            if _MPY and len(decoded) > 200:
                gc.collect()

            # Parse JSON
            try:
                parsed = json.loads(decoded)
            except ValueError as e:
                error = {
                    "type": "INVALID_JSON",
                    "message": "Invalid JSON frame: %s" % str(e),
                }
                errors.append(error)
                items.append(("error", error))
                continue
            decoded = None

            # Must be a JSON object (dict)
            if not isinstance(parsed, dict):
                error = {
                    "type": "INVALID_MESSAGE",
                    "message": "Envelope must be a JSON object",
                }
                errors.append(error)
                items.append(("error", error))
                continue
            if raw_samples is not None:
                pl = parsed.get("payload")
                if isinstance(pl, dict) and isinstance(pl.get("gesture"), dict):
                    pl["gesture"]["_raw_samples"] = raw_samples
                raw_samples = None

            frames.append(parsed)
            items.append(("frame", parsed))

        return ParseResult(frames, errors, bytes(self._pending), items)

    @staticmethod
    def _is_blank(data, length=None):
        """Check if a bytes line is empty or whitespace-only."""
        n = len(data) if length is None else length
        for i in range(n):
            if data[i] not in (0x20, 0x09):  # space, tab
                return False
        return True

    def reset(self):
        """Reset the parser state (clears pending buffer and discarding mode)."""
        self._pending = bytearray()
        self._discarding_oversized = False

    def discard_incomplete(self):
        """Discard a pending unterminated frame after its inactivity timeout."""
        if not self._pending:
            return None
        pending_bytes = len(self._pending)
        self.reset()
        return {
            "type": "INCOMPLETE_MESSAGE",
            "message": "Incomplete frame discarded after timeout (%d bytes)" % pending_bytes,
        }
