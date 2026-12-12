#!/usr/bin/env python3
"""Measure compile-time sizes of MQTT broker and HTTP server classes for ESP32-S3.

This is deliberately an object-only compile. It reuses flags from a fresh
Arduino CLI compile_commands database and writes every generated file under
this profiles directory. It never invokes Arduino CLI or edits its cache.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path


HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
MATRIX_CANDIDATES = [
    ROOT / "matrix" / "s3" / "compile_commands.json",
    ROOT / "matrix" / "s3blocks" / "compile_commands.json",
]
PROBE_CPP = HERE / "mqtt_size_probe.cpp"
SYMBOLS = ("flprog_size_probe_mqtt_broker", "flprog_size_probe_http_server")
DEFINE_RETAINED = "FLPROG_MQTT_BROKER_RETAINED_CAPACITY"
DEFINE_INFLIGHT = "FLPROG_MQTT_BROKER_INFLIGHT"

PROBE_SOURCE = r'''#include <stdint.h>
#include <flprogNetwork.h>
#include <service/flprogNetworkMqttBroker.h>

extern "C" {
__attribute__((used)) uint8_t flprog_size_probe_mqtt_broker[sizeof(FLProgNetworkMqttBroker)] = {};
__attribute__((used)) uint8_t flprog_size_probe_http_server[sizeof(FLProgNetworkHttpServer)] = {};
}
'''


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--compile-db",
        default="auto",
        help="fresh S3 compile_commands.json or 'auto' to use the newest matrix/s3 or matrix/s3blocks database",
    )
    return parser.parse_args()


def choose_database(spec: str) -> Path:
    if spec != "auto":
        db = Path(spec).expanduser().resolve()
        if not db.is_file():
            raise RuntimeError(f"compile database not found: {db}")
        return db
    available = [p for p in MATRIX_CANDIDATES if p.is_file()]
    if not available:
        locations = " or ".join(str(p) for p in MATRIX_CANDIDATES)
        raise RuntimeError(f"fresh ESP32-S3 compile_commands.json is not available yet. Expected {locations}")
    return max(available, key=lambda p: p.stat().st_mtime_ns)


def command_arguments(entry: dict) -> list[str]:
    if isinstance(entry.get("arguments"), list):
        return [str(x) for x in entry["arguments"]]
    command = entry.get("command")
    if not isinstance(command, str):
        raise RuntimeError("compile database entry has neither arguments nor command")
    parts = shlex.split(command, posix=False)
    return [part[1:-1] if len(part) >= 2 and part[0] == part[-1] and part[0] in ('"', "'") else part for part in parts]


def is_s3_entry(entry: dict, args: list[str]) -> bool:
    compiler = str(args[0]) if args else ""
    file_name = str(entry.get("file", ""))
    return (
        "xtensa-esp32s3-elf-g++" in compiler.lower()
        and file_name.lower().endswith(".ino.cpp")
        and any("-DARDUINO_ARCH_ESP32" in arg for arg in args)
        and any("ARDUINO_ESP32S3" in arg or "esp32s3" in arg.lower() for arg in args)
    )


def choose_entry(db: Path, entries: list[dict]) -> tuple[dict, list[str]]:
    candidates = []
    for entry in entries:
        try:
            args = command_arguments(entry)
        except RuntimeError:
            continue
        if is_s3_entry(entry, args):
            candidates.append((entry, args))
    if not candidates:
        raise RuntimeError(f"no ESP32-S3 sketch C++ compile command found in {db}")
    # Prefer a generated UBI / blocks sketch when the database contains both.
    candidates.sort(key=lambda pair: ("blocks" in str(pair[0].get("file", "")).lower(), str(pair[0].get("file", ""))))
    return candidates[-1]


def strip_outputs_and_profile_defines(args: list[str]) -> list[str]:
    out: list[str] = []
    skip_next = False
    output_flags = {"-o", "-MF", "-MT", "-MQ", "-MJ"}
    define_prefixes = (f"-D{DEFINE_RETAINED}=", f"-D{DEFINE_INFLIGHT}=")
    undefines = {f"-U{DEFINE_RETAINED}", f"-U{DEFINE_INFLIGHT}"}
    for arg in args:
        if skip_next:
            skip_next = False
            continue
        if arg in output_flags:
            skip_next = True
            continue
        if any(arg.startswith(prefix) for prefix in define_prefixes) or arg in undefines:
            continue
        if arg.startswith(("-o", "-MF", "-MT", "-MQ", "-MJ")) and len(arg) > 2:
            continue
        out.append(arg)
    return out


def replace_sketch_input(args: list[str], source: Path, entry_file: str) -> list[str]:
    source_normal = os.path.normcase(os.path.abspath(entry_file))
    replaced = False
    out: list[str] = []
    for arg in args:
        if arg.startswith("-") or arg.startswith("@"):
            out.append(arg)
            continue
        if arg.lower().endswith(".ino.cpp") or os.path.normcase(os.path.abspath(arg)) == source_normal:
            if not replaced:
                out.append(str(source))
                replaced = True
            continue
        out.append(arg)
    if not replaced:
        raise RuntimeError(f"could not locate generated .ino.cpp input in compile command for {entry_file}")
    return out


def make_variant_command(base: list[str], entry: dict, variant: str, obj: Path, dep: Path) -> list[str]:
    args = strip_outputs_and_profile_defines(base)
    args = replace_sketch_input(args, PROBE_CPP, str(entry["file"]))
    args.extend([f"-U{DEFINE_RETAINED}", f"-U{DEFINE_INFLIGHT}"])
    if variant == "retained4_inflight2":
        args.extend([f"-D{DEFINE_RETAINED}=4", f"-D{DEFINE_INFLIGHT}=2"])
    elif variant == "retained4_inflight1":
        args.extend([f"-D{DEFINE_RETAINED}=4", f"-D{DEFINE_INFLIGHT}=1"])
    args.extend(["-o", str(obj), "-MMD", "-MF", str(dep), "-MT", str(obj)])
    return args


def find_nm(compiler: str) -> Path:
    compiler_path = Path(compiler)
    name = compiler_path.name
    match = re.match(r"(.+-)g\+\+(\.exe)?$", name, re.IGNORECASE)
    if not match:
        raise RuntimeError(f"cannot derive S3 nm executable from compiler path {compiler}")
    suffix = match.group(2) or ".exe"
    return resolve_program(compiler_path.with_name(match.group(1) + "nm" + suffix))


def resolve_program(program: Path) -> Path:
    """Resolve command-database paths that omit Windows' executable suffix."""
    if program.is_file():
        return program.resolve()
    if os.name == "nt" and not program.suffix:
        candidate = program.with_name(program.name + ".exe")
        if candidate.is_file():
            return candidate.resolve()
    raise RuntimeError(f"tool executable not found: {program} (also checked .exe on Windows)")


