"""M12 receiver QA: proxy render through the SoundPlus bridge in a throwaway Resolve Studio project.

  ResolvePython m12_receiver.py <out> <reel.mov> <SoundPlusTests>
Creates "SoundPlus M12 QA <stamp> 23.976", builds a timeline from the fixture reel, renders frames
0-239 via render.proxy, checks the editor's render settings and job list are unchanged, inspects and
analyses the proxy, then reopens the project/timeline/page that was current before.
"""
import json
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "resources" / "resolve"))
import transfer as bridge  # noqa: E402
import DaVinciResolveScript  # noqa: E402

out, reel, tests = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
out.mkdir(parents=True, exist_ok=True)
results = {}


def check(name, ok, detail=""):
    results[name] = {"ok": bool(ok), "detail": detail}
    print(("PASS " if ok else "FAIL ") + name + ("" if not detail else " | " + str(detail)))


r = DaVinciResolveScript.scriptapp("Resolve")
pm = r.GetProjectManager()
current = pm.GetCurrentProject()
original = {"project": current.GetName(), "page": r.GetCurrentPage(),
            "timeline": current.GetCurrentTimeline().GetName() if current.GetCurrentTimeline() else ""}
bridge.require(pm.SaveProject(), "Could not save the current project")
name = "SoundPlus M12 QA " + time.strftime("%Y%m%d-%H%M%S") + " 23.976"
try:
    project = pm.CreateProject(name)
    bridge.require(project, "Could not create " + name)
    project.SetSetting("timelineFrameRate", "23.976")
    project.SetSetting("timelinePlaybackFrameRate", "23.976")
    pool = project.GetMediaPool()
    clip = (pool.ImportMedia([str(reel)]) or [None])[0]
    bridge.require(clip, "Could not import the fixture reel")
    timeline = pool.CreateTimelineFromClips("M12 picture", [clip])
    bridge.require(timeline and project.SetCurrentTimeline(timeline), "Could not build the picture timeline")
    r.OpenPage("edit")
    before = {"format": project.GetCurrentRenderFormatAndCodec(), "jobs": len(project.GetRenderJobList() or []),
              "presets": len(project.GetRenderPresetList() or [])}
    read = {}
    bridge.dispatch({"operation": "timeline.read"}, read)
    start = read["timing"]["startFrame"]
    proxy_dir = out / "proxy"
    proxy_dir.mkdir(exist_ok=True)
    response = {}
    began = time.time()
    try:
        bridge.dispatch({"operation": "render.proxy", "target": {"project": read["project"], "timeline": read["timeline"]},
                         "markIn": start, "markOut": start + 239, "folder": str(proxy_dir), "name": "reel-proxy"},
                        response)
    except Exception as error:
        response["error"] = str(error)
    check("render.proxy", response.get("ok"), response.get("error") or
          f"{Path(response['path']).name}, {response['bytes']} bytes, {response['codec']}, {time.time() - began:.1f} s")
    after = {"format": project.GetCurrentRenderFormatAndCodec(), "jobs": len(project.GetRenderJobList() or []),
             "presets": len(project.GetRenderPresetList() or [])}
    check("render settings restored", response.get("settingsRestored") and after == before, f"{before} -> {after}")
    if response.get("ok"):
        dump = subprocess.run([tests, "--picture-analyse", response["path"]], capture_output=True, text=True).stdout
        events = [line.split()[:2] for line in dump.splitlines() if line.startswith(("cut ", "hit "))]
        frames = next((int(line.split()[1]) for line in dump.splitlines() if line.startswith("frames ")), 0)
        got = " ".join(k[0].upper() + f for k, f in events)
        want = "H24 C37 H72 C85 H120 C133 H168 C181 H216 C229"
        check("proxy frames", frames == 240, f"{frames} frames")
        check("proxy spotting matches source", got == want, got)
finally:
    project = pm.LoadProject(original["project"])
    if project:
        for i in range(1, project.GetTimelineCount() + 1):
            if project.GetTimelineByIndex(i).GetName() == original["timeline"]:
                project.SetCurrentTimeline(project.GetTimelineByIndex(i))
        if original.get("page"):
            r.OpenPage(original["page"])
    now = pm.GetCurrentProject()
    print("restored", now.GetName(), "/", now.GetCurrentTimeline().GetName() if now.GetCurrentTimeline() else "",
          "/", r.GetCurrentPage())
    (out / "receiver.json").write_text(json.dumps({"project": name, "original": original, "results": results}, indent=1))
