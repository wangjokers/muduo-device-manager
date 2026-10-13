#!/usr/bin/env python3
"""Tool contract tests; real protocol compatibility is additionally smoke-tested."""
import argparse
import asyncio
import struct
import os
import subprocess
from unittest.mock import Mock, patch
import unittest

import load_devices as load
import run_performance_baseline as runner


class WireTest(unittest.TestCase):
    def test_reused_length_prefix_is_byte_length(self):
        payload = load.frame("type=heartbeat\ndevice_id=设备")
        self.assertEqual(struct.unpack("!I", payload[:4])[0], len(payload) - 4)

    def test_ack_rejects_identity_type_duplicate_and_malformed(self):
        for body in (b"type=status_ack\nstatus=ok\ndevice_id=x",
                     b"type=heartbeat_ack\nstatus=ok\ndevice_id=wrong",
                     b"type=heartbeat_ack\nstatus=ok\ndevice_id=x\nstatus=ok",
                     b"broken", b"\xff"):
            with self.assertRaises(load.ProtocolError):
                load.parse_ack(body, "heartbeat_ack", "x")

    def test_percentiles(self):
        self.assertEqual(load.distribution(range(1, 101))["p99"], 99)
        self.assertIsNone(load.distribution([])["p50"])

    def test_exclusive_window_end_tolerates_float_roundoff(self):
        self.assertFalse(load.within_window(1.9999999999999998, 2))
        self.assertFalse(load.within_window(2, 2))
        self.assertTrue(load.within_window(1.9, 2))

    def test_business_rejection_is_not_bad_protocol(self):
        with self.assertRaises(load.RequestRejected):
            load.parse_ack(b"type=register_ack\nstatus=rejected\ndevice_id=x\nreason=duplicate_device_id",
                           "register_ack", "x")

    def test_event_parser_does_not_count_timeout_scanner(self):
        counts = runner.log_counts("device_timeout_scanner_started timeout_seconds=30\n"
                                   "device_connection_up online_devices=0\n"
                                   "device_registered device_id=x online_devices=1\n"
                                   "device_connection_down connection=c device_id=x registry_removed=true "
                                   "online_devices=0 received_frames=2 rejected_frames=0\n")
        self.assertEqual(counts["heartbeat_timeouts"], 0)
        self.assertEqual(counts["online_peak"], 1)
        self.assertEqual(counts["final_online_from_events"], 0)
        self.assertEqual(counts["received_frames"], 2)

    def test_out_of_order_close_logs_are_reconciled_by_removal(self):
        counts = runner.log_counts("device_registered device_id=a online_devices=1\n"
                                   "device_registered device_id=b online_devices=2\n"
                                   "device_connection_down connection=c1 device_id=a registry_removed=true "
                                   "online_devices=0 received_frames=4 rejected_frames=0\n"
                                   "device_connection_down connection=c2 device_id=b registry_removed=true "
                                   "online_devices=1 received_frames=4 rejected_frames=0\n")
        self.assertEqual(counts["last_logged_online"], 1)
        self.assertEqual(counts["final_online_from_events"], 0)
        self.assertEqual(counts["unique_registry_removals"], 2)
        self.assertTrue(counts["observed_empty_on_registered_close"])

    def test_interleaved_timestamp_does_not_hide_event(self):
        counts = runner.log_counts("[INFO]2026/09/05 11:16:03device_connection_down "
                                   "connection=c device_id=x registry_removed=true "
                                   "online_devices=0 received_frames=1 rejected_frames=0\n")
        self.assertEqual(counts["connections_down"], 1)
        self.assertEqual(counts["registry_removals"], 1)


