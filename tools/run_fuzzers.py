"""Exercise the project's in-process parsers on a build-local seed corpus."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import subprocess
import sys
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--seconds", type=int, default=15, help="budget per family")
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    if args.seconds < 1 or args.jobs < 1:
        parser.error("seconds and jobs must be positive")
    build = args.build.resolve()
    binaries = build / "tests" / "fuzz"
    corpus = build / "corpus"
    subprocess.run([binaries / "fuzz_seeds", corpus], check=True)
    families = sorted(path.name for path in corpus.iterdir() if path.is_dir())
    if not families:
        raise RuntimeError("no parser seeds")
    env = {**os.environ, "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1",
           "ASAN_OPTIONS": "halt_on_error=1:quarantine_size_mb=32"}

    def exercise(name):
        seeds = corpus / name
        if not any(seeds.iterdir()):
            raise RuntimeError(f"missing seeds for {name}")
        artifacts = build / "artifacts" / name
        artifacts.mkdir(parents=True, exist_ok=True)
        log = build / f"fuzz-{name}.log"
        command = [binaries / f"fps_fuzz_{name}", seeds, f"-max_total_time={args.seconds}",
                   "-max_len=131072", "-timeout=10", "-rss_limit_mb=1536",
                   "-print_final_stats=1", f"-artifact_prefix={artifacts}{os.sep}"]
        start = time.monotonic()
        with log.open("wb") as f:
            result = subprocess.run(command, stdout=f, stderr=subprocess.STDOUT, env=env,
                                    timeout=args.seconds + 90, cwd=build)
        elapsed = time.monotonic() - start
        tail = log.read_text(errors="replace")[-6000:]
        if result.returncode:
            print(f"{name} failed after {elapsed:.1f}s\n{tail}", flush=True)
            return False
        summary = next((line for line in reversed(tail.splitlines()) if "Done " in line), "")
        print(f"{name} passed in {elapsed:.1f}s. {summary}", flush=True)
        return True

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(exercise, families))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
