"""Build the pinned M13 descriptor prototypes (sources, actions) with the local SoundPlusAI helper.

  python3 scripts/build_descriptor_prototypes.py --helper <SoundPlusAI> --model <model pack> --output resources/descriptors-v1.json
Uses the same CLAP text encoder and embedding space as search, so captions are comparable with the
cached audio embeddings. Vectors are L2-normalised sums of two prompt embeddings.
"""
import argparse
import base64
import json
import math
from pathlib import Path
import socket
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ["metal", "wood", "glass", "plastic", "ceramic", "stone", "water", "liquid", "fabric", "paper",
           "leather", "rubber", "gravel", "dirt", "snow", "electricity", "an engine", "a car", "a motorcycle",
           "an aircraft", "a train", "machinery", "a door", "a gun", "footsteps", "a human voice", "a crowd",
           "an animal", "a dog", "a bird", "insects", "wind", "rain", "thunder", "fire", "an explosion",
           "a bell", "a synthesizer", "a computer interface", "a telephone", "an alarm", "a keyboard typing"]
ACTIONS = ["an impact", "a hit", "a slam", "a crash", "a scrape", "a rattle", "a whoosh", "a swish", "a creak",
           "a squeak", "a splash", "a drip", "a pour", "a click", "a buzz", "a hum", "a rumble", "a roar",
           "a crackle", "a rustle", "a tear", "a beep", "a ring", "a hiss", "a pop", "a thud", "a clatter",
           "a scream", "a laugh", "an engine idle", "a pass-by", "a sweep", "a drone", "an ambience"]


def packed(v):
    length = math.sqrt(sum(x * x for x in v))
    if len(v) != 512 or not math.isfinite(length) or length < 1e-6:
        raise ValueError("Invalid CLAP prototype")
    return base64.b64encode(struct.pack("<512f", *(x / length for x in v))).decode()


def label(term):
    for article in ("a ", "an "):
        if term.startswith(article):
            return term[len(article):]
    return term


def build(helper, model):
    manifest = json.loads((ROOT / "resources/clap-model.json").read_text())
    host, child = socket.socketpair()
    host.settimeout(45)
    with child, host, subprocess.Popen([helper], stdin=child) as process, host.makefile("rb") as replies:
        child.close()

        def call(command, **fields):
            host.sendall((json.dumps(dict(version=11, command=command, **fields)) + "\n").encode())
            answer = json.loads(replies.readline(65536))
            if answer.get("error") or answer.get("model") != manifest["id"] or answer.get("preprocessing") != manifest["preprocessing"]:
                raise ValueError(answer.get("error", "Embedding space mismatch"))
            return answer["embedding"]
        try:
            host.sendall((json.dumps(dict(version=11, command="load", modelDirectory=str(model.resolve()))) + "\n").encode())
            json.loads(replies.readline(65536))
            groups = {}
            for group, terms, prompts in (("source", SOURCES, ("The sound of {}.", "A sound made by {}.")),
                                          ("action", ACTIONS, ("The sound of {}.", "A recording of {}."))):
                rows = []
                for term in terms:
                    vectors = [call("text", text=p.format(term)) for p in prompts]
                    rows.append(dict(term=label(term), prompts=[p.format(term) for p in prompts],
                                     vector=packed([a + b for a, b in zip(*vectors)])))
                groups[group] = rows
            return dict(version=1, model=manifest["id"], preprocessing=manifest["preprocessing"], groups=groups)
        finally:
            host.shutdown(socket.SHUT_WR)
            process.wait(timeout=10)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ("helper", "model", "output"):
        p.add_argument("--" + arg, type=Path, required=True)
    args = p.parse_args()
    args.output.write_text(json.dumps(build(args.helper.resolve(), args.model), indent=1) + "\n")
