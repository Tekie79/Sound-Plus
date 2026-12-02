"""Live Resolve Studio QA for review fixes SP-04/SP-05 (UT-REV-02/03), in throwaway projects only.

  ResolvePython rev_receiver.py <out> <reel.mov> <command> [args]
setup             save the current state; create "SoundPlus REV QA <stamp> 24" (reel on V1/A1, timeline
                  "REV sync", editor marker at +60) on the Edit page
state             print project, timeline, playhead and markers (with custom data)
track on|off      enable/disable V1
twin              create a second QA project with an identically named timeline and open it
back              reopen the first QA project and its timeline
marker F name     add an editor marker at timeline-relative frame F
playhead F        move the playhead to timeline-relative frame F
bridge            markers.sync against live Resolve: occupied destination, note/colour change, read-back
restore           reopen the state captured by setup and delete the QA projects created here
"""
import json
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "resources" / "resolve"))
import transfer as bridge  # noqa: E402
import DaVinciResolveScript  # noqa: E402

out, reel, command, args = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4:]
out.mkdir(parents=True, exist_ok=True)
state_path = out / "state.json"
state = json.loads(state_path.read_text()) if state_path.exists() else {"results": {}, "projects": []}
r = DaVinciResolveScript.scriptapp("Resolve")
pm = r.GetProjectManager()


def save():
    state_path.write_text(json.dumps(state, indent=2))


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


def make_project(name):
    project = pm.CreateProject(name)
    bridge.require(project, "Could not create " + name)
    project.SetSetting("timelineFrameRate", "24")
    project.SetSetting("timelinePlaybackFrameRate", "24")
    pool = project.GetMediaPool()
    clip = pool.ImportMedia([str(reel)])[0]
    timeline = pool.CreateTimelineFromClips("REV sync", [clip])
    project.SetCurrentTimeline(timeline)
    state["projects"].append(name)
    return project, timeline


def current():
    project = pm.GetCurrentProject()
    return project, project.GetCurrentTimeline()


def open_timeline(name, timeline_name="REV sync"):
    project = pm.LoadProject(name)
    bridge.require(project, "Could not open " + name)
    for i in range(1, project.GetTimelineCount() + 1):
        t = project.GetTimelineByIndex(i)
        if t.GetName() == timeline_name:
            project.SetCurrentTimeline(t)
    return project


def timecode(timeline, frame):
    return bridge.frame_timecode(int(timeline.GetStartFrame()) + frame, 24, False) if hasattr(
        bridge, "frame_timecode") else None


if command == "setup":
    project = pm.GetCurrentProject()
    tl = project.GetCurrentTimeline()
    state["original"] = {"project": project.GetName(), "page": r.GetCurrentPage(), "timeline": tl.GetName() if tl else ""}
    stamp = time.strftime("%Y%m%d-%H%M%S")
    state["main"] = "SoundPlus REV QA " + stamp + " 24"
    state["twin"] = "SoundPlus REV QA twin " + stamp + " 24"
    _, timeline = make_project(state["main"])
    r.OpenPage("edit")
    timeline.AddMarker(60, "Red", "Editor marker", "keep me", 1, "")
    print("created", state["main"])
elif command == "state":
    project, timeline = current()
    markers = timeline.GetMarkers() or {}
    print(json.dumps({"project": project.GetName(), "projectId": project.GetUniqueId(), "timeline": timeline.GetName(),
                      "timelineId": timeline.GetUniqueId(), "start": timeline.GetStartFrame(),
                      "playhead": timeline.GetCurrentTimecode(), "page": r.GetCurrentPage(),
                      "videoEnabled": timeline.GetIsTrackEnabled("video", 1),
                      "markers": {int(f): [m.get("name"), m.get("color"), m.get("note"), m.get("customData")]
                                  for f, m in sorted(markers.items())}}, indent=1))
elif command == "track":
    _, timeline = current()
    print("set", timeline.SetTrackEnable("video", 1, args[0] == "on"), "now", timeline.GetIsTrackEnabled("video", 1))
