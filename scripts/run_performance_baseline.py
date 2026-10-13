#!/usr/bin/env python3
"""Linux, loopback-only staircase: fresh steps or same-process soak; stop on failure.

All outputs are exclusive-created inside the repository. Only processes started
by this runner are terminated. /proc sampling does not instrument production code.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import resource
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
TICKS = os.sysconf("SC_CLK_TCK")


def save(path, data):
    with path.open("x") as stream:
        json.dump(data, stream, indent=2)
        stream.write("\n")


def sample(pid, process=None):
    try:
        base = Path(f"/proc/{pid}")
        stat = (base / "stat").read_text().rsplit(")", 1)[1].split()
        status = dict(line.split(":", 1) for line in (base / "status").read_text().splitlines())
        return dict(time=time.monotonic(), cpu_seconds=(int(stat[11]) + int(stat[12])) / TICKS,
                    rss_kib=int(status.get("VmRSS", "0 kB").split()[0]),
                    threads=int(status["Threads"]), fd=len(list((base / "fd").iterdir())))
    except (FileNotFoundError, ProcessLookupError):
        return None
    except PermissionError:
        # /proc fd access can lose permission while a child is exiting. Only
        # discard this sample after wait() confirms exit; living-process access
        # failures remain fatal rather than silently hiding missing evidence.
        if process is None:
            raise
        try:
            process.wait(timeout=0.05)
        except subprocess.TimeoutExpired:
            raise PermissionError(f"cannot sample live process {pid}")
        return None


def summarize(samples, name, start, end):
    selected = [item[name] for item in samples
                if item[name] and start <= item[name]["time"] <= end]
    if len(selected) < 2:
        return None
    first, last = selected[0], selected[-1]
    cpu = [(b["cpu_seconds"] - a["cpu_seconds"]) / (b["time"] - a["time"]) * 100
           for a, b in zip(selected, selected[1:])]
    return dict(sample_count=len(selected), sampled_seconds=last["time"] - first["time"],
                cpu_mean_percent=(last["cpu_seconds"] - first["cpu_seconds"]) /
                (last["time"] - first["time"]) * 100,
                cpu_peak_percent=max(cpu), rss_peak_kib=max(x["rss_kib"] for x in selected),
                fd_peak=max(x["fd"] for x in selected),
                threads_peak=max(x["threads"] for x in selected))


def log_counts(content):
    def count(event):
        # A different thread's timestamp can directly precede this intact message
        # ("11:16:03device_connection_down ..."). Do not require a word boundary.
        return len(re.findall(re.escape(event) + r" ", content))

    def maximum(field):
        return max([int(n) for n in re.findall(r"\b" + field + r"=(\d+)", content)], default=0)

    # Prefixes may interleave in the existing synchronous logger. Missing evidence
    # fails reconciliation; it is never silently interpreted as a passing run.
    down = re.findall(r"device_connection_down connection=\S+ device_id=(\S+) "
                      r"registry_removed=(true|false) online_devices=(\d+) "
                      r"received_frames=\d+ rejected_frames=\d+", content)
    removed_ids = [device_id for device_id, removed, _ in down if removed == "true"]
    return dict(connections_up=count("device_connection_up"),
                connections_down=count("device_connection_down"),
                registered=count("device_registered"),
                duplicate_registration_rejected=count("device_register_rejected"),
                received_frames=maximum("received_frames"),
                rejected_frames=maximum("rejected_frames"),
                heartbeat_timeouts=count("device_timeout"),
                invalid_frame_lengths=count("invalid_frame_length"),
                online_peak=maximum("online_devices"),
                # Multi-reactor logs can arrive out of state-update order. Use
                # balanced successful add/remove events, NOT the last printed size.
                final_online_from_events=count("device_registered") - len(removed_ids),
                registry_removals=len(removed_ids), unique_registry_removals=len(set(removed_ids)),
                observed_empty_on_registered_close=any(removed == "true" and online == "0"
                                                       for _, removed, online in down),
                last_logged_online=int(down[-1][2]) if down else None,
                by_type={kind: count(event) for kind, event in (
                    ("register", "device_registered"), ("heartbeat", "device_heartbeat"),
                    ("status_report", "device_status_report"),
                    ("config_snapshot", "device_config_snapshot"))})


def stop(process):
    if process is not None and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def run_step(options, clients, directory, shared=None):
    directory.mkdir()
    server = shared.get("server") if shared is not None else None
    generator = None
    fresh = server is None
    previous_frames = shared.get("received_frames", 0) if shared is not None else 0
    previous_rejected = shared.get("rejected_frames", 0) if shared is not None else 0
    samples = []
    server_command = [str(Path(options.server).resolve()), "--host", "127.0.0.1",
                      "--port", str(options.port), "--threads", str(options.threads),
                      "--heartbeat-timeout-seconds", str(max(30, math.ceil(options.heartbeat_interval * 3))),
                      "--heartbeat-scan-seconds", "1"]
    generator_command = [sys.executable, "-B", str(ROOT / "scripts/load_devices.py"),
                         "--clients", str(clients), "--host", "127.0.0.1",
                         "--port", str(options.port), "--connect-rate", str(options.connect_rate),
                         "--heartbeat-interval", str(options.heartbeat_interval),
                         "--status-interval", str(options.status_interval),
                         "--duration", str(options.duration), "--output", str(directory / "load.json")]
    result = dict(clients=clients, server_command=server_command,
                  generator_command=generator_command, stable=False)
    log_path = (directory.parent if shared is not None else directory) / "server.log"
    log_offset = log_path.stat().st_size if log_path.exists() else 0
    try:
        if fresh:
            # Refuse an occupied port, even if the existing service uses SO_REUSEPORT.
            with socket.socket() as check:
                check.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                check.bind(("127.0.0.1", options.port))
        with log_path.open("x" if fresh else "a") as server_log, (directory / "generator.log").open("x") as gen_log:
            if fresh:
                server = subprocess.Popen(server_command, stdout=server_log, stderr=subprocess.STDOUT)
                if shared is not None:
                    shared.update(server=server, started=time.monotonic())
                deadline = time.monotonic() + 5
                while True:
                    if server.poll() is not None:
                        raise RuntimeError("server exited during startup")
                    try:
                        with socket.create_connection(("127.0.0.1", options.port), timeout=0.2):
                            break
                    except OSError:
                        if time.monotonic() > deadline:
                            raise RuntimeError("server readiness timeout")
                        time.sleep(0.05)
                # One readiness connection is separately accounted, with no messages.
                time.sleep(0.3)
                if shared is not None:
                    shared.update(baseline=sample(server.pid, server))
            baseline = shared["baseline"] if shared is not None else sample(server.pid, server)
            result.update(server_pid=server.pid, server_start_ticks=Path(f"/proc/{server.pid}/stat").read_text().rsplit(")", 1)[1].split()[19])
            initial_log_bytes = log_path.stat().st_size
            generator = subprocess.Popen(generator_command, stdout=gen_log, stderr=subprocess.STDOUT)
            deadline = time.monotonic() + clients / options.connect_rate + options.duration + 30
            while generator.poll() is None:
                samples.append(dict(time=time.monotonic(), server=sample(server.pid, server),
                                    generator=sample(generator.pid, generator), log_bytes=log_path.stat().st_size))
                if server.poll() is not None:
                    raise RuntimeError("server exited under load")
                if time.monotonic() > deadline:
                    raise RuntimeError("generator exceeded bounded run time")
                time.sleep(0.25)
            deadline = time.monotonic() + 5
            post = sample(server.pid, server)
            while post and post["fd"] != baseline["fd"] and time.monotonic() < deadline:
                time.sleep(0.1)
                post = sample(server.pid, server)
            time.sleep(0.2)
            load = json.loads((directory / "load.json").read_text())
            with log_path.open("rb") as stream:
                stream.seek(log_offset)
                round_log = stream.read().decode(errors="replace")
            if shared is not None:
                (directory / "server.log").write_text(round_log)
            counts = log_counts(round_log)
            cumulative_frames = counts["received_frames"]
            cumulative_rejected = counts["rejected_frames"]
            counts["received_frames"] -= previous_frames
            counts["rejected_frames"] -= previous_rejected
            if shared is not None:
                shared.update(received_frames=cumulative_frames, rejected_frames=cumulative_rejected)
            result.update(cumulative_received_frames=cumulative_frames,
                          cumulative_rejected_frames=cumulative_rejected)
            start, end = load["steady_start"], load["steady_end"]
            steady_samples = [s for s in samples if start <= s["time"] <= end]
            log_rate = ((steady_samples[-1]["log_bytes"] - steady_samples[0]["log_bytes"]) /
                        (steady_samples[-1]["time"] - steady_samples[0]["time"])
                        if len(steady_samples) >= 2 else None)
            server_steady = summarize(samples, "server", start, end)
            generator_steady = summarize(samples, "generator", start, end)
            checks = dict(no_resource_pressure=bool(server_steady and generator_steady and
                          server_steady["rss_peak_kib"] < 524288 and
                          generator_steady["rss_peak_kib"] < 524288 and
                          server_steady["cpu_mean_percent"] < 350 and
                          generator_steady["cpu_mean_percent"] < 90),
                          requests_acknowledged=load["sent_messages"] == load["acked_messages"],
                          no_missed_deadlines=load["missed_deadlines"] == 0,
                          generator_exit_ok=generator.returncode == 0,
                          server_alive=server.poll() is None,
                          all_live_at_steady_start=load["steady_start_live_registered"] == clients,
                          server_registered_all=counts["registered"] == clients,
                          frames_reconciled=counts["received_frames"] == load["sent_messages"],
                          types_reconciled=counts["by_type"] == load["acked_by_type"],
                          no_rejected_frames=counts["rejected_frames"] == 0,
                          no_invalid_lengths=counts["invalid_frame_lengths"] == 0,
                          no_heartbeat_timeouts=counts["heartbeat_timeouts"] == 0,
                          all_connections_closed=counts["connections_up"] == clients + int(fresh) and
                          counts["connections_down"] == clients + int(fresh),
                          registry_empty=counts["final_online_from_events"] == 0 and
                          counts["unique_registry_removals"] == clients and
                          counts["observed_empty_on_registered_close"],
                          fd_restored=post is not None and post["fd"] == baseline["fd"],
                          samples_available=len(steady_samples) >= 2)
            result.update(stable=all(checks.values()), checks=checks, load=load, server_events=counts,
                          server_baseline=baseline, server_after_disconnect=post,
                          server_steady=summarize(samples, "server", start, end),
                          generator_steady=summarize(samples, "generator", start, end),
                          log_growth_bytes=log_path.stat().st_size - initial_log_bytes,
                          steady_log_bytes_per_second=log_rate, readiness_connections=int(fresh))
    except (OSError, ValueError, RuntimeError) as exc:
        result["error"] = f"{type(exc).__name__}: {exc}"
    finally:
        stop(generator)
        if shared is None:
            stop(server)
        result["server_exit_after_cleanup"] = server.returncode if server else None
        save(directory / "samples.json", samples)
        save(directory / "result.json", result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", required=True)
    parser.add_argument("--output-dir", required=True)
    parser.add_argument("--steps", default="10,50,100,200,500")
    parser.add_argument("--duration", type=float, default=30)
    parser.add_argument("--connect-rate", type=float, default=100)
    parser.add_argument("--heartbeat-interval", type=float, default=5)
    parser.add_argument("--status-interval", type=float, default=5)
    parser.add_argument("--port", type=int, default=19490)
    parser.add_argument("--threads", type=int, default=3)
    parser.add_argument("--soak-seconds", type=float, default=0,
                        help="repeat the single --steps value in one server for at least this long")
    options = parser.parse_args()
    try:
        steps = [int(s) for s in options.steps.split(",")]
    except ValueError:
        parser.error("steps must be comma-separated positive integers")
    if not steps or min(steps) < 1 or steps != sorted(set(steps)):
        parser.error("steps must be strictly increasing positive integers")
    if not 1 <= options.port <= 65535 or options.threads < 0:
        parser.error("invalid port or threads")
    for key in ("duration", "connect_rate", "heartbeat_interval", "status_interval"):
        if not math.isfinite(getattr(options, key)) or getattr(options, key) <= 0:
            parser.error(f"{key} must be finite and positive")
    if not math.isfinite(options.soak_seconds) or options.soak_seconds < 0:
        parser.error("soak-seconds must be finite and nonnegative")
    if options.soak_seconds and len(steps) != 1:
        parser.error("soak requires exactly one client count")
    directory = Path(options.output_dir).resolve()
    if ROOT not in directory.parents:
        parser.error("output directory must be inside repository")
    directory.mkdir()  # Exclusive: never overwrite previous evidence.
    metadata = dict(timestamp_utc=datetime.now(timezone.utc).isoformat(),
                    platform=platform.platform(), python=sys.version, cpu_count=os.cpu_count(),
                    affinity_cpu_count=len(os.sched_getaffinity(0)),
                    cpu_model=next((s.split(":", 1)[1].strip() for s in
                                    Path("/proc/cpuinfo").read_text().splitlines()
                                    if s.startswith("model name")), "unknown"),
                    memory_total=Path("/proc/meminfo").read_text().splitlines()[0],
                    nofile_limits=resource.getrlimit(resource.RLIMIT_NOFILE),
                    clock_ticks_per_second=TICKS, sample_interval_seconds=0.25,
                    cpu_percent_basis="one logical CPU = 100%", options=vars(options),
                    artifact_sha256={str(path): hashlib.sha256(path.read_bytes()).hexdigest()
                                     for path in (Path(options.server).resolve(),
                                                  ROOT / "scripts/load_devices.py",
                                                  Path(__file__).resolve())},
                    git_head=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
                    git_status=subprocess.check_output(["git", "status", "--short"], cwd=ROOT, text=True))
    save(directory / "environment.json", metadata)
    results = []
    shared = {} if options.soak_seconds else None
    completed = False
    try:
        index = 0
        while True:
            clients = steps[0] if shared is not None else steps[index]
            name = f"round-{index + 1:03d}" if shared is not None else str(clients)
            print(f"Starting {name}: {clients} clients", flush=True)
            result = run_step(options, clients, directory / name, shared)
            results.append(result)
            print(json.dumps(dict(round=name, stable=result["stable"],
                                  checks=result.get("checks"), error=result.get("error"))), flush=True)
            index += 1
            if not result["stable"]:
                break
            if shared is not None:
                if time.monotonic() - shared["started"] >= options.soak_seconds:
                    completed = True
                    break
            elif index == len(steps):
                completed = True
                break
    finally:
        soak = None
        if shared is not None:
            process = shared.get("server")
            soak = dict(server_pid=process.pid if process else None,
                        observed_alive_seconds=time.monotonic() - shared["started"]
                        if "started" in shared else 0,
                        alive_before_cleanup=process is not None and process.poll() is None,
                        completed=completed)
            stop(process)
            soak["exit_after_cleanup"] = process.returncode if process else None
        save(directory / "summary.json", dict(environment=metadata, results=results, soak=soak))
    return 0 if completed else 1


if __name__ == "__main__":
    raise SystemExit(main())
