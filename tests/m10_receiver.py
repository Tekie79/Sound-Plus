"""M10 receiver QA against a running Resolve Studio, in throwaway projects only.

Run with ResolvePython:
  m10_receiver.py setup   <out> <label>          create "SoundPlus M10 QA <stamp> <label>", markers, media
  m10_receiver.py verify  <out> <label> <tests>  bridge ops + SoundPlus FCPXML/OTIO import + replace
  m10_receiver.py persist <out> <label>          close/reopen the QA project and re-check everything
  m10_receiver.py restore <out>                  reopen the project/timeline/page that was current before
The original project is saved before the first switch and reopened at the end. Nothing else is modified.
"""
import hashlib
import json
import math
import struct
import subprocess
import sys
import time
import wave
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "resources" / "resolve"))
import transfer as bridge  # noqa: E402
import DaVinciResolveScript  # noqa: E402

RATES = {"23.976": ("23.976", False, 24000, 1001), "25": ("25", False, 25, 1),
         "29.97DF": ("29.97", True, 30000, 1001)}


def resolve():
    r = DaVinciResolveScript.scriptapp("Resolve")
    bridge.require(r, "Resolve is not reachable")
    return r, r.GetProjectManager()


def tone(path, seconds, freq, rate=48000):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(rate)
        frames = bytearray()
        for n in range(int(seconds * rate)):
            v = int(8000 * math.sin(2 * math.pi * freq * n / rate))
            frames += struct.pack("<hh", v, v)
        w.writeframes(bytes(frames))


def state_file(out):
    return Path(out) / "state.json"


def load_state(out):
    path = state_file(out)
    return json.loads(path.read_text()) if path.exists() else {}


def save_state(out, state):
    state_file(out).write_text(json.dumps(state, indent=1))


def record(out, label, key, value):
    state = load_state(out)
    state.setdefault("results", {}).setdefault(label, {})[key] = value
    save_state(out, state)


def check(out, label, name, ok, detail=""):
    record(out, label, name, {"ok": bool(ok), "detail": detail})
    print(("PASS " if ok else "FAIL ") + label + " | " + name + ("" if not detail else " | " + str(detail)))
    return ok


def setup(out, label):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    r, pm = resolve()
    state = load_state(out)
    if "original" not in state:
        current = pm.GetCurrentProject()
        timeline = current.GetCurrentTimeline()
        state["original"] = {"project": current.GetName(), "timeline": timeline.GetName() if timeline else "",
                             "page": r.GetCurrentPage()}
        bridge.require(pm.SaveProject(), "Could not save the current project before switching")
        state["stamp"] = time.strftime("%Y%m%d-%H%M%S")
        save_state(out, state)
    rate, drop, _, _ = RATES[label]
    name = f"SoundPlus M10 QA {state['stamp']} {label}"
    project = pm.CreateProject(name)
    bridge.require(project, "Could not create the QA project " + name)
    project.SetSetting("timelineFrameRate", rate)
    project.SetSetting("timelinePlaybackFrameRate", rate)
    if drop:
        project.SetSetting("timelineDropFrameTimecode", "1")
    pool = project.GetMediaPool()
    timeline = pool.CreateEmptyTimeline("M10 receiver")
    bridge.require(timeline and project.SetCurrentTimeline(timeline), "Could not create the QA timeline")
    r.OpenPage("edit")
    # Editor markers: no custom data, editor custom data, and SoundPlus-owned custom data.
    for frame, color, mname, note, custom in ((48, "Red", "Door", "slam", ""), (96, "Green", "Car", "", "editor:car"),
                                              (144, "Blue", "Ours", "", "soundplus:abc")):
        bridge.require(timeline.AddMarker(frame, color, mname, note, 1, custom), "AddMarker failed")
    media = out / label
    media.mkdir(exist_ok=True)
    tone(media / "door.wav", 1.0, 220)
    tone(media / "car.wav", 2.5, 330)
    tone(media / "door_v002.wav", 1.0, 440)
    state = load_state(out)
    state.setdefault("projects", {})[label] = name
    save_state(out, state)
    check(out, label, "setup", project.GetSetting("timelineFrameRate") in (rate, float(rate)) or
          str(project.GetSetting("timelineFrameRate")).startswith(rate),
          f"{name}: rate {project.GetSetting('timelineFrameRate')}, DF {project.GetSetting('timelineDropFrameTimecode')}")


def call(operation, **fields):
    response = {}
    bridge.dispatch(dict(fields, operation=operation), response)
    return response


