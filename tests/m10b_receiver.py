"""M10/M12 sync-improvement receiver QA in a throwaway Resolve Studio project.

  ResolvePython m10b_receiver.py <out> <reel.mov> <tone.wav> setup|verify|play <seconds>|restore
setup   create "SoundPlus M10b QA <stamp> 24" with the reel on V1/A1 and an editor marker
verify  markers.sync ownership, timeline.signature change detection, place at a linked frame
play    simulate Resolve playback by advancing the playhead in real time (for the app's chase mode)
restore reopen the project/timeline/page that was current before setup
"""
import hashlib
import json
import sys
import time
import wave
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "resources" / "resolve"))
import transfer as bridge  # noqa: E402
import DaVinciResolveScript  # noqa: E402

out, reel, tone, command = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4]
out.mkdir(parents=True, exist_ok=True)
state_path = out / "state.json"
state = json.loads(state_path.read_text()) if state_path.exists() else {"results": {}}
r = DaVinciResolveScript.scriptapp("Resolve")
pm = r.GetProjectManager()


def check(name, ok, detail=""):
    state["results"][name] = {"ok": bool(ok), "detail": str(detail)}
    print(("PASS " if ok else "FAIL ") + name + ("" if not detail else " | " + str(detail)))


def call(operation, **fields):
    response = {}
    try:
        bridge.dispatch(dict(fields, operation=operation), response)
    except Exception as error:
        response["error"] = str(error)
    return response


if command == "setup":
    current = pm.GetCurrentProject()
    state["original"] = {"project": current.GetName(), "page": r.GetCurrentPage(),
                         "timeline": current.GetCurrentTimeline().GetName() if current.GetCurrentTimeline() else ""}
    bridge.require(pm.SaveProject(), "Could not save the current project")
    state["project"] = "SoundPlus M10b QA " + time.strftime("%Y%m%d-%H%M%S") + " 24"
    project = pm.CreateProject(state["project"])
    bridge.require(project, "Could not create the QA project")
    project.SetSetting("timelineFrameRate", "24")
    project.SetSetting("timelinePlaybackFrameRate", "24")
    pool = project.GetMediaPool()
    clip = pool.ImportMedia([str(reel)])[0]
    timeline = pool.CreateTimelineFromClips("M10b sync", [clip])
    project.SetCurrentTimeline(timeline)
    r.OpenPage("fairlight")
    timeline.AddMarker(60, "Red", "Editor marker", "keep me", 1, "")
    print("created", state["project"])
elif command == "verify":
    project = pm.GetCurrentProject()
    timeline = project.GetCurrentTimeline()
    read = call("timeline.read")
    target = {"project": read["project"], "timeline": read["timeline"]}
    start = read["timing"]["startFrame"]
    # 1) SoundPlus-owned markers: add, move, remove; the editor marker is never touched.
    a = call("markers.sync", target=target, markers=[{"id": "a", "frame": 24, "name": "Hit A", "color": "Cyan"},
                                                     {"id": "b", "frame": 48, "name": "Hit B", "color": "Yellow"}])
    b = call("markers.sync", target=target, markers=[{"id": "a", "frame": 30, "name": "Hit A", "color": "Cyan"}])
    markers = timeline.GetMarkers() or {}
    owned = {f: m["customData"] for f, m in markers.items() if str(m.get("customData", "")).startswith("soundplus:")}
    check("markers.sync add", a.get("added") == 2, a)
    check("markers.sync move/remove", b.get("moved") == 1 and b.get("removed") == 1 and owned == {30: "soundplus:a"},
          f"{b} -> owned {owned}")
    check("editor marker untouched", markers.get(60, {}).get("name") == "Editor marker" and markers[60].get("note") == "keep me")
    # 2) Edit signature: stable for an unchanged edit, different once the edit changes.
    s1 = call("timeline.signature", markIn=start, markOut=start + 400)
    s2 = call("timeline.signature", markIn=start, markOut=start + 400)
    pool = project.GetMediaPool()
    extra = pool.ImportMedia([str(tone)])[0]
    pool.AppendToTimeline([{"mediaPoolItem": extra, "trackIndex": 2, "recordFrame": start + 100, "mediaType": 2}])
    s3 = call("timeline.signature", markIn=start, markOut=start + 400)
    check("signature stable", s1.get("ok") and s1["signature"] == s2["signature"], s1.get("items"))
    check("signature detects edit", s3.get("ok") and s3["signature"] != s1["signature"], f"{s1.get('items')} -> {s3.get('items')} items")
    # 3) Place at a linked frame regardless of where the editor's playhead is.
    call("playhead.set", target=target, frame=start + 5)
    with tone.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    with wave.open(str(tone)) as w:
        samples, channels, rate = w.getnframes(), w.getnchannels(), w.getframerate()
    layout = {"id": "stereo-v1", "roles": ["L", "R"]} if channels == 2 else {"id": "mono-v1", "roles": ["C"]}
    # Placement is exercised by the dedicated "place" command (needs a clear track).
elif command == "place":
    read = call("timeline.read")
    target = {"project": read["project"], "timeline": read["timeline"]}
    start = read["timing"]["startFrame"]
    call("playhead.set", target=target, frame=start + 5)
    with tone.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    with wave.open(str(tone)) as w:
        samples, channels, rate = w.getnframes(), w.getnchannels(), w.getframerate()
    layout = {"id": "stereo-v1", "roles": ["L", "R"]} if channels == 2 else {"id": "mono-v1", "roles": ["C"]}
    timeline = pm.GetCurrentProject().GetCurrentTimeline()
    timeline.AddTrack("audio", "stereo" if channels == 2 else "mono")
    clear = int(timeline.GetTrackCount("audio"))
    placed = call("place", target=target, path=str(tone), sha256=digest, samples=samples, rate=rate, layout=layout,
                  track=clear, atFrame=start + 200)
    check("place at linked frame", placed.get("ok") and placed.get("recordFrame") == start + 200,
          placed.get("error") or f"recordFrame {placed.get('recordFrame') - start} after start (playhead was at +5), track A{placed.get('track')}")
elif command == "play":
    # Advance Resolve's playhead like playback (24 fps) so the app's chase mode can lock to it.
    seconds = float(sys.argv[5])
    project = pm.GetCurrentProject()
    timeline = project.GetCurrentTimeline()
    read = call("timeline.read")
    target = {"project": read["project"], "timeline": read["timeline"]}
    start = read["timing"]["startFrame"] + 48
    call("playhead.set", target=target, frame=start)
    time.sleep(0.6)
    began = time.time()
    while time.time() - began < seconds:
        frame = start + int((time.time() - began) * 24)
        call("playhead.set", target=target, frame=frame)
        time.sleep(1 / 24)
    print("played to", frame)
elif command == "restore":
    project = pm.LoadProject(state["original"]["project"])
    if project:
        for i in range(1, project.GetTimelineCount() + 1):
            if project.GetTimelineByIndex(i).GetName() == state["original"]["timeline"]:
                project.SetCurrentTimeline(project.GetTimelineByIndex(i))
        r.OpenPage(state["original"]["page"])
    now = pm.GetCurrentProject()
    print("restored", now.GetName(), "/", now.GetCurrentTimeline().GetName(), "/", r.GetCurrentPage())
state_path.write_text(json.dumps(state, indent=1))