class SamplerTest(unittest.TestCase):
    def test_fd_permission_race_is_skipped_only_after_confirmed_exit(self):
        child = Mock()
        child.wait.return_value = 0
        with patch.object(runner.Path, "iterdir", side_effect=PermissionError("exiting")):
            self.assertIsNone(runner.sample(os.getpid(), child))
        child.wait.assert_called_once_with(timeout=0.05)

    def test_live_process_permission_failure_is_not_hidden(self):
        child = Mock()
        child.wait.side_effect = subprocess.TimeoutExpired("child", 0.05)
        with patch.object(runner.Path, "iterdir", side_effect=PermissionError("live")):
            with self.assertRaises(PermissionError):
                runner.sample(os.getpid(), child)


class AsyncLoadTest(unittest.IsolatedAsyncioTestCase):
    async def exercise(self, mode):
        tasks = set()

        async def reply(reader, writer):
            tasks.add(asyncio.current_task())
            try:
                while True:
                    size = struct.unpack("!I", await reader.readexactly(4))[0]
                    fields = load.WIRE["parse_body"]((await reader.readexactly(size)).decode())
                    if mode == "disconnect" and fields["type"] == "heartbeat":
                        return
                    if mode == "timeout":
                        await reader.read()  # Client must enforce its own ACK deadline.
                        return
                    if mode == "bad_length":
                        writer.write(struct.pack("!I", load.MAX_BODY + 1))
                    else:
                        kind = dict(register="register_ack", heartbeat="heartbeat_ack",
                                    status_report="status_ack", config_snapshot="config_snapshot_ack")[fields["type"]]
                        device_id = "wrong" if mode == "wrong_id" else fields["device_id"]
                        payload = load.frame(f"type={kind}\nstatus=ok\ndevice_id={device_id}")
                        writer.write(payload[:2])
                        await writer.drain()
                        await asyncio.sleep(0)
                        writer.write(payload[2:])  # Fragmented header + body.
                    await writer.drain()
            except (asyncio.IncompleteReadError, ConnectionError):
                pass
            finally:
                writer.close()
                await writer.wait_closed()
                tasks.discard(asyncio.current_task())

        server = await asyncio.start_server(reply, "127.0.0.1", 0)
        options = argparse.Namespace(clients=2, connect_rate=100, heartbeat_interval=0.05,
                                     status_interval=0.05, duration=0.25, ack_timeout=0.1,
                                     host="127.0.0.1", port=server.sockets[0].getsockname()[1])
        async with server:
            result = await asyncio.wait_for(load.run_load(options), timeout=3)
        if tasks:
            await asyncio.wait_for(asyncio.gather(*list(tasks)), timeout=1)
        return result

    async def test_full_lifecycle_with_fragmented_acks(self):
        result = await self.exercise("ok")
        self.assertEqual(result["registered"], 2)
        self.assertEqual(result["normal_disconnects"], 2)
        self.assertEqual(result["sent_messages"], result["acked_messages"])
        self.assertEqual(result["acked_by_type"]["config_snapshot"], 2)
        self.assertEqual(result["steady_acked_by_type"]["heartbeat"], 10)
        self.assertEqual(result["steady_acked_by_type"]["status_report"], 10)
        self.assertEqual(result["missed_deadlines"], 0)

    async def test_wrong_ack_identity(self):
        result = await self.exercise("wrong_id")
        self.assertEqual(result["register_failed"], 2)
        self.assertEqual(result["protocol_errors"], 2)

    async def test_invalid_ack_length(self):
        result = await self.exercise("bad_length")
        self.assertEqual(result["protocol_errors"], 2)
        self.assertEqual(result["registered"], 0)

    async def test_ack_timeout_is_bounded(self):
        result = await self.exercise("timeout")
        self.assertEqual(result["register_failed"], 2)
        self.assertLess(result["elapsed_seconds"], 1)

    async def test_disconnect_after_registration_is_not_hidden(self):
        result = await self.exercise("disconnect")
        self.assertEqual(result["registered"], 2)
        self.assertEqual(result["disconnected_unexpectedly"], 2)
        self.assertEqual(result["normal_disconnects"], 0)


if __name__ == "__main__":
    unittest.main()