def verify(out, label, tests):
    out = Path(out)
    _, _, num, den = RATES[label]
    drop = RATES[label][1]
    media = out / label
    read = call("timeline.read")
    (media / "read.json").write_text(json.dumps(read))
    check(out, label, "timeline.read", read["ok"] and len(read["markers"]) == 3 and
          (read["timing"]["rateNum"], read["timing"]["rateDen"]) == (num, den) and read["timing"]["dropFrame"] == drop,
          f"{read['timing']['rateNum']}/{read['timing']['rateDen']} DF={read['timing']['dropFrame']} "
          f"start {read['timing']['startTimecode']} markers {len(read['markers'])}")
    merged = json.loads(subprocess.run([tests, "--m10-merge", str(media / "read.json")], capture_output=True,
                                       text=True, check=True).stdout)
    check(out, label, "markers→spots", merged["first"].startswith("3 added") and merged["second"] == "3 unchanged" and
          all(s["backToFrame"] == s["resolveFrame"] for s in merged["spots"]),
          f"{merged['first']} / then {merged['second']}")
    target = {"project": read["project"], "timeline": read["timeline"]}
    start = read["timing"]["startFrame"]
    for offset in (100, 1800, 17982):  # 17982 frames = 00:10:00;00 at 29.97 DF (a ten-minute boundary)
        moved = call("playhead.set", target=target, frame=start + offset)
        got = call("playhead.get")
        check(out, label, f"playhead.set +{offset}", moved["ok"] and got["frame"] == start + offset,
              f"{moved.get('timecode') or moved.get('error')}")
    files = media / "files"
    subprocess.run([tests, "--m10-receiver-files", str(files), str(num), str(den), "1" if drop else "0",
                    str(start), str(media / "door.wav"), str(media / "car.wav")], check=True, capture_output=True)
    r, pm = resolve()
    project = pm.GetCurrentProject()
    for kind in ("fcpxml", "otio"):
        path = files / f"m10.{kind}"
        name = f"M10 {kind.upper()} import"
        result = call("timeline.import", target=target, path=str(path), timelineName=name, clips=2,
                      sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        detail = result.get("error", "")
        positions = []
        if result.get("ok"):
            imported = next(project.GetTimelineByIndex(i) for i in range(1, project.GetTimelineCount() + 1)
                            if project.GetTimelineByIndex(i).GetName() == name)
            for index in (1, 2):
                for item in imported.GetItemListInTrack("audio", index) or []:
                    info = item.GetMediaPoolItem().GetClipProperty()
                    positions.append((index, item.GetStart() - imported.GetStartFrame(),
                                      item.GetEnd() - item.GetStart(), info.get("Online Status", "")))
            detail = f"items (track, offset, length, status) {positions}; markers {len(imported.GetMarkers() or {})}"
        # Resolve 21.1.2 collapses FCPXML connected audio onto A1 (known limitation): check offsets there.
        expected = {(1, 24), (2, 72)} if kind == "otio" else {24, 72}
        got = {(p[0], p[1]) for p in positions} if kind == "otio" else {p[1] for p in positions}
        check(out, label, f"import {kind}", result.get("ok") and got == expected and
              all(p[3] == "Online" for p in positions), detail)
        project.SetCurrentTimeline(project.GetTimelineByIndex(1))
    # Versioned replace. (1) Shared media must be refused: both imported timelines use door.wav.
    imported = next((project.GetTimelineByIndex(i) for i in range(1, project.GetTimelineCount() + 1)
                     if project.GetTimelineByIndex(i).GetName() == "M10 FCPXML import"), None)
    new = media / "door_v002.wav"
    digest = hashlib.sha256(new.read_bytes()).hexdigest()
    if imported:
        project.SetCurrentTimeline(imported)
        item = (imported.GetItemListInTrack("audio", 1) or [None])[0]
        fresh = call("timeline.read")
        refused = {}
        try:
            bridge.dispatch({"operation": "replace", "target": {"project": fresh["project"], "timeline": fresh["timeline"]},
                             "item": item.GetUniqueId(), "path": str(new), "sha256": digest}, refused)
        except Exception as error:
            refused["error"] = str(error)
        check(out, label, "replace refuses shared media", not refused.get("ok") and "used" in refused.get("error", ""),
              refused.get("error", "")[:90])
    place_and_replace(out, label, project, media, new, digest)
    bridge.require(pm.SaveProject(), "Could not save the QA project")


def place_and_replace(out, label, project, media, new, digest):
    """A SoundPlus-style placement (unique media on the receiver timeline), then a versioned replace."""
    receiver = next(project.GetTimelineByIndex(i) for i in range(1, project.GetTimelineCount() + 1)
                    if project.GetTimelineByIndex(i).GetName() == "M10 receiver")
    project.SetCurrentTimeline(receiver)
    pool = project.GetMediaPool()
    placed = (receiver.GetItemListInTrack("audio", 1) or [None])[0]
    if placed is None:
        placed_file = media / "door_place.wav"
        placed_file.write_bytes((media / "door.wav").read_bytes())
        existing = [c for c in pool.GetRootFolder().GetClipList() if c.GetName() == placed_file.name]
        clip = existing[0] if existing else pool.ImportMedia([str(placed_file)])[0]
        # Audio-only pool items report no "Frames"; omit start/end to place the whole clip.
        placed = (pool.AppendToTimeline([{"mediaPoolItem": clip, "trackIndex": 1,
                                          "recordFrame": receiver.GetStartFrame() + 24, "mediaType": 2}]) or [None])[0]
    if not check(out, label, "place unique media", placed is not None and placed.GetStart() - receiver.GetStartFrame() == 24):
        return
    fresh = call("timeline.read")
    result = {}
    try:
        bridge.dispatch({"operation": "replace", "target": {"project": fresh["project"], "timeline": fresh["timeline"]},
                         "item": placed.GetUniqueId(), "path": str(new), "sha256": digest}, result)
    except Exception as error:
        result["error"] = str(error)
    check(out, label, "replace", result.get("ok"), result.get("error") or
          f"{Path(result['previousPath']).name} → {Path(result['path']).name}, "
          f"start +{result['start'] - receiver.GetStartFrame()} track {result['track']}")


def replace_phase(out, label):
    r, pm = resolve()
    state = load_state(out)
    project = pm.LoadProject(state["projects"][label]) or pm.GetCurrentProject()
    bridge.require(project and project.GetName() == state["projects"][label], "Could not open the QA project")
    r.OpenPage("edit")
    media = Path(out) / label
    new = media / "door_v002.wav"
    place_and_replace(out, label, project, media, new, hashlib.sha256(new.read_bytes()).hexdigest())
    bridge.require(pm.SaveProject(), "Could not save the QA project")


def persist(out, label):
    r, pm = resolve()
    state = load_state(out)
    name = state["projects"][label]
    original = state["original"]["project"]
    bridge.require(pm.SaveProject(), "Could not save the QA project")
    bridge.require(pm.LoadProject(original), "Could not switch away to close the QA project")
    project = pm.LoadProject(name)
    bridge.require(project, "Could not reopen the QA project")
    timelines = {project.GetTimelineByIndex(i).GetName(): project.GetTimelineByIndex(i)
                 for i in range(1, project.GetTimelineCount() + 1)}
    receiver = timelines.get("M10 receiver")
    check(out, label, "reopen markers", receiver and len(receiver.GetMarkers() or {}) == 3,
          f"{len(receiver.GetMarkers() or {}) if receiver else 'missing'} markers")
    placed = [Path(it.GetMediaPoolItem().GetClipProperty().get("File Path", "")).name
              for it in (receiver.GetItemListInTrack("audio", 1) or [])] if receiver else []
    check(out, label, "reopen replaced version", placed == ["door_v002.wav"], placed)
    for kind in ("FCPXML", "OTIO"):
        t = timelines.get(f"M10 {kind} import")
        items = [] if not t else [(i, it.GetStart() - t.GetStartFrame(), it.GetMediaPoolItem().GetClipProperty())
                                  for i in (1, 2) for it in (t.GetItemListInTrack("audio", i) or [])]
        want = {(1, 24), (2, 72)} if kind == "OTIO" else {(1, 24), (1, 72)}
        check(out, label, f"reopen {kind.lower()}", t and {(i, s) for i, s, _ in items} == want and
              all(p.get("Online Status") == "Online" for _, _, p in items),
              [(i, s, Path(p.get("File Path", "")).name) for i, s, p in items])
        check(out, label, f"reopen {kind.lower()} untouched by replace",
              t and sorted(Path(p.get("File Path", "")).name for _, _, p in items) == ["car.wav", "door.wav"])


def restore(out):
    r, pm = resolve()
    original = load_state(out)["original"]
    project = pm.LoadProject(original["project"])
    bridge.require(project, "Could not reopen the original project")
    for i in range(1, project.GetTimelineCount() + 1):
        if project.GetTimelineByIndex(i).GetName() == original["timeline"]:
            project.SetCurrentTimeline(project.GetTimelineByIndex(i))
    if original.get("page"):
        r.OpenPage(original["page"])
    now = pm.GetCurrentProject()
    print("restored", now.GetName(), "/", now.GetCurrentTimeline().GetName(), "/", r.GetCurrentPage())


if __name__ == "__main__":
    command, out = sys.argv[1], sys.argv[2]
    if command == "setup":
        setup(out, sys.argv[3])
    elif command == "verify":
        verify(out, sys.argv[3], sys.argv[4])
    elif command == "replace":
        replace_phase(out, sys.argv[3])
    elif command == "persist":
        persist(out, sys.argv[3])
    elif command == "restore":
        restore(out)
