"""Tests for MicroPython compact sync, zero-copy raw-samples framing, and streaming boot reload."""

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parent.parent
if str(FW) not in sys.path:
    sys.path.insert(0, str(FW))

import compact_sync
import protocol.commands as commands
import protocol.framing as framing


def _make_gesture(gid, name, track, base):
    samples = [[base + i, 0, 2100, 0, 0, -5.0, -10.0] for i in range(50)]
    return {
        "id": gid,
        "name": name,
        "audioTrack": track,
        "data": {
            "version": 1,
            "dimensions": 7,
            "sampleCount": 50,
            "summary": {
                "min": [base, 0, 2100, 0, 0, -5.0, -10.0],
                "max": [base + 49, 0, 2100, 0, 0, -5.0, -10.0],
                "mean": [base + 24.5, 0, 2100, 0, 0, -5.0, -10.0],
            },
            "samples": samples,
        },
    }


class CompactSyncTests(unittest.TestCase):
    def setUp(self):
        self._orig_cwd = os.getcwd()
        self._tmp = tempfile.TemporaryDirectory()
        os.chdir(self._tmp.name)
        self._orig_mpy_fr = framing._MPY
        self._orig_mpy_cmd = commands._COMPACT_MPY
        framing._MPY = True
        commands._COMPACT_MPY = True

    def tearDown(self):
        framing._MPY = self._orig_mpy_fr
        commands._COMPACT_MPY = self._orig_mpy_cmd
        os.chdir(self._orig_cwd)
        self._tmp.cleanup()

    def test_static_rx_buffer_sync_preserves_samples_and_reloads_on_boot(self):
        parser = framing.NdjsonParser()
        dispatcher = commands.FirmwareDispatcher()
        dispatcher.startup()
        rx = bytearray(3072)

        def send(envelope, static=False):
            raw = (json.dumps(envelope, separators=(",", ":")) + "\n").encode("utf-8")
            if static:
                rx[: len(raw)] = raw
                parsed = parser.push((rx, len(raw)))
            else:
                parsed = parser.push(bytearray(raw))
            self.assertEqual(parsed.errors, [])
            self.assertEqual(len(parsed.frames), 1)
            return dispatcher.handle_request(parsed.frames[0])

        self.assertTrue(
            send(
                {
                    "v": 2,
                    "type": "request",
                    "id": "h1",
                    "command": "device.handshake",
                    "payload": {"client": "MITTEN_WEB", "supportedProtocolVersions": [2]},
                }
            )["ok"]
        )
        self.assertTrue(
            send(
                {
                    "v": 2,
                    "type": "request",
                    "id": "s0",
                    "command": "sync.begin",
                    "payload": {
                        "syncId": "sy-1",
                        "profileId": "prof-1",
                        "profileRevision": "rev-1",
                        "gestureCount": 2,
                    },
                }
            )["ok"]
        )

        g1 = _make_gesture(21, "señal primera", 1, 1800)
        g2 = _make_gesture(22, "hola", 2, 2000)

        self.assertTrue(
            send(
                {
                    "v": 2,
                    "type": "request",
                    "id": "s1",
                    "command": "sync.gesture",
                    "payload": {"syncId": "sy-1", "index": 0, "gesture": g1},
                },
                static=True,
            )["ok"]
        )
        self.assertTrue(
            send(
                {
                    "v": 2,
                    "type": "request",
                    "id": "s2",
                    "command": "sync.gesture",
                    "payload": {"syncId": "sy-1", "index": 1, "gesture": g2},
                },
                static=True,
            )["ok"]
        )
        commit_resp = send(
            {
                "v": 2,
                "type": "request",
                "id": "s3",
                "command": "sync.commit",
                "payload": {"syncId": "sy-1"},
            }
        )
        self.assertTrue(commit_resp["ok"])
        self.assertEqual(commit_resp["result"]["activeProfile"]["gestureCount"], 2)

        # Ensure smaller message reusing static rx buffer ignores trailing stale bytes
        status_resp = send(
            {"v": 2, "type": "request", "id": "st1", "command": "device.status", "payload": {}},
            static=True,
        )
        self.assertTrue(status_resp["ok"])
        self.assertEqual(status_resp["result"]["activeProfile"]["gestureCount"], 2)

        # Disk file must be valid standard JSON preserving all original samples
        with open("gestures.json", "r", encoding="utf-8") as handle:
            disk = json.load(handle)
        self.assertEqual(disk["gestureCount"], 2)
        self.assertEqual(disk["gestures"][0]["data"]["samples"], g1["data"]["samples"])
        self.assertEqual(disk["gestures"][1]["data"]["samples"], g2["data"]["samples"])

        # Streaming boot reload must recover compact recognition stubs
        reloaded = compact_sync.load_compact_profile()
        self.assertIsNotNone(reloaded)
        self.assertEqual(reloaded["gestureCount"], 2)
        self.assertEqual(reloaded["gestures"][0]["id"], 21)
        self.assertEqual(reloaded["gestures"][1]["audioTrack"], 2)
        self.assertNotIn("samples", reloaded["gestures"][0]["data"])


if __name__ == "__main__":
    unittest.main()
