#!/usr/bin/env python3
"""Evidence-preserving capacity staircase; reuses the ACK/log reconciliation runner.

CPU percentages use one logical CPU = 100%. Only owned child processes are stopped.
Raw task counters and TCP states are saved alongside every original baseline result.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import resource
import subprocess
import time
from datetime import datetime, timezone

import run_performance_baseline as baseline

original_sample = baseline.sample
original_summarize = baseline.summarize
PORT = None


def counters(path):
    stat = (path / "stat").read_text().rsplit(")", 1)[1].split()
    status = dict(line.split(":", 1) for line in (path / "status").read_text().splitlines())
    return dict(cpu_seconds=(int(stat[11]) + int(stat[12])) / baseline.TICKS,
                minflt=int(stat[7]), majflt=int(stat[9]),
                voluntary=int(status["voluntary_ctxt_switches"]),
                involuntary=int(status["nonvoluntary_ctxt_switches"]),
                name=status["Name"].strip())


def sample(pid, process=None):
    result = original_sample(pid, process)
    if result is None:
        return None
    path = Path(f"/proc/{pid}")
    try:
        result.update(counters(path))
        result["tasks"] = {p.name: counters(p) for p in (path / "task").iterdir()}
        result["pid"] = pid
        result["nofile"] = next(line.strip() for line in (path / "limits").read_text().splitlines()
                                if line.startswith("Max open files"))
    except (FileNotFoundError, ProcessLookupError):
        return None
    # Local port selects the server side only, avoiding loopback double counting.
    states = {}
    queues = dict(tx=0, rx=0)
    for line in (path / "net/tcp").read_text().splitlines()[1:]:
        fields = line.split()
        if int(fields[1].split(":")[1], 16) == PORT:
            states[fields[3]] = states.get(fields[3], 0) + 1
            if fields[3] == "01":
                tx, rx = fields[4].split(":")
                queues["tx"] += int(tx, 16)
                queues["rx"] += int(rx, 16)
    result.update(tcp_states=states, tcp_queues_bytes=queues)
    host = [int(x) for x in Path("/proc/stat").read_text().splitlines()[0].split()[1:9]]
    result["host_cpu"] = dict(total=sum(host), idle=host[3] + host[4])
    return result


def summarize(samples, name, start, end):
    result = original_summarize(samples, name, start, end)
    if result is None:
        return None
    selected = [s[name] for s in samples if s[name] and start <= s[name]["time"] <= end]
    first, last = selected[0], selected[-1]
    elapsed = last["time"] - first["time"]
    result["fault_delta"] = {k: last[k] - first[k] for k in ("minflt", "majflt")}
    tasks = {}
    for tid in first["tasks"].keys() & last["tasks"].keys():
        a, b = first["tasks"][tid], last["tasks"][tid]
        windows = []
        for i, right in enumerate(selected):
            left = next((s for s in reversed(selected[:i])
                         if right["time"] - s["time"] >= 5), None)
            if left and tid in left["tasks"] and tid in right["tasks"]:
                windows.append(100 * (right["tasks"][tid]["cpu_seconds"] -
                                      left["tasks"][tid]["cpu_seconds"]) /
                               (right["time"] - left["time"]))
        tasks[tid] = dict(name=b["name"], role="main" if int(tid) == first["pid"] else "io",
                          cpu_mean_percent=100 * (b["cpu_seconds"] - a["cpu_seconds"]) / elapsed,
                          cpu_max_5s_percent=max(windows, default=0),
                          **{k + "_delta": b[k] - a[k] for k in
                             ("minflt", "majflt", "voluntary", "involuntary")})
    total = last["host_cpu"]["total"] - first["host_cpu"]["total"]
    idle = last["host_cpu"]["idle"] - first["host_cpu"]["idle"]
    result.update(tasks=tasks,
                  host_busy_percent=100 * (total-idle) / total if total else None,
                  rss_first_kib=first["rss_kib"], rss_last_kib=last["rss_kib"],
                  established_min=min(s["tcp_states"].get("01", 0) for s in selected),
                  established_max=max(s["tcp_states"].get("01", 0) for s in selected),
                  tcp_tx_queue_peak=max(s["tcp_queues_bytes"]["tx"] for s in selected),
                  tcp_rx_queue_peak=max(s["tcp_queues_bytes"]["rx"] for s in selected))
    return result


def main():
    global PORT
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", required=True)
    parser.add_argument("--output-dir", required=True)
    parser.add_argument("--port", type=int, default=19518)
    args = parser.parse_args()
    PORT = args.port
    directory = Path(args.output_dir).resolve()
    if baseline.ROOT not in directory.parents:
        parser.error("output must be inside repository")
    directory.mkdir()
    options = argparse.Namespace(server=args.server, port=args.port, threads=3,
                                 connect_rate=100, heartbeat_interval=1,
                                 status_interval=1, duration=60)
    files = [p for folder in ("src", "include", "apps/device_manager", "scripts")
             for p in (baseline.ROOT / folder).rglob("*")
             if p.suffix in (".cc", ".h", ".py")]
    files.append(Path(args.server).resolve())
    proc_paths = ["/proc/meminfo", "/proc/cpuinfo", "/proc/self/cgroup",
                  "/proc/sys/net/core/somaxconn", "/proc/sys/net/ipv4/tcp_max_syn_backlog",
                  "/proc/sys/net/ipv4/ip_local_port_range", "/proc/sys/net/ipv4/tcp_rmem",
                  "/proc/sys/net/ipv4/tcp_wmem", "/proc/sys/fs/file-max", "/proc/sys/fs/file-nr"]
    environment = dict(timestamp=datetime.now(timezone.utc).isoformat(), platform=platform.platform(),
                       cpu_count=os.cpu_count(), affinity=sorted(os.sched_getaffinity(0)),
                       nofile=resource.getrlimit(resource.RLIMIT_NOFILE),
                       options=vars(options), MUDUO_USE_POLL=os.getenv("MUDUO_USE_POLL"),
                       proc={p: Path(p).read_text() for p in proc_paths},
                       sha256={str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in files},
                       git_status=subprocess.check_output(["git", "status", "--short"], text=True),
                       git_head=subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip())
    baseline.save(directory / "environment.json", environment)
    baseline.sample, baseline.summarize = sample, summarize
    results = []
    reference_p99 = None
    for clients in (100, 500, 1000, 2000, 5000):
        print(f"Starting {clients}: 60s steady, heartbeat/status each 1s", flush=True)
        step = directory / str(clients)
        result = baseline.run_step(options, clients, step)
        flags = []
        if not result["stable"]:
            flags.extend(k for k, passed in result.get("checks", {}).items() if not passed)
            if result.get("error"):
                flags.append(result["error"])
        if "server_steady" in result:
            server = result["server_steady"]
            if max(t["cpu_max_5s_percent"] for t in server["tasks"].values()) >= 85:
                flags.append("thread_cpu_5s_ge_85")
            if server["host_busy_percent"] >= 85:
                flags.append("host_cpu_ge_85")
            if server["fd_peak"] >= resource.getrlimit(resource.RLIMIT_NOFILE)[0] * .8:
                flags.append("fd_ge_80pct_limit")
            if server["rss_last_kib"] - server["rss_first_kib"] > max(16384, server["rss_first_kib"] * .2):
                flags.append("rss_growth_gt_16MiB_and_20pct")
            p99 = result["load"]["ack_rtt_ms"]["p99"]
            if p99 and reference_p99 and p99 > max(50, reference_p99 * 5):
                flags.append("p99_gt_50ms_and_5x_baseline")
            if reference_p99 is None:
                reference_p99 = p99
            lines = (step / "server.log").read_text().splitlines()
            errors = [line for line in lines if "[ERROR]" in line or "[FATAL]" in line]
            result["error_log_count"] = len(errors)
            (step / "errors.log").write_text("\n".join(errors))
            if errors:
                flags.append("server_error_log")
        result["capacity_flags"] = flags
        result["capacity_pass"] = not flags and result["stable"]
        baseline.save(step / "capacity-result.json", result)
        results.append(result)
        baseline_path = directory / "capacity-summary.json"
        baseline_path.write_text(json.dumps(dict(environment=environment, results=results), indent=2) + "\n")
        print(json.dumps(dict(clients=clients, passed=result["capacity_pass"], flags=flags,
                              msg_rate=result.get("load", {}).get("steady_msg_per_second"))), flush=True)
        if not result["capacity_pass"]:
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
