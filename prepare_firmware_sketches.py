"""Copy the exact patched firmware into independent Arduino sketch directories."""

import argparse
from pathlib import Path
import re
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]
FIRMWARE_BASE = "135a62f8cde72412288e4b7e75b24f3b69287c01"
SKETCHES = {
    "ESP32_Code": "docs/security/patches/firmware-esp32-135a62f.patch",
    "ESP32_S3_Code": "docs/security/patches/firmware-esp32-s3-135a62f.patch",
}
CORE = ("core/interfaces/signal.h", "core/cluster_security/validation_result.h") + tuple(
    f"core/cluster_security/{module}.{extension}"
    for module in ("ble_payload_validation", "uart_record_validation", "communication_freshness", "firmware_bridge")
    for extension in ("h", "cpp")
)


def git(tree, *arguments):
    return subprocess.check_output(["git", "-C", str(tree), *arguments])


def prepare(tree, output):
    if git(tree, "rev-parse", "HEAD").decode().strip() != FIRMWARE_BASE:
        raise SystemExit("Unexpected firmware base")
    if output.exists():
        raise SystemExit("The sketch output directory must be new")
    for sketch, patch in SKETCHES.items():
        source = f"{sketch}.ino"
        path = ROOT / patch
        patch_data = path.read_bytes()
        if not patch_data.startswith(f"Base-commit: {FIRMWARE_BASE}\n".encode()):
            raise SystemExit("Unexpected firmware patch base")
        patched = git(tree, "apply", "--numstat", str(path)).decode().strip().split("\t")
        if patched[-1] != source or len(patched) != 3:
            raise SystemExit("Unexpected paths in firmware patch")
        git(tree, "apply", "--cached", "--check", str(path))
        git(tree, "apply", "--reverse", "--check", str(path))
        # Reject extra changes, including edits elsewhere in the same sketch.
        index = re.search(rb"^index [0-9a-f]+\.\.([0-9a-f]+) ", patch_data, re.MULTILINE)
        candidates = (git(tree, "hash-object", f"--path={source}", source),
                      git(tree, "hash-object", "--no-filters", source))
        if index is None or not any(digest.startswith(index[1]) for digest in candidates):
            raise SystemExit(f"{source} differs from its prepared patch")
    for sketch in SKETCHES:
        target = output / sketch
        target.mkdir(parents=True)
        shutil.copyfile(tree / f"{sketch}.ino", target / f"{sketch}.ino")
        for source in CORE:
            destination = target / "src" / source
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / source, destination)
        print(f"{sketch}: one primary sketch and {len(CORE)} portable files")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware_tree", type=Path, help="Pinned, isolated checkout with both patches applied")
    parser.add_argument("output", type=Path, help="New directory for the two Arduino sketches")
    args = parser.parse_args()
    prepare(args.firmware_tree, args.output)
