"""Measure warm live tile inspection round trips with telemetry enabled and disabled."""
import argparse
import json
import os
from pathlib import Path
import socket
import statistics
import struct
import subprocess
import tempfile
import time


def request(endpoint, document):
    payload = json.dumps(document).encode()
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.settimeout(5)
        connection.connect(str(endpoint))
        connection.sendall(struct.pack("!II", len(payload), 0) + payload)
        with connection.makefile("rb") as stream:
            size, attachment = struct.unpack("!II", stream.read(8))
            assert not attachment
            result = json.loads(stream.read(size))
            assert result["ok"], result
            return result


def sample(forge, cache, enabled, count):
    with tempfile.TemporaryDirectory(prefix="forge-timing-") as name:
        directory = Path(name)
        endpoint = directory / "live.sock"
        state = directory / "state"
        env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(endpoint), "ELDORIA_FORGE_DIAGNOSTICS": str(int(enabled))}
        service = subprocess.Popen([forge, "live", "serve", str(cache), str(state), "world-builder"],
                                   env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            assert service.stdout.readline().startswith("Forge listening")
            session = request(endpoint, {"op": "join", "agent": "world-builder"})["session"]
            request(endpoint, {"op": "open", "draft": "camp", "target": {"type": "world", "regions": [12850]},
                               "id": "open-camp", "session": session})
            tile = {"op": "inspect", "draft": "camp", "query": "tile", "session": session,
                    "arguments": {"x": 3237, "y": 3232, "plane": 0}}
            for _ in range(32):
                request(endpoint, tile)
            samples = []
            for _ in range(count):
                start = time.perf_counter_ns()
                request(endpoint, tile)
                samples.append((time.perf_counter_ns() - start) / 1000)
        finally:
            service.terminate()
            _, error = service.communicate(timeout=10)
            assert service.returncode == 0, error
        if enabled:
            rows = [json.loads(line) for path in (state / "diagnostics").glob("events-*.jsonl")
                    for line in path.read_text().splitlines()]
            assert sum(row["kind"] == "operation" and row["command"] == "tile" for row in rows) == count + 32
        else:
            assert not (state / "diagnostics").exists()
        return samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    parser.add_argument("cache", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--requests", type=int, default=240)
    args = parser.parse_args()
    measurements = {"disabled": [], "enabled": []}
    for index in range(args.rounds):
        for enabled in (bool(index % 2), not bool(index % 2)):
            values = sample(args.forge.resolve(), args.cache.resolve(), enabled, args.requests)
            measurements["enabled" if enabled else "disabled"].extend(values)

    def describe(samples):
        return {"samples": len(samples), "median_us": round(statistics.median(samples), 2),
                "p95_us": round(statistics.quantiles(samples, n=100)[94], 2)}

    result = {name: describe(samples) for name, samples in measurements.items()}
    result["median_delta_us"] = round(result["enabled"]["median_us"] - result["disabled"]["median_us"], 2)
    result["p95_delta_us"] = round(result["enabled"]["p95_us"] - result["disabled"]["p95_us"], 2)
    print(json.dumps(result, indent=2))
    # Guard against a coarse interactive regression while reporting the actual
    # distribution for host-specific evaluation.
    assert result["median_delta_us"] < 1000 and result["p95_delta_us"] < 5000, result


if __name__ == "__main__":
    main()