elif command == "twin":
    make_project(state["twin"])
    r.OpenPage("edit")
    print("opened twin", state["twin"])
elif command == "back":
    open_timeline(state["main"])
    r.OpenPage("edit")
    print("back in", state["main"])
elif command == "marker":
    _, timeline = current()
    print("added", timeline.AddMarker(int(args[0]), "Blue", args[1], "", 1, ""))
elif command == "playhead":
    _, timeline = current()
    rate = 24
    frame = int(timeline.GetStartFrame()) + int(args[0])
    tc = "%02d:%02d:%02d:%02d" % (frame // (3600 * rate), frame // (60 * rate) % 60, frame // rate % 60, frame % rate)
    print("playhead", timeline.SetCurrentTimecode(tc), timeline.GetCurrentTimecode())
elif command == "bridge":
    project, timeline = current()
    target = {"project": project.GetUniqueId(), "timeline": timeline.GetUniqueId()}

    def owned():
        return {int(f): (m.get("customData"), m.get("name"), m.get("note"), m.get("color"))
                for f, m in (timeline.GetMarkers() or {}).items() if str(m.get("customData", "")).startswith("soundplus:x")}
    timeline.AddMarker(140, "Red", "Editor at 140", "", 1, "")
    a = call("markers.sync", target=target, markers=[{"id": "x1", "frame": 120, "name": "Spot", "note": "n1", "color": "Cyan"}])
    check("live: add owned marker", a.get("added") == 1 and a.get("complete") and owned().get(120, ("",))[0] == "soundplus:x1", a)
    b = call("markers.sync", target=target, markers=[{"id": "x1", "frame": 140, "name": "Spot", "note": "n1", "color": "Cyan"}])
    markers = timeline.GetMarkers() or {}
    check("live: occupied destination keeps both markers",
          b.get("complete") is False and b.get("moved") == 0 and len(b.get("conflicts", [])) == 1 and
          markers.get(120, {}).get("customData") == "soundplus:x1" and markers.get(140, {}).get("name") == "Editor at 140", b)
    c = call("markers.sync", target=target, markers=[{"id": "x1", "frame": 120, "name": "Spot", "note": "n2", "color": "Yellow"}])
    m = (timeline.GetMarkers() or {}).get(120, {})
    check("live: note and colour change persists", c.get("updated") == 1 and c.get("complete") and
          m.get("note") == "n2" and m.get("color") == "Yellow", [c, m])
    d = call("markers.sync", target=target, markers=[{"id": "x1", "frame": 130, "name": "Spot", "note": "n2", "color": "Yellow"}])
    check("live: free move verified by read-back", d.get("moved") == 1 and d.get("complete") and 130 in owned(), d)
    e = call("markers.sync", target=target, markers=[])
    check("live: removal leaves editor markers", e.get("removed") == 1 and e.get("complete") and not owned() and
          (timeline.GetMarkers() or {}).get(140, {}).get("name") == "Editor at 140", e)
    timeline.DeleteMarkerAtFrame(140)
    other = dict(target, timeline="another-timeline-id")
    f = call("timeline.signature", target=other, markIn=0, markOut=100)
    check("live: signature refuses another timeline", "changed" in f.get("error", ""), f)
elif command == "restore":
    original = state["original"]
    project = pm.LoadProject(original["project"])
    if project and original["timeline"]:
        for i in range(1, project.GetTimelineCount() + 1):
            if project.GetTimelineByIndex(i).GetName() == original["timeline"]:
                project.SetCurrentTimeline(project.GetTimelineByIndex(i))
    if original["page"]:
        r.OpenPage(original["page"])
    now = pm.GetCurrentProject()
    deleted = [name for name in state["projects"] if name != now.GetName() and pm.DeleteProject(name)]
    print("restored", now.GetName() if now else None, r.GetCurrentPage(), "deleted", deleted)
save()
