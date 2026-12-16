"""Report hashes of the retained pilot and mission log without changing either file."""

import argparse
import hashlib
import json
from pathlib import Path


def inspect_save(path, payload_size):
    with path.open("rb") as file:
        data = file.read(payload_size + 21)
    if len(data) != payload_size + 20:
        raise ValueError(f"{path.name} does not have the expected payload and 20-byte trailer")
    payload, trailer = data[:payload_size], data[payload_size:]
    return {
        "filename": path.name,
        "bytes": len(data),
        "payload_bytes": payload_size,
        "nonzero_payload_bytes": sum(byte != 0 for byte in payload),
        "payload_sha256": hashlib.sha256(payload).hexdigest(),
        "trailer_sha256": hashlib.sha256(trailer).hexdigest(),
        "file_sha256": hashlib.sha256(data).hexdigest(),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("save_root", type=Path)
    parser.add_argument("--pilot-slot", type=int, required=True, choices=range(8))
    args = parser.parse_args()
    title_data = args.save_root / "TitleData" / "43430002"
    try:
        pilot = inspect_save(title_data / f"user{args.pilot_slot:02}.sav", 0xAE8)
        mission_log = inspect_save(title_data / "mslog00.sav", 0xB40)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(json.dumps({"pilot": pilot, "mission_log": mission_log}, indent=2))


if __name__ == "__main__":
    main()
