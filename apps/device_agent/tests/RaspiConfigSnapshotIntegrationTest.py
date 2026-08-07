#!/usr/bin/env python3

import argparse
import os
import subprocess
import tempfile
import time


def wait_for_log(path, text, timeout=5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        with open(path, "r", encoding="utf-8", errors="replace") as stream:
            if text in stream.read():
                return
        time.sleep(0.05)
    raise AssertionError(f"log did not contain: {text}")


def stop_process(process):
    if process.poll() is not None:
        return
    process.terminate()
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=3)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", required=True)
    parser.add_argument("--agent", required=True)
    parser.add_argument("--port", type=int, default=19091)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(
        prefix="raspi-config-snapshot-test-"
    ) as temp_dir:
        server_log_path = os.path.join(temp_dir, "server.log")
        with open(server_log_path, "w", encoding="utf-8") as server_log:
            server = subprocess.Popen(
                [
                    args.server,
                    "--host",
                    "127.0.0.1",
                    "--port",
                    str(args.port),
                    "--threads",
                    "2",
                ],
                stdout=server_log,
                stderr=subprocess.STDOUT,
                text=True,
            )

        agent = None
        try:
            wait_for_log(server_log_path, "device_server_listening")
            agent = subprocess.Popen(
                [
                    args.agent,
                    "--host",
                    "127.0.0.1",
                    "--port",
                    str(args.port),
                    "--device-id",
                    "raspi-config-e2e-001",
                    "--heartbeat-interval-ms",
                    "10000",
                    "--status-interval-ms",
                    "10000",
                    "--config-interval-ms",
                    "200",
                    "--reconnect-interval-ms",
                    "1000",
                ],
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
            )

            wait_for_log(
                server_log_path,
                "device_config_snapshot device_id=raspi-config-e2e-001",
            )
            stop_process(agent)
            output, _ = agent.communicate(timeout=3)
            if "agent config_snapshot_ok device_id=raspi-config-e2e-001" not in output:
                raise AssertionError(
                    "Agent did not validate config_snapshot_ack:\n" + output
                )

            with open(
                server_log_path,
                "r",
                encoding="utf-8",
                errors="replace",
            ) as stream:
                server_output = stream.read()
            if "hostname=" not in server_output or "interfaces=" not in server_output:
                raise AssertionError(
                    "server did not log collected snapshot metadata"
                )

            print(
                "raspi config snapshot integration passed: "
                "linux_collection=1 encoded_frame=1 server_saved=1 ack_validated=1"
            )
        finally:
            if agent is not None:
                stop_process(agent)
            stop_process(server)


if __name__ == "__main__":
    main()
