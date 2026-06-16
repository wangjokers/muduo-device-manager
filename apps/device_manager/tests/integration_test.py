#!/usr/bin/env python3

import argparse
import os
import re
import socket
import struct
import subprocess
import tempfile
import time


MAX_BODY = 64 * 1024


def frame(body):
    encoded = body.encode("utf-8")
    return struct.pack("!I", len(encoded)) + encoded


def register_body(device_id):
    return (
        "type=register\n"
        f"device_id={device_id}\n"
        "device_type=edge-sensor\n"
        "software_version=1.0.0"
    )


def recv_exact(sock, size):
    data = b""
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise RuntimeError("unexpected EOF")
        data += chunk
    return data


def recv_frame(sock):
    length = struct.unpack("!I", recv_exact(sock, 4))[0]
    if length == 0 or length > MAX_BODY:
        raise RuntimeError(f"invalid response length: {length}")
    return recv_exact(sock, length).decode("utf-8")


def parse_body(body):
    return dict(line.split("=", 1) for line in body.splitlines())


def wait_for_log(path, text, timeout=5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        with open(path, "r", encoding="utf-8", errors="replace") as stream:
            if text in stream.read():
                return
        time.sleep(0.05)
    raise AssertionError(f"log did not contain: {text}")


def run_agent(agent, port, device_id, hold_seconds):
    return subprocess.Popen(
        [
            agent,
            "--host",
            "127.0.0.1",
            "--port",
            str(port),
            "--device-id",
            device_id,
            "--hold-seconds",
            str(hold_seconds),
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )


def collect_agent(process, expected_status):
    output, _ = process.communicate(timeout=10)
    if f"status={expected_status}" not in output:
        raise AssertionError(f"unexpected agent output: {output}")
    return output.strip()


def connect(port):
    return socket.create_connection(("127.0.0.1", port), timeout=3)


def wait_for_close(sock):
    sock.settimeout(3)
    data = sock.recv(1)
    if data:
        raise AssertionError("connection was not closed")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", required=True)
    parser.add_argument("--agent", required=True)
    parser.add_argument("--port", type=int, default=19090)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="device-manager-test-") as temp_dir:
        log_path = os.path.join(temp_dir, "device_server.log")
        with open(log_path, "w", encoding="utf-8") as server_log:
            server = subprocess.Popen(
                [
                    args.server,
                    "--host",
                    "127.0.0.1",
                    "--port",
                    str(args.port),
                    "--threads",
                    "3",
                ],
                stdout=server_log,
                stderr=subprocess.STDOUT,
                text=True,
            )

        try:
            wait_for_log(log_path, "device_server_listening")

            single = run_agent(args.agent, args.port, "single-001", 0)
            collect_agent(single, "ok")
            wait_for_log(log_path, "device_id=single-001 registry_removed=true")

            concurrent = [
                run_agent(args.agent, args.port, f"batch-{index:03d}", 1)
                for index in range(1, 6)
            ]
            for process in concurrent:
                collect_agent(process, "ok")
            wait_for_log(log_path, "online_devices=5")
            wait_for_log(log_path, "device_id=batch-005 registry_removed=true")
            wait_for_log(log_path, "online_devices=0")

            first_duplicate = run_agent(args.agent, args.port, "duplicate-001", 2)
            wait_for_log(log_path, "device_registered device_id=duplicate-001")
            second_duplicate = run_agent(args.agent, args.port, "duplicate-001", 0)
            collect_agent(second_duplicate, "rejected")
            collect_agent(first_duplicate, "ok")
            wait_for_log(log_path, "reason=duplicate_device_id")

            with connect(args.port) as sock:
                payload = frame(register_body("partial-001"))
                sock.sendall(payload[:2])
                sock.settimeout(0.2)
                try:
                    sock.recv(1)
                    raise AssertionError("partial frame triggered a response")
                except socket.timeout:
                    pass
                sock.sendall(payload[2:])
                response = parse_body(recv_frame(sock))
                assert response["status"] == "ok"

            with connect(args.port) as sock:
                sticky = frame(register_body("sticky-001")) + frame("type=unknown")
                sock.sendall(sticky)
                first = parse_body(recv_frame(sock))
                second = parse_body(recv_frame(sock))
                assert first["type"] == "register_ack" and first["status"] == "ok"
                assert second["type"] == "error"
                assert second["code"] == "unknown_message_type"

            for invalid_length in (0, MAX_BODY + 1):
                with connect(args.port) as sock:
                    sock.sendall(struct.pack("!I", invalid_length))
                    wait_for_close(sock)
            wait_for_log(log_path, "body_length=0")
            wait_for_log(log_path, f"body_length={MAX_BODY + 1}")

            unaffected = run_agent(args.agent, args.port, "after-invalid-001", 0)
            collect_agent(unaffected, "ok")
            wait_for_log(log_path, "device_id=after-invalid-001 registry_removed=true")

            time.sleep(0.2)
            with open(log_path, "r", encoding="utf-8", errors="replace") as stream:
                logs = stream.read()
            if "online_devices=0" not in logs:
                raise AssertionError("registry did not return to zero")

            registered_count = logs.count("device_registered device_id=")
            invalid_count = logs.count("invalid_frame_length")
            received_frame_counts = [
                int(value) for value in re.findall(r"received_frames=(\d+)", logs)
            ]
            parsed_frames = max(received_frame_counts)
            if parsed_frames != 12:
                raise AssertionError(f"expected 12 parsed frames, got {parsed_frames}")
            print(
                "integration passed: "
                "max_concurrent_devices=5 "
                f"successful_registrations={registered_count} "
                "duplicate_rejected=1 "
                "partial_frame=1 sticky_frames=2 "
                f"sent_valid_frames=12 parsed_frames={parsed_frames} "
                f"invalid_lengths_closed={invalid_count} "
                "final_online_devices=0"
            )
        finally:
            server.terminate()
            try:
                server.wait(timeout=3)
            except subprocess.TimeoutExpired:
                server.kill()
                server.wait(timeout=3)


if __name__ == "__main__":
    main()
