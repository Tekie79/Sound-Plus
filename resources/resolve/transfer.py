"""SoundPlus local Resolve Studio bridge. One request and one durable JSON response."""
import hashlib
import json
import os
import re
import sys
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
            "The active Resolve project or timeline changed after Send")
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


def main(source, destination):
    response = {"ok": False}
    try:
        request = json.loads(Path(source).read_text())
        if request["operation"] == "probe":
            _, _, timeline, identity = connect()
            timing(timeline)
            response.update(identity)
            response["ok"] = True
        elif request["operation"] == "place":
            place(request, response)
        elif request["operation"] == "markers":
            add_markers(request, response)
        else:
            raise RuntimeError("Unknown transfer request")
    except Exception as error:
        response["error"] = str(error)
    pending = destination + ".pending"
    with open(pending, "w") as file:
        json.dump(response, file)
        file.flush()
        os.fsync(file.fileno())
    os.replace(pending, destination)


if __name__ == "__main__":
    main(*sys.argv[1:])
