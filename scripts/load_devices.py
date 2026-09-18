#!/usr/bin/env python3
"""Bounded, single-inflight-per-device load using the existing wire protocol.

No reconnect: a failed device fails the experiment instead of hiding outages.
Duration is the common steady window AFTER all connection attempts finish.
"""
import argparse
import asyncio
from collections import Counter
import json
import math
from pathlib import Path
import runpy
import struct
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
WIRE = runpy.run_path(str(ROOT / "apps/device_manager/tests/integration_test.py"))
frame = WIRE["frame"]
register_body = WIRE["register_body"]
MAX_BODY = WIRE["MAX_BODY"]


class ProtocolError(Exception):
    pass


class RequestRejected(Exception):
    pass


def parse_ack(body, expected_type, device_id):
    try:
        lines = body.decode("utf-8").splitlines()
        fields = WIRE["parse_body"](body.decode("utf-8"))
        if len(fields) != len(lines) or any(not k or not v for k, v in fields.items()):
            raise ValueError("duplicate/empty fields")
        if fields.get("type") == "error" and fields.get("code") and fields.get("message"):
            raise RequestRejected(str(fields))
        if (fields.get("type"), fields.get("device_id")) != (expected_type, device_id):
            raise ValueError(str(fields))
        if expected_type == "register_ack" and fields.get("status") == "rejected":
            raise RequestRejected(str(fields))
        if fields.get("status") != "ok":
            raise ValueError(str(fields))
        return fields
    except (ValueError, UnicodeError) as exc:
        raise ProtocolError(str(exc)) from exc


def status_body(device_id):
    # Synthetic values, same schema as DeviceProtocol::buildStatusReportRequest.
    return (f"type=status_report\ndevice_id={device_id}\ncpu_usage=12.5\n"
            "memory_usage=45.0\ndisk_usage=60.2\ntemperature=48.6\nuptime_seconds=3600")


def snapshot_body(device_id):
    # A valid synthetic snapshot, not a Raspberry Pi system collection.
    return (f"type=config_snapshot\ndevice_id={device_id}\nhostname=load-simulator\n"
            f"collected_at_epoch_seconds={int(time.time())}\n"
            "default_route_dev=eth0\ndefault_route_via=192.0.2.1\n"
            "dns_count=1\ndns_0=192.0.2.1\ninterface_count=1\n"
            "interface_0_name=eth0\ninterface_0_up=true\ninterface_0_ipv4=192.0.2.2\n"
            "neighbor_count=0")


def distribution(values):
    if not values:
        return {"count": 0, "p50": None, "p95": None, "p99": None, "max": None}
    ordered = sorted(values)
    return dict(count=len(values), max=ordered[-1], **{
        f"p{p}": ordered[max(0, math.ceil(p / 100 * len(ordered)) - 1)]
        for p in (50, 95, 99)})


def within_window(offset, duration):
    # Exclusive end; avoid inventing a final request from float roundoff.
    return offset < duration and not math.isclose(offset, duration, rel_tol=0, abs_tol=1e-9)