def read_symbol_sizes(nm: Path, obj: Path) -> dict[str, int]:
    result = subprocess.run([str(nm), "-S", "--size-sort", str(obj)], capture_output=True, text=True, check=True)
    sizes: dict[str, int] = {}
    for line in result.stdout.splitlines():
        fields = line.split()
        if len(fields) >= 4 and fields[-1] in SYMBOLS:
            sizes[fields[-1]] = int(fields[1], 16)
    missing = [name for name in SYMBOLS if name not in sizes]
    if missing:
        raise RuntimeError(f"nm did not report expected size symbols {missing}. Output was\n{result.stdout}")
    return sizes


def main() -> int:
    ns = parse_args()
    try:
        db = choose_database(ns.compile_db)
        entries = json.loads(db.read_text(encoding="utf-8-sig"))
        entry, base = choose_entry(db, entries)
        if not base:
            raise RuntimeError("selected compile command has no compiler argument")
        compiler = str(resolve_program(Path(base[0])))
        nm = find_nm(compiler)
        workdir = Path(entry.get("directory", db.parent)).resolve()
        if not workdir.is_dir():
            raise RuntimeError(f"compile command working directory is unavailable: {workdir}")

        PROBE_CPP.write_text(PROBE_SOURCE, encoding="utf-8")
        print(f"compile database {db}")
        print(f"source command {entry['file']}")
        print(f"compiler {compiler}")
        print(f"nm {nm}")
        print("profile,size_broker_bytes,size_http_bytes")
        profiles = ("default", "retained4_inflight2", "retained4_inflight1")
        for variant in profiles:
            obj = HERE / f"mqtt_class_size_{variant}.o"
            dep = HERE / f"mqtt_class_size_{variant}.d"
            command = make_variant_command([compiler, *base[1:]], entry, variant, obj, dep)
            print(f"compile {variant}")
            subprocess.run(command, cwd=workdir, check=True)
            sizes = read_symbol_sizes(nm, obj)
            broker = sizes[SYMBOLS[0]]
            http = sizes[SYMBOLS[1]]
            print(f"{variant},{broker},{http}")
        print("measurement scope static sizeof class objects only, not linked ELF size or total device RAM")
        return 0
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.CalledProcessError) as exc:
        print(f"ERROR {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
