"""Stage or check an Orbit Rooms module for the Schwung track and bus loaders."""

import argparse
import json
import shutil
from pathlib import Path


def validate(directory: Path) -> None:
    manifest = json.loads((directory / "module.json").read_text(encoding="utf-8"))
    expected = f"{manifest['id']}.so"
    if manifest["component_type"] != "audio_fx" or manifest["dsp"] != expected:
        raise ValueError(f"The track loader needs {expected} and an audio_fx manifest")
    payload = (directory / expected).read_bytes()
    if not payload.startswith(b"\x7fELF"):
        raise ValueError(f"{expected} is not an ELF module")
    if (directory / "dsp.so").read_bytes() != payload:
        raise ValueError("The compatibility path for saved master inserts differs from the track module")
    json.loads((directory / "help.json").read_text(encoding="utf-8"))


def stage(library: Path, directory: Path) -> None:
    here = Path(__file__).parent
    manifest = json.loads((here / "module.json").read_text(encoding="utf-8"))
    if directory.name != manifest["id"]:
        raise ValueError(f"Name the module directory {manifest['id']}")
    directory.mkdir()
    for filename in ("module.json", "help.json"):
        shutil.copyfile(here / filename, directory / filename)
    for filename in (manifest["dsp"], "dsp.so"):
        shutil.copyfile(library, directory / filename)
        (directory / filename).chmod(0o755)
    validate(directory)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if args.check and len(args.paths) == 1:
        validate(args.paths[0])
    elif not args.check and len(args.paths) == 2:
        stage(*args.paths)
    else:
        parser.error("Pass the built library and module directory, or --check and the module directory")