async def run_load(options):
    loop = asyncio.get_running_loop()
    started = loop.time()
    release = asyncio.Event()
    ready = asyncio.Event()
    settled = 0
    active = 0
    live_registered = 0
    stats = Counter()
    sent_types, ack_types, steady_types = Counter(), Counter(), Counter()
    rtts, lags = [], []
    errors = []
    phase = {"start": None, "end": None}
    prefix = "load-" + uuid.uuid4().hex[:8]

    async def exchange(reader, writer, body, kind, device_id, measured=False):
        payload = frame(body)
        if not 0 < len(payload) - 4 <= MAX_BODY:
            raise ProtocolError("outgoing frame exceeds protocol limit")
        begin = loop.time()
        writer.write(payload)
        stats["sent_messages"] += 1
        stats["tx_application_bytes"] += len(payload)
        sent_types[kind] += 1

        async def read_reply():
            await writer.drain()
            header = await reader.readexactly(4)
            stats["rx_application_bytes"] += 4
            size = struct.unpack("!I", header)[0]
            if not 0 < size <= MAX_BODY:
                raise ProtocolError(f"invalid ACK length {size}")
            reply = await reader.readexactly(size)
            stats["rx_application_bytes"] += size
            expected = {"register": "register_ack", "heartbeat": "heartbeat_ack",
                        "status_report": "status_ack", "config_snapshot": "config_snapshot_ack"}
            parse_ack(reply, expected[kind], device_id)

        await asyncio.wait_for(read_reply(), options.ack_timeout)
        completed = loop.time()
        stats["acked_messages"] += 1
        ack_types[kind] += 1
        if measured and phase["start"] <= begin <= completed < phase["end"]:
            steady_types[kind] += 1
            rtts.append((completed - begin) * 1000)

    async def device(index):
        nonlocal settled, active, live_registered
        writer = None
        registered = False
        setup_done = False
        try:
            # Launcher controls rate; it never catches up by bursting connects.
            reader, writer = await asyncio.wait_for(
                asyncio.open_connection(options.host, options.port), options.ack_timeout)
            stats["connected"] += 1
            active += 1
            stats["peak_active"] = max(stats["peak_active"], active)
            device_id = f"{prefix}-{index:06d}"
            await exchange(reader, writer, register_body(device_id), "register", device_id)
            registered = True
            live_registered += 1
            stats["registered"] += 1
            await exchange(reader, writer, snapshot_body(device_id), "config_snapshot", device_id)
            settled += 1
            setup_done = True
            if settled == options.clients:
                ready.set()
            while not release.is_set():
                try:
                    await asyncio.wait_for(release.wait(), options.heartbeat_interval)
                except asyncio.TimeoutError:
                    await exchange(reader, writer, f"type=heartbeat\ndevice_id={device_id}",
                                   "heartbeat", device_id)

            intervals = {"heartbeat": options.heartbeat_interval,
                         "status_report": options.status_interval}
            # Spread scheduled traffic across the interval rather than a global burst.
            offsets = {kind: index / options.clients * interval
                       for kind, interval in intervals.items()}
            sequence = Counter()
            due = dict(offsets)

            def advance(kind):
                sequence[kind] += 1
                due[kind] = offsets[kind] + sequence[kind] * intervals[kind]

            while True:
                kind = min(due, key=due.get)
                if not within_window(due[kind], options.duration):
                    break
                deadline = phase["start"] + due[kind]
                await asyncio.sleep(max(0, deadline - loop.time()))
                if loop.time() >= phase["end"]:
                    stats["missed_deadlines"] += 1
                    break
                lags.append(max(0, loop.time() - deadline) * 1000)
                body = (f"type=heartbeat\ndevice_id={device_id}"
                        if kind == "heartbeat" else status_body(device_id))
                await exchange(reader, writer, body, kind, device_id, measured=True)
                advance(kind)
                # Do not hide backpressure by producing a catch-up burst.
                while (due[kind] < loop.time() - phase["start"] and
                       within_window(due[kind], options.duration)):
                    stats["missed_deadlines"] += 1
                    advance(kind)
            await asyncio.sleep(max(0, phase["end"] - loop.time()))
            if reader.at_eof():
                raise ConnectionError("EOF before planned close")
            stats["normal_disconnects"] += 1
        except (OSError, asyncio.TimeoutError, asyncio.IncompleteReadError,
                ProtocolError, RequestRejected) as exc:
            if writer is None:
                stats["connect_failed"] += 1
            elif not registered:
                stats["register_failed"] += 1
            else:
                stats["disconnected_unexpectedly"] += 1
            if isinstance(exc, ProtocolError):
                stats["protocol_errors"] += 1
            if isinstance(exc, RequestRejected):
                stats["server_rejections"] += 1
            if len(errors) < 20:
                errors.append(f"device {index}: {type(exc).__name__}: {exc}")
        finally:
            if not setup_done:
                settled += 1
                if settled == options.clients:
                    ready.set()
            if registered:
                live_registered -= 1
            if writer is not None:
                active -= 1
                writer.close()
                try:
                    await asyncio.wait_for(writer.wait_closed(), options.ack_timeout)
                except (OSError, asyncio.TimeoutError):
                    pass

    tasks = []
    for index in range(options.clients):
        tasks.append(asyncio.create_task(device(index)))
        await asyncio.sleep(1 / options.connect_rate)
    await ready.wait()
    phase["start"] = loop.time()
    phase["end"] = phase["start"] + options.duration
    stats["steady_start_live_registered"] = live_registered
    release.set()
    await asyncio.gather(*tasks)
    keys = ("connected", "registered", "register_failed", "connect_failed",
            "disconnected_unexpectedly", "normal_disconnects", "sent_messages",
            "acked_messages", "protocol_errors", "tx_application_bytes",
            "rx_application_bytes", "missed_deadlines", "peak_active",
            "steady_start_live_registered", "server_rejections")
    return dict(options=vars(options), requested_clients=options.clients,
                **{key: stats[key] for key in keys}, sent_by_type=dict(sent_types),
                acked_by_type=dict(ack_types), steady_acked_by_type=dict(steady_types),
                steady_messages=sum(steady_types.values()),
                steady_msg_per_second=sum(steady_types.values()) / options.duration,
                steady_start=phase["start"], steady_end=phase["end"],
                elapsed_seconds=loop.time() - started,
                ack_rtt_ms=distribution(rtts), scheduling_lag_ms=distribution(lags),
                errors=errors)


def parser():
    result = argparse.ArgumentParser(description=__doc__)
    result.add_argument("--clients", type=int, required=True)
    result.add_argument("--connect-rate", type=float, default=100)
    result.add_argument("--heartbeat-interval", type=float, default=5)
    result.add_argument("--status-interval", type=float, default=5)
    result.add_argument("--duration", type=float, default=20)
    result.add_argument("--host", default="127.0.0.1")
    result.add_argument("--port", type=int, default=19490)
    result.add_argument("--ack-timeout", type=float, default=5)
    result.add_argument("--output", required=True)
    return result


def main():
    arguments = parser()
    options = arguments.parse_args()
    if not 1 <= options.port <= 65535 or options.clients < 1:
        arguments.error("positive clients and a valid port are required")
    for key in ("connect_rate", "heartbeat_interval", "status_interval", "duration", "ack_timeout"):
        if not math.isfinite(getattr(options, key)) or getattr(options, key) <= 0:
            arguments.error(f"{key} must be finite and positive")
    output = Path(options.output).resolve()
    if ROOT not in output.parents:
        arguments.error("output must be inside the repository")
    # Reserve the result path before opening any connection. Never overwrite evidence.
    with output.open("x") as stream:
        result = asyncio.run(run_load(options))
        json.dump(result, stream, indent=2)
        stream.write("\n")
    print(json.dumps(result))
    return 0 if (result["registered"] == options.clients and
                 result["normal_disconnects"] == options.clients and
                 result["sent_messages"] == result["acked_messages"] and
                 result["missed_deadlines"] == 0) else 1


if __name__ == "__main__":
    raise SystemExit(main())
