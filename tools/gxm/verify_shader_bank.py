"""Reject stale offline GXM bring-up binaries before embedding them."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

SHADERS = {"diagnostic.vert", "diagnostic.frag", "present.vert", "present.frag", "texture.vert", "texture.frag", "texture_linear.frag", "combiner.vert", "combiner.frag", "diagnostic_point.vert", "texture_point.vert", "combiner_point.vert", "fixed_function.vert"}
ARGUMENTS = ["-O1", "-nofastmath", "-bestprecision", "-nofastint", "-Werror"]


def arguments_for(shader):
    # The full fragment's O2 profile is measured on device. Other programs keep
    # their existing qualified profile; every precision guard remains mandatory.
    return ["-O2", *ARGUMENTS[1:]] if shader == "combiner.frag" else ARGUMENTS


def digest(value):
    return isinstance(value, str) and re.fullmatch(r"[0-9a-fA-F]{64}", value) is not None


def verify_bank(directory: Path, sources: Path):
    try:
        identity = json.loads((directory / "identity.json").read_text(encoding="utf-8"))
        if not isinstance(identity, dict) or type(identity.get("schema")) is not int or identity["schema"] != 1:
            raise ValueError("unsupported GXM shader identity schema")
        version = identity.get("compiler_version")
        if not isinstance(version, str) or not version.strip() or not digest(identity.get("compiler_sha256")):
            raise ValueError("missing GXM compiler identity")
        sampling = identity.get('sampling_sha256')
        if not digest(sampling) or hashlib.sha256((sources/'sampling.cginc').read_bytes()).hexdigest() != sampling.lower():
            raise ValueError('shared sampling digest differs; rerun scripts/gxm_shaders.ps1')
        records = identity.get("shaders")
        if not isinstance(records, list) or len(records) != len(SHADERS):
            raise ValueError("incomplete GXM shader bank")
        seen = set()
        for record in records:
            if not isinstance(record, dict):
                raise ValueError("invalid GXM shader record")
            name = record.get("shader")
            if not isinstance(name, str) or name not in SHADERS or name in seen:
                raise ValueError("unknown or duplicate GXM shader")
            seen.add(name)
            stage = name.rsplit(".", 1)[1]
            profile = "sce_vp_psp2" if stage == "vert" else "sce_fp_psp2"
            if record.get("stage") != stage or record.get("profile") != profile or record.get("arguments") != arguments_for(name):
                raise ValueError("GXM compiler profile differs from the qualified strict profile")
            files = ((sources / (name + ".cg"), "source_sha256", "source"),
                     (directory / (name + ".gxp"), "gxp_sha256", "GXP"),
                     (directory / (name + ".sdb"), "sdb_sha256", "SDB"))
            for path, field, label in files:
                expected = record.get(field)
                if not digest(expected) or hashlib.sha256(path.read_bytes()).hexdigest() != expected.lower():
                    raise ValueError(f"{name}: {label} digest differs; rerun scripts/gxm_shaders.ps1")
    except (OSError, json.JSONDecodeError) as error:
        raise ValueError(f"invalid GXM shader bank: {error}") from error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("sources", type=Path)
    args = parser.parse_args()
    try:
        verify_bank(args.directory, args.sources)
    except ValueError as error:
        print(error, file=sys.stderr)
        return 2
    print(f"GXM shader bank: {len(SHADERS)} strict, current GXP/SDB pairs verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
