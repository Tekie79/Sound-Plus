"""SoundPlus local Resolve Studio bridge. One request and one durable JSON response."""
import hashlib
import json
import os
import re
import sys
import time
from fractions import Fraction
from math import ceil
from pathlib import Path


RATE = {"23.976": (24, Fraction(24000, 1001)), "24": (24, Fraction(24)),
        "25": (25, Fraction(25)), "29.97": (30, Fraction(30000, 1001)),
        "30": (30, Fraction(30)), "50": (50, Fraction(50)),
        "59.94": (60, Fraction(60000, 1001)), "60": (60, Fraction(60))}
TRACKS = {"mono-v1": "mono", "stereo-v1": "stereo", "5.0-v1": "5.0",
          "5.1-side-v1": "5.1", "5.1-rear-v1": "5.1", "7.1-v1": "7.1"}


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def timecode_frame(code, nominal, drop):
    m = re.fullmatch(r"(\d{2}):(\d{2}):(\d{2})[:;](\d{2})", str(code))
    require(m is not None, "Resolve must display playhead timecode as HH:MM:SS:FF")
    hour, minute, second, frame = map(int, m.groups())
    require(hour < 24 and minute < 60 and second < 60 and frame < nominal, "Invalid Resolve timecode")
    count = nominal * (hour * 3600 + minute * 60 + second) + frame
    if drop:
        skipped = nominal // 15
        require(not (minute % 10 and second == 0 and frame < skipped), "Resolve returned a skipped DF label")
        count -= skipped * (hour * 60 + minute - (hour * 60 + minute) // 10)
    return count


def timing(timeline):
    rate_setting = str(timeline.GetSetting("timelineFrameRate"))
    fields = rate_setting.split()
    rate_key = fields[0] if fields else ""
    if "." in rate_key:
        rate_key = rate_key.rstrip("0").rstrip(".")
    require(rate_key in RATE, "Unsupported Resolve timeline frame rate: " + rate_setting)
    nominal, rate = RATE[rate_key]
    start, cursor = timeline.GetStartTimecode(), timeline.GetCurrentTimecode()
    drop_setting = str(timeline.GetSetting("timelineDropFrameTimecode")).lower()
    drop = (";" in str(start) or ";" in str(cursor) or re.search(r"\bDF\b", rate_setting.upper()) is not None
            or drop_setting in ("1", "true"))
    require(not drop or rate_key in ("29.97", "59.94"), "Unexpected Resolve drop-frame setting")
    relative = timecode_frame(cursor, nominal, drop) - timecode_frame(start, nominal, drop)
    require(relative >= 0, "Resolve playhead precedes the active timeline start")
    start_frame = timeline.GetStartFrame()
    require(isinstance(start_frame, (float, int)) and start_frame >= 0, "Resolve timeline start is unavailable")
    return int(start_frame) + relative, cursor, rate, drop


def connect():
    import DaVinciResolveScript
    resolve = DaVinciResolveScript.scriptapp("Resolve")
    require(resolve, "Resolve Studio is unreachable. Open it and allow Local external scripting.")
    version = resolve.GetVersionString()
    project = resolve.GetProjectManager().GetCurrentProject()
    require(project, "Resolve has no active project")
    timeline = project.GetCurrentTimeline()
    require(timeline, "Resolve has no active timeline")
    require(resolve.GetCurrentPage() in ("edit", "cut", "fairlight"), "Open the Resolve Edit, Cut or Fairlight page")
    identity = {"project": project.GetUniqueId(), "timeline": timeline.GetUniqueId(), "resolveVersion": version}
    require(identity["project"] and identity["timeline"], "Resolve did not report stable project and timeline IDs")
    return resolve, project, timeline, identity


def track_items(timeline, track):
    items = timeline.GetItemListInTrack("audio", track)
    require(isinstance(items, list), "Resolve did not report track contents")
    return items


def safe_track(timeline, index, first, end):
    require(timeline.GetIsTrackLocked("audio", index) is False, f"Resolve A{index} is locked or unavailable")
    for clip in track_items(timeline, index):
        lo, hi = clip.GetStart(True), clip.GetEnd(True)
        require(isinstance(lo, (int, float)) and isinstance(hi, (int, float)) and hi >= lo,
                "Resolve did not report reliable occupied intervals")
        require(not (lo < end and hi > first), f"Resolve A{index} is occupied. Choose a clear range or track.")


def get_bin(pool):
    root = pool.GetRootFolder()
    matches = [b for b in root.GetSubFolderList() if b.GetName() == "SoundPlus Transfers"]
    require(len(matches) <= 1, "Multiple SoundPlus Transfers bins exist in Resolve")
    folder = matches[0] if matches else pool.AddSubFolder(root, "SoundPlus Transfers")
    require(folder, "Resolve could not open the SoundPlus Transfers bin")
    return folder


def verified_media(item, path, channels, sample_rate):
    info = item.GetClipProperty()
    require(info and info.get("File Path") and Path(info["File Path"]).resolve() == path,
            "Resolve media path does not match the verified file")
    require(info.get("Online Status") == "Online", "Resolve reported offline transfer media")
    require(str(info.get("Audio Ch", "")) == str(channels), "Resolve reported different audio channels")
    rate = str(info.get("Sample Rate", "")).replace(",", "").rstrip(" Hz")
    require(float(rate or 0) == sample_rate, "Resolve reported a different audio sample rate")
    require(item.GetMediaId(), "Resolve did not report a media identity")
    return info


def verify_mapping(encoded, subtype, channels):
    data = json.loads(encoded)
    mapping = data.get("track_mapping", {}).get("1", {})
    require(data.get("embedded_audio_channels") == channels and not data.get("linked_audio") and
            len(data.get("track_mapping", {})) == 1 and mapping.get("type", "").lower() == subtype and
            mapping.get("mute") is False and mapping.get("channel_idx") == list(range(1, channels + 1)),
            "Resolve did not verify the native source channel mapping")
    return data


def layout_matches_file(path, layout):
    required_masks = {"5.1-side-v1": 0x60f, "5.1-rear-v1": 0x3f}
    if layout not in required_masks:
        return
    with path.open("rb") as wav:
        require(wav.read(4) == b"RIFF", "A named 5.1 transfer needs a verified PCM WAV mask")
        wav.read(4)
        require(wav.read(4) == b"WAVE", "A named 5.1 transfer needs a WAVE header")
        while header := wav.read(8):
            require(len(header) == 8, "Truncated WAV header")
            length = int.from_bytes(header[4:], "little")
            if header[:4] == b"fmt ":
                fmt = wav.read(min(length, 40))
                require(len(fmt) >= 24 and fmt[:2] == b"\xfe\xff" and
                        int.from_bytes(fmt[20:24], "little") == required_masks[layout],
                        "WAV speaker mask does not match the requested 5.1 roles")
                return
            wav.seek(length + (length & 1), 1)
    raise RuntimeError("WAV channel format is missing")


def same_target(expected):
    resolve, project, timeline, identity = connect()
    require(identity["project"] == expected.get("project") and identity["timeline"] == expected.get("timeline"),
            "The active Resolve project or timeline changed after Send: Resolve shows a different project or "
            "timeline than the linked one")
    return resolve, project, timeline, identity


def check_active_candidates(timeline, first, end):
    tracks = []
    for index in range(1, timeline.GetTrackCount("audio") + 1):
        locked = timeline.GetIsTrackLocked("audio", index)
        require(isinstance(locked, bool), "Resolve did not report reliable track locks")
        if locked:
            continue
        safe_track(timeline, index, first, end)
        tracks.append(index)
    require(tracks, "Select an unlocked audio track in Resolve Fairlight")
    return tracks


def fairlight_duration(timeline, samples, source_rate):
    setting = str(timeline.GetSetting("timelineSampleRate"))
    require(setting.isdecimal() and int(setting) > 0,
            "Resolve did not report the Fairlight timeline sample rate. Set a track number to send.")
    timeline_rate = int(setting)
    # The active-track command measures duration on the Fairlight clock.
    # Round up so the converted duration covers the final source sample.
    duration = (samples * timeline_rate + source_rate - 1) // source_rate
    return timeline_rate, duration


def edit_target(timeline):
    selected_tracks = set()
    for item in timeline.GetSelectedClips() or []:
        address = item.GetTrackTypeAndIndex()
        if address and len(address) == 2 and address[0] == "audio":
            selected_tracks.add(address[1])
    require(len(selected_tracks) <= 1, "Select one Resolve audio track or set a track number")
    return next(iter(selected_tracks), 1)


def verify_placement(timeline, response, item, index, first, length, path, request, roles, subtype,
                     playhead, rate, drop):
    uid = item.GetUniqueId()
    response["observedTimelineItem"] = uid
    target = item.GetTrackTypeAndIndex()
    verify_item = next((clip for clip in track_items(timeline, index) if clip.GetUniqueId() == uid), None)
    require(uid and verify_item and tuple(target or ()) == ("audio", index),
            "Resolve did not verify the new audio-only timeline item")
    start, end = verify_item.GetStart(True), verify_item.GetEnd(True)
    require(start == first and end > start and abs((end - start) - float(length)) <= 1,
            "Resolve item position or duration did not match the requested transfer")
    linked = verify_item.GetMediaPoolItem()
    require(linked and path.is_file(), "Resolve could not verify the placed item's online media identity")
    info = verified_media(linked, path, len(roles), request["rate"])
    media_id = response.get("media", linked.GetMediaId())
    require(linked.GetMediaId() == media_id, "Resolve linked a different media item")
    mapping = verify_mapping(verify_item.GetSourceAudioChannelMapping(), subtype, len(roles))
    response.update({"ok": True, "item": uid, "recordFrame": first, "endFrame": end, "track": index,
                     "timecode": playhead, "timelineRate": str(rate), "dropFrame": drop,
                     "durationRounding": "Resolve natural duration, verified within one record frame",
                     "channels": len(roles), "sampleRate": request["rate"], "roles": roles,
                     "media": media_id, "mediaPath": str(path),
                     "trackSubtype": timeline.GetTrackSubType("audio", index), "sourceSubtype": subtype,
                     "mediaDuration": info.get("Duration", ""),
                     "online": True, "audioMapping": mapping})


def place(request, response):
    resolve, project, timeline, identity = same_target(request["target"])
    response.update(identity)
    if request.get("atFrame") is not None:
        # Place at the design's linked position rather than wherever the editor's playhead is.
        moved = {}
        set_playhead({"target": request["target"], "frame": int(request["atFrame"])}, moved)
        response["atFrame"] = moved["frame"]
    layout = request["layout"]["id"]
    roles = request["layout"]["roles"]
    subtype = TRACKS.get(layout)
    require(subtype, "Resolve transfer cannot safely map this layout. The prepared file is available for drag.")
    path = Path(request["path"]).resolve(strict=True)
    with path.open("rb") as file:
        require(hashlib.file_digest(file, "sha256").hexdigest() == request["sha256"],
                "Transfer file changed before Resolve import")
    layout_matches_file(path, layout)
    first, playhead, rate, drop = timing(timeline)
    samples, source_rate = int(request["samples"]), int(request["rate"])
    require(samples > 0 and source_rate > 0, "Transfer has no valid audio duration")
    length = samples * rate / source_rate
    frame_span = max(1, ceil(length))
    count = timeline.GetTrackCount("audio")
    index = int(request.get("track", 0))
    page = resolve.GetCurrentPage()
    if not index and page == "fairlight":
        # Resolve exposes an insert command, but no active-track getter. The command can
        # overwrite clips. Preflight every unlocked track it could select.
        timeline_rate, insert_duration = fairlight_duration(timeline, samples, source_rate)
        ticks_as_frames = insert_duration * rate / timeline_rate
        protected_span = max(frame_span, ceil(ticks_as_frames))
        tracks = check_active_candidates(timeline, first, first + protected_span)
        previous = {item.GetUniqueId() for track in tracks for item in track_items(timeline, track)}
        current_resolve, _, current_timeline, _ = same_target(identity)
        require(current_resolve.GetCurrentPage() == "fairlight" and
                fairlight_duration(current_timeline, samples, source_rate)[0] == timeline_rate,
                "Resolve Fairlight page or sample rate changed before transfer")
        require(timeline.GetCurrentTimecode() == playhead, "Resolve playhead moved before transfer")
        response.update({"timelineSampleRate": timeline_rate, "insertDurationSamples": insert_duration})
        response["placementAttempted"] = True
        placed = project.InsertAudioToCurrentTrackAtPlayhead(str(path), 0, insert_duration)
        fresh = [(track, item) for track in tracks for item in track_items(timeline, track)
                 if item.GetUniqueId() not in previous]
        if len(fresh) == 1:
            response["observedTimelineItem"] = fresh[0][1].GetUniqueId()
        require(placed and len(fresh) == 1, "Resolve did not confirm insertion on the active audio track")
        index, item = fresh[0]
        response["destination"] = "active-audio-track"
        verify_placement(timeline, response, item, index, first, length, path, request, roles, subtype,
                         playhead, rate, drop)
        return
    automatic = not index
    index = index or edit_target(timeline)
    require(1 <= index <= count, f"Resolve has no audio track A{index}")
    safe_track(timeline, index, first, first + frame_span)

    pool = project.GetMediaPool()
    prior = pool.GetCurrentFolder()
    folder = get_bin(pool)
    matching = [i for i in folder.GetClipList()
                if i.GetClipProperty("File Path") and Path(i.GetClipProperty("File Path")).resolve() == path]
    require(len(matching) <= 1, "Several matching Resolve media items exist in the transfer bin")
    if matching:
        media = matching[0]
        response["reusedMedia"] = True
    else:
        require(pool.SetCurrentFolder(folder), "Cannot open the dedicated Resolve media bin")
        try:
            imported = pool.ImportMedia([str(path)])
        finally:
            if prior:
                pool.SetCurrentFolder(prior)
        require(imported and len(imported) == 1, "Resolve did not import the verified audio file")
        media = imported[0]
    response["media"] = media.GetMediaId()
    response["mediaPath"] = str(path)
    verified_media(media, path, len(roles), request["rate"])
    verify_mapping(media.GetAudioMapping(), subtype, len(roles))

    current_resolve, _, _, _ = same_target(identity)
    require(timeline.GetCurrentTimecode() == playhead, "Resolve playhead moved during import. The media is retained.")
    if automatic:
        require(current_resolve.GetCurrentPage() == page and edit_target(timeline) == index,
                "Resolve audio selection changed during import")
    safe_track(timeline, index, first, first + frame_span)
    previous = {i.GetUniqueId() for i in track_items(timeline, index)}
    response["placementAttempted"] = True
    placed = pool.AppendToTimeline([{"mediaPoolItem": media, "mediaType": 2, "trackIndex": index,
                                     "recordFrame": first}])
    require(placed and len(placed) == 1, "Resolve imported media but did not confirm placement")
    require(placed[0].GetUniqueId() not in previous, "Resolve did not add a new audio item")
    response["destination"] = "edit-audio-selection" if automatic else "explicit-audio-track"
    verify_placement(timeline, response, placed[0], index, first, length, path, request, roles, subtype,
                     playhead, rate, drop)


def capabilities(response):
    """Read-only spike: which scripting calls this Resolve exposes and what they return. No mutation."""
    resolve, project, timeline, identity = connect()
    response.update(identity)
    report = {}

    def attempt(name, call):
        try:
            value = call()
            report[name] = {"ok": value is not None, "type": type(value).__name__,
                            "sample": value if isinstance(value, (str, int, float, bool)) else
                            (len(value) if isinstance(value, (list, dict)) else None)}
        except Exception as error:  # Missing methods raise or return None depending on the build.
            report[name] = {"ok": False, "error": str(error)[:200]}

    pool = project.GetMediaPool()
    attempt("Timeline.GetMarkers", timeline.GetMarkers)
    attempt("Timeline.GetCurrentTimecode", timeline.GetCurrentTimecode)
    attempt("Timeline.GetStartFrame", timeline.GetStartFrame)
    attempt("Timeline.GetEndFrame", timeline.GetEndFrame)
    attempt("Timeline.GetStartTimecode", timeline.GetStartTimecode)
    attempt("Timeline.GetName", timeline.GetName)
    attempt("Timeline.GetSetting(timelineFrameRate)", lambda: timeline.GetSetting("timelineFrameRate"))
    attempt("Timeline.GetSetting(timelineSampleRate)", lambda: timeline.GetSetting("timelineSampleRate"))
    attempt("Timeline.GetTrackCount(audio)", lambda: timeline.GetTrackCount("audio"))
    attempt("Timeline.GetTrackCount(subtitle)", lambda: timeline.GetTrackCount("subtitle"))
    attempt("Timeline.GetItemListInTrack(subtitle,1)", lambda: timeline.GetItemListInTrack("subtitle", 1))
    attempt("Timeline.GetTrackName(audio,1)", lambda: timeline.GetTrackName("audio", 1))
    attempt("Project.GetRenderFormats", project.GetRenderFormats)
    attempt("Project.GetRenderCodecs(wav)", lambda: project.GetRenderCodecs("wav"))
    attempt("Project.GetCurrentRenderFormatAndCodec", project.GetCurrentRenderFormatAndCodec)
    attempt("Project.GetRenderPresetList", project.GetRenderPresetList)
    attempt("Project.GetRenderJobList", project.GetRenderJobList)
    attempt("MediaPool.GetRootFolder", pool.GetRootFolder)
    for name in ("ImportTimelineFromFile", "AppendToTimeline", "ImportMedia", "CreateTimelineFromClips"):
        report["MediaPool." + name] = {"ok": callable(getattr(pool, name, None)), "probe": "callable only"}
    for name in ("SetCurrentTimecode", "Export", "AddTrack", "SetTrackName", "CreateSubtitlesFromAudio",
                 "DetectSceneCuts", "AddMarker", "DeleteMarkerByCustomData", "GetMarkerByCustomData",
                 "UpdateMarkerCustomData", "GetUniqueId"):
        report["Timeline." + name] = {"ok": callable(getattr(timeline, name, None)), "probe": "callable only"}
    report["resolve.GetProductName"] = {"ok": True, "sample": str(resolve.GetProductName())}
    response.update({"ok": True, "capabilities": report})


def frame_timecode(frame, nominal, drop):
    """Inverse of timecode_frame: absolute frame count to HH:MM:SS:FF (drop-frame aware)."""
    require(frame >= 0, "Negative timecode")
    if drop:
        skipped = nominal // 15
        per_minute = nominal * 60 - skipped
        per_ten = nominal * 600 - skipped * 9
        tens, rest = divmod(frame, per_ten)
        frame += skipped * 9 * tens
        if rest > skipped:
            frame += skipped * ((rest - skipped) // per_minute)
    hours, rem = divmod(frame, nominal * 3600)
    minutes, rem = divmod(rem, nominal * 60)
    seconds, frames = divmod(rem, nominal)
    return f"{hours % 24:02}:{minutes:02}:{seconds:02}{';' if drop else ':'}{frames:02}"


def timeline_timing(timeline):
    """Exact timeline clock: rational rate, drop flag, start frame/timecode and playhead (absolute frames)."""
    playhead, cursor, rate, drop = timing(timeline)
    nominal = round(rate)
    start_tc = timeline.GetStartTimecode()
    return {"rateNum": rate.numerator, "rateDen": rate.denominator, "nominal": nominal, "dropFrame": drop,
            "startFrame": int(timeline.GetStartFrame()), "endFrame": int(timeline.GetEndFrame()),
            "startTimecode": str(start_tc), "playheadFrame": int(playhead), "playheadTimecode": str(cursor),
            "startTimecodeFrame": timecode_frame(start_tc, nominal, drop)}


def read_timeline(request, response):
    """Markers, timing and (optionally) audio track contents. Read-only."""
    _, project, timeline, identity = connect()
    response.update(identity)
    clock = timeline_timing(timeline)
    markers = []
    for frame, info in sorted((timeline.GetMarkers() or {}).items()):
        markers.append({"frame": int(frame), "name": str(info.get("name", "")), "note": str(info.get("note", "")),
                        "color": str(info.get("color", "")), "duration": int(info.get("duration", 1) or 1),
                        "customData": str(info.get("customData", ""))})
    tracks = []
    if request.get("includeItems"):
        for index in range(1, int(timeline.GetTrackCount("audio") or 0) + 1):
            items = []
            for item in timeline.GetItemListInTrack("audio", index) or []:
                items.append({"id": item.GetUniqueId(), "name": item.GetName(),
                              "start": int(item.GetStart()), "end": int(item.GetEnd())})
            tracks.append({"index": index, "name": timeline.GetTrackName("audio", index),
                           "locked": bool(timeline.GetIsTrackLocked("audio", index)), "items": items})
    response.update({"ok": True, "timelineName": timeline.GetName(), "projectName": project.GetName(),
                     "timing": clock, "markers": markers, "audioTracks": tracks})


def get_playhead(response):
    _, _, timeline, identity = connect()
    response.update(identity)
    playhead, cursor, rate, drop = timing(timeline)
    response.update({"ok": True, "frame": int(playhead), "timecode": str(cursor),
                     "startFrame": int(timeline.GetStartFrame())})


def set_playhead(request, response):
    _, _, timeline, identity = same_target(request["target"])
    response.update(identity)
    _, _, rate, drop = timing(timeline)
    nominal = round(rate)
    start = int(timeline.GetStartFrame())
    frame = int(request["frame"])
    require(frame >= start, "Playhead precedes the timeline start")
    start_label = timecode_frame(timeline.GetStartTimecode(), nominal, drop)
    code = frame_timecode(start_label + (frame - start), nominal, drop)
    require(timeline.SetCurrentTimecode(code), "Resolve refused the playhead position")
    after, cursor, _, _ = timing(timeline)
    require(after == frame, "Resolve did not move the playhead to the requested frame")
    response.update({"ok": True, "frame": after, "timecode": str(cursor)})


def export_timeline(request, response):
    """Export the active timeline as OTIO for read-back of occupied ranges. Writes only the given file."""
    resolve, _, timeline, identity = connect()
    response.update(identity)
    target = Path(request["path"])
    require(target.suffix == ".otio" and target.parent.is_dir(), "Choose an .otio path in an existing folder")
    require(timeline.Export(str(target), resolve.EXPORT_OTIO, resolve.EXPORT_NONE), "Resolve could not export OTIO")
    require(target.is_file() and target.stat().st_size > 0, "Resolve wrote no OTIO file")
    response.update({"ok": True, "path": str(target)})


def import_timeline(request, response):
    """Import a SoundPlus FCPXML/OTIO as a NEW timeline; the editor's timelines are never modified."""
    _, project, _, identity = same_target(request["target"])
    response.update(identity)
    path = Path(request["path"]).resolve(strict=True)
    require(path.suffix in (".fcpxml", ".otio"), "Only .fcpxml or .otio timelines are imported")
    with path.open("rb") as file:
        require(hashlib.file_digest(file, "sha256").hexdigest() == request["sha256"],
                "The timeline file changed after it was prepared")
    name = str(request["timelineName"])[:120]
    pool = project.GetMediaPool()
    existing = {project.GetTimelineByIndex(i).GetName() for i in range(1, int(project.GetTimelineCount() or 0) + 1)}
    require(name not in existing, "A timeline with this name already exists in Resolve")
    response["importAttempted"] = True
    created = pool.ImportTimelineFromFile(str(path), {"timelineName": name, "importSourceClips": True})
    require(created, "Resolve did not import the timeline file")
    clips = sum(len(created.GetItemListInTrack("audio", i) or [])
                for i in range(1, int(created.GetTrackCount("audio") or 0) + 1))
    require(clips == int(request["clips"]), f"Resolve imported {clips} audio clips; expected {request['clips']}")
    response.update({"ok": True, "timeline": created.GetUniqueId(), "timelineName": created.GetName(),
                     "clips": clips})


def find_item(timeline, uid):
    for index in range(1, int(timeline.GetTrackCount("audio") or 0) + 1):
        for item in timeline.GetItemListInTrack("audio", index) or []:
            if item.GetUniqueId() == uid:
                return item, index
    return None, 0


def project_of(request):
    _, project, _, _ = same_target(request["target"])
    return project


def media_uses(project, media_id):
    """Timeline items (audio and video, every timeline) that reference one media-pool item."""
    count = 0
    for t in range(1, int(project.GetTimelineCount() or 0) + 1):
        timeline = project.GetTimelineByIndex(t)
        for kind in ("audio", "video"):
            for index in range(1, int(timeline.GetTrackCount(kind) or 0) + 1):
                for item in timeline.GetItemListInTrack(kind, index) or []:
                    media = item.GetMediaPoolItem()
                    if media and media.GetMediaId() == media_id:
                        count += 1
    return count


def replace_item(request, response):
    """Versioned replace: point the placed item's media at the new version, keeping position, trims and track."""
    _, _, timeline, identity = same_target(request["target"])
    response.update(identity)
    path = Path(request["path"]).resolve(strict=True)
    with path.open("rb") as file:
        require(hashlib.file_digest(file, "sha256").hexdigest() == request["sha256"],
                "The new version changed after it was rendered")
    item, index = find_item(timeline, request["item"])
    require(item, "The placed item is no longer on this timeline")
    before = (int(item.GetStart()), int(item.GetEnd()), index)
    media = item.GetMediaPoolItem()
    require(media and callable(getattr(media, "ReplaceClip", None)), "This Resolve cannot replace clip media")
    # ReplaceClip repoints the media-pool item, i.e. every use of it in the project. Receiver QA found
    # an unrelated timeline changing too, so replace only when this item is the media's sole use.
    uses = media_uses(project_of(request), media.GetMediaId())
    require(uses == 1, f"This media is used {uses} times in the project; replacing it would change every use. "
                       "Duplicate the clip's media in Resolve or place the new version instead.")
    previous = media.GetClipProperty().get("File Path", "")
    response["replaceAttempted"] = True
    require(media.ReplaceClip(str(path)), "Resolve refused to replace the clip media")
    after_item, after_index = find_item(timeline, request["item"])
    require(after_item, "The replaced item disappeared")
    after = (int(after_item.GetStart()), int(after_item.GetEnd()), after_index)
    current = after_item.GetMediaPoolItem().GetClipProperty().get("File Path", "")
    require(Path(current).resolve() == path, "Resolve still references the previous version")
    require(after == before, "Resolve changed the item position, length or track during replace")
    response.update({"ok": True, "item": request["item"], "previousPath": previous, "path": str(path),
                     "start": after[0], "end": after[1], "track": after[2]})


def render_proxy(request, response):
    """M12 picture proxy: render [markIn, markOut] (absolute frames) of the linked timeline to a small
    QuickTime. The editor's render settings are saved as a temporary preset first and restored after,
    and the render job and temporary preset are removed, whatever the outcome. Rendering switches Resolve
    to the Deliver page; the page the editor was on is reopened afterwards (scripted sync needs Edit, Cut
    or Fairlight)."""
    resolve, project, timeline, identity = same_target(request["target"])
    page = resolve.GetCurrentPage() if resolve else None
    response.update(identity)
    first, last = int(request["markIn"]), int(request["markOut"])
    start, end = int(timeline.GetStartFrame()), int(timeline.GetEndFrame())
    require(start <= first <= last <= end, "Proxy range is outside the timeline")
    folder = Path(request["folder"])
    require(folder.is_dir(), "Proxy folder does not exist")
    name = str(request["name"])
    require(name and "/" not in name and len(name) <= 120, "Invalid proxy name")
    target = folder / (name + ".mov")
    require(not target.exists(), "A proxy with this name already exists")
    codecs = project.GetRenderCodecs("mov") or {}
    codec = request.get("codec") or ("H264" if "H264" in codecs.values() else "ProRes422P")
    require(codec in codecs.values(), "Resolve cannot render the proxy codec " + codec)
    restore = "SoundPlus restore " + str(int(time.time() * 1000))
    require(project.SaveAsNewRenderPreset(restore), "Could not snapshot the current render settings")
    job = None
    try:
        require(project.SetCurrentRenderFormatAndCodec("mov", codec), "Could not select the proxy format")
        settings = {"SelectAllFrames": False, "MarkIn": first, "MarkOut": last, "TargetDir": str(folder),
                    "CustomName": name, "ExportVideo": True, "ExportAudio": True,
                    "FormatWidth": int(request.get("width", 960)), "FormatHeight": int(request.get("height", 540))}
        require(project.SetRenderSettings(settings), "Resolve rejected the proxy render settings")
        job = project.AddRenderJob()
        require(job, "Resolve did not queue the proxy render")
        response["renderAttempted"] = True
        require(project.StartRendering([job], False), "Resolve did not start the proxy render")
        deadline = time.time() + float(request.get("timeoutSeconds", 1800))
        while project.IsRenderingInProgress():
            if time.time() > deadline:
                project.StopRendering()
                raise RuntimeError("Proxy render timed out")
            time.sleep(0.25)
        status = project.GetRenderJobStatus(job) or {}
        require(status.get("JobStatus") == "Complete", "Proxy render ended as " + str(status.get("JobStatus")))
        require(target.is_file() and target.stat().st_size > 0, "Resolve reported success but wrote no proxy")
        response.update({"ok": True, "path": str(target), "markIn": first, "markOut": last, "codec": codec,
                         "bytes": target.stat().st_size})
    finally:
        if job:
            project.DeleteRenderJob(job)
        restored = project.LoadRenderPreset(restore)
        project.DeleteRenderPreset(restore)
        response["settingsRestored"] = bool(restored)
        if page and resolve.GetCurrentPage() != page:
            response["pageRestored"] = bool(resolve.OpenPage(page))


def _marker_fields(want):
    """The fields SoundPlus publishes for a spot, exactly as Resolve stores them."""
    return (str(want.get("name", ""))[:128] or "SoundPlus spot", str(want.get("note", ""))[:512],
            str(want.get("color", "Sand")))


def _info_fields(info):
    return (str(info.get("name", "")), str(info.get("note", "")), str(info.get("color", "")))


def sync_markers(request, response):
    """Make Resolve's SoundPlus-owned markers (custom data "soundplus:<id>") equal the requested set.
    Markers without that prefix belong to the editor and are never added, moved or removed here.

    Destinations are checked BEFORE anything is deleted: a spot whose frame is taken by an editor marker
    (or by a SoundPlus marker that stays) is reported as a conflict and its existing marker is left where
    it is. Name, note and colour are all compared. Counts come from reading the markers back, and
    `complete` is false while any conflict or failure remains, so the caller retries."""
    _, _, timeline, identity = same_target(request["target"])
    response.update(identity)
    wanted = {str(m["id"]): m for m in request.get("markers", [])}
    require(len(wanted) <= 2048, "Too many SoundPlus markers")
    for want in wanted.values():
        require(_marker_fields(want)[2] in MARKER_COLORS, "Unsupported Resolve marker colour")
    existing = timeline.GetMarkers() or {}
    owned = {str(info.get("customData", ""))[len("soundplus:"):]: (int(frame), info)
             for frame, info in existing.items() if str(info.get("customData", "")).startswith("soundplus:")}
    editor = {int(frame): info for frame, info in existing.items()
              if not str(info.get("customData", "")).startswith("soundplus:")}
    unchanged = {i for i, (frame, info) in owned.items()
                 if i in wanted and int(wanted[i]["frame"]) == frame and _marker_fields(wanted[i]) == _info_fields(info)}
    order = sorted(wanted.items(), key=lambda kv: (int(kv[1]["frame"]), kv[0]))
    stay = set(unchanged)
    while True:  # Owned markers that cannot move stay put, which may block other destinations.
        reserved = set(editor) | {owned[i][0] for i in stay}
        claimed, plan, conflicts = set(), {}, []
        for spot_id, want in order:
            if spot_id in unchanged:
                continue
            frame = int(want["frame"])
            if frame in reserved or frame in claimed:
                conflicts.append({"id": spot_id, "frame": frame,
                                  "reason": "editor marker" if frame in editor else "another SoundPlus marker"})
                continue
            claimed.add(frame)
            plan[spot_id] = want
        grown = unchanged | {c["id"] for c in conflicts if c["id"] in owned}
        if grown == stay:
            break
        stay = grown
    remove = [i for i in owned if i not in wanted]
    failures = []
    for spot_id in remove + [i for i in plan if i in owned]:
        if not timeline.DeleteMarkerByCustomData("soundplus:" + spot_id):
            failures.append({"id": spot_id, "reason": "Resolve kept a stale SoundPlus marker"})
    for spot_id, want in plan.items():
        name, note, color = _marker_fields(want)
        if timeline.AddMarker(int(want["frame"]), color, name, note, 1, "soundplus:" + spot_id):
            continue
        failures.append({"id": spot_id, "frame": int(want["frame"]), "reason": "Resolve rejected the marker"})
        if spot_id in owned:  # Put the previous marker back rather than lose it.
            frame, info = owned[spot_id]
            timeline.AddMarker(frame, info.get("color", "Sand"), info.get("name", ""), info.get("note", ""),
                               int(info.get("duration", 1) or 1), "soundplus:" + spot_id)
    after = timeline.GetMarkers() or {}
    present = {str(info.get("customData", "")): (int(frame), info) for frame, info in after.items()}
    added = moved = updated = removed = 0
    for spot_id, want in plan.items():
        hit = present.get("soundplus:" + spot_id)
        if not hit or hit[0] != int(want["frame"]) or _info_fields(hit[1]) != _marker_fields(want):
            if not any(f["id"] == spot_id for f in failures):
                failures.append({"id": spot_id, "frame": int(want["frame"]), "reason": "Not found on read-back"})
            continue
        if spot_id not in owned:
            added += 1
        elif owned[spot_id][0] != hit[0]:
            moved += 1
        else:
            updated += 1
    for spot_id in remove:
        if "soundplus:" + spot_id in present:
            failures.append({"id": spot_id, "reason": "Still present on read-back"})
        else:
            removed += 1
    for frame, info in editor.items():
        hit = after.get(frame)
        if not hit or str(hit.get("customData", "")) != str(info.get("customData", "")):
            failures.append({"frame": frame, "reason": "Editor marker changed during sync"})
    response.update({"ok": True, "added": added, "moved": moved, "updated": updated, "removed": removed,
                     "unchanged": len(unchanged), "skipped": len(conflicts) + len(failures),
                     "conflicts": conflicts, "failed": failures, "complete": not conflicts and not failures})


SIGNATURE_SETTINGS = ("timelineResolutionWidth", "timelineResolutionHeight", "timelineFrameRate",
                      "timelineOutputResolutionWidth", "timelineOutputResolutionHeight")
SIGNATURE_COVERS = ("project and timeline identity", "items, positions, source offsets and media",
                    "track and clip enable", "transform, crop, composite, opacity and retime properties",
                    "grade version, node count and node LUTs", "Fusion composition count",
                    "timeline resolution and frame rate")
SIGNATURE_MISSES = ("grade node parameter values", "Fusion composition contents", "effect/plugin parameters",
                    "media replaced on disk under the same media ID")


def _maybe(target, name, *args):
    method = getattr(target, name, None)
    if not callable(method):
        return None
    try:
        return method(*args)
    except Exception:
        return None


def timeline_signature(request, response):
    """A hash of what renders in [markIn, markOut] of the LINKED project/timeline (refused if another one
    is active): the edit plus the picture-affecting settings Resolve exposes to scripts. `covers` and
    `misses` say what it can and cannot detect, so a cached picture proxy can be detected as stale."""
    _, _, timeline, identity = same_target(request["target"])
    response.update(identity)
    first, last = int(request["markIn"]), int(request["markOut"])
    tracks, rows = [], []
    for kind in ("video", "audio", "subtitle"):
        for index in range(1, int(timeline.GetTrackCount(kind) or 0) + 1):
            tracks.append([kind, index, _maybe(timeline, "GetIsTrackEnabled", kind, index)])
            for item in timeline.GetItemListInTrack(kind, index) or []:
                start, end = int(item.GetStart()), int(item.GetEnd())
                if end <= first or start > last:
                    continue
                media = item.GetMediaPoolItem()
                row = [kind, index, start, end, item.GetName() or "", int(_maybe(item, "GetLeftOffset") or 0),
                       media.GetMediaId() if media else "", _maybe(item, "GetClipEnabled")]
                if kind == "video":
                    nodes = _maybe(item, "GetNumNodes")
                    nodes = nodes if isinstance(nodes, int) else 0
                    row += [_maybe(item, "GetProperty"), _maybe(item, "GetCurrentVersion"), nodes,
                            [_maybe(item, "GetLUT", n) for n in range(1, nodes + 1)],
                            _maybe(item, "GetFusionCompCount")]
                rows.append(row)
    settings = {key: str(_maybe(timeline, "GetSetting", key) or "") for key in SIGNATURE_SETTINGS}
    payload = {"version": 2, "project": identity["project"], "timeline": identity["timeline"],
               "settings": settings, "tracks": tracks, "items": sorted(rows, key=lambda r: json.dumps(r, default=str))}
    digest = hashlib.sha256(json.dumps(payload, sort_keys=True, default=str).encode()).hexdigest()
    response.update({"ok": True, "signature": digest, "items": len(rows), "covers": list(SIGNATURE_COVERS),
                     "misses": list(SIGNATURE_MISSES)})


def serve():
    """Persistent session: one JSON request per stdin line, one JSON response per stdout line."""
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        response = {"ok": False}
        try:
            request = json.loads(line)
            response["id"] = request.get("id")
            if request.get("operation") == "ping":
                response.update({"ok": True, "pong": True})
            else:
                dispatch(request, response)
        except Exception as error:
            response["error"] = str(error)
        sys.stdout.write(json.dumps(response) + "\n")
        sys.stdout.flush()


MARKER_COLORS = {"Blue", "Cyan", "Green", "Yellow", "Red", "Pink", "Purple", "Fuchsia", "Rose",
                 "Lavender", "Sky", "Mint", "Lemon", "Sand", "Cocoa", "Cream"}


def add_markers(request, response):
    """Publish design markers relative to a verified placement (recordFrame, absolute)."""
    _, _, timeline, identity = same_target(request["target"])
    response.update(identity)
    _, _, rate, _ = timing(timeline)
    start = timeline.GetStartFrame()
    require(isinstance(start, (float, int)), "Resolve timeline start is unavailable")
    record = int(request["recordFrame"])
    require(record >= start, "Marker anchor precedes the timeline start")
    color = request.get("color", "Sand")
    require(color in MARKER_COLORS, "Unsupported Resolve marker colour")
    markers = request.get("markers", [])
    require(isinstance(markers, list) and len(markers) <= 512, "Too many markers in one request")
    existing = timeline.GetMarkers() or {}
    added, skipped = [], []
    for marker in markers:
        seconds = float(marker["seconds"])
        require(seconds >= 0, "Marker precedes the transferred range")
        # Resolve marker frames are offsets from the timeline start on the record frame clock.
        offset = record - int(start) + int(round(Fraction(seconds).limit_denominator(1000000) * rate))
        name = str(marker.get("name", ""))[:128] or "SoundPlus marker"
        custom = "soundplus:" + str(marker.get("id", ""))[:64]
        if offset in existing:
            skipped.append({"id": marker.get("id"), "frame": offset, "reason": "A marker already exists there"})
            continue
        if timeline.AddMarker(offset, color, name, str(marker.get("note", ""))[:512], 1, custom):
            added.append({"id": marker.get("id"), "frame": offset})
        else:
            skipped.append({"id": marker.get("id"), "frame": offset, "reason": "Resolve rejected the marker"})
    # Verify by reading back: a marker counts only if Resolve now reports it with our custom data.
    after = timeline.GetMarkers() or {}
    verified = [m for m in added if after.get(m["frame"], {}).get("customData", "").startswith("soundplus:")]
    response.update({"ok": len(verified) == len(added), "added": verified, "skipped": skipped,
                     "timelineRate": str(rate)})
    require(len(verified) == len(added), "Resolve did not retain every added marker")


def dispatch(request, response):
    operation = request["operation"]
    if operation == "probe":
        _, _, timeline, identity = connect()
        timing(timeline)
        response.update(identity)
        response["ok"] = True
    elif operation == "place":
        place(request, response)
    elif operation == "markers":
        add_markers(request, response)
    elif operation == "capabilities":
        capabilities(response)
    elif operation == "timeline.read":
        read_timeline(request, response)
    elif operation == "playhead.get":
        get_playhead(response)
    elif operation == "playhead.set":
        set_playhead(request, response)
    elif operation == "timeline.export":
        export_timeline(request, response)
    elif operation == "timeline.import":
        import_timeline(request, response)
    elif operation == "replace":
        replace_item(request, response)
    elif operation == "render.proxy":
        render_proxy(request, response)
    elif operation == "markers.sync":
        sync_markers(request, response)
    elif operation == "timeline.signature":
        timeline_signature(request, response)
    else:
        raise RuntimeError("Unknown transfer request")


def main(source, destination):
    response = {"ok": False}
    try:
        dispatch(json.loads(Path(source).read_text()), response)
    except Exception as error:
        response["error"] = str(error)
    pending = destination + ".pending"
    with open(pending, "w") as file:
        json.dump(response, file)
        file.flush()
        os.fsync(file.fileno())
    os.replace(pending, destination)


if __name__ == "__main__":
    if sys.argv[1:] == ["--serve"]:
        serve()
    else:
        main(*sys.argv[1:])
