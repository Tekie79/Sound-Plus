"""Focused tests for Fairlight active-track timing without an open Resolve project."""

import hashlib
import json
import importlib.util
import tempfile
import unittest
from fractions import Fraction
from pathlib import Path
from unittest.mock import Mock, patch


spec = importlib.util.spec_from_file_location(
    "resolve_transfer", Path(__file__).resolve().parents[1] / "resources/resolve/transfer.py"
)
bridge = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bridge)


class FairlightDurationTests(unittest.TestCase):
    def test_active_track_uses_timeline_samples(self):
        for source_rate, timeline_rate in ((44100, 48000), (48000, 48000), (96000, 48000), (48000, 96000)):
            with self.subTest(source_rate=source_rate, timeline_rate=timeline_rate):
                timeline = Mock()
                values = {"timelineSampleRate": str(timeline_rate), "timelineFrameRate": "24",
                          "timelineDropFrameTimecode": "0"}
                timeline.GetSetting.side_effect = values.__getitem__
                timeline.GetCurrentTimecode.return_value = "00:00:01:00"
                timeline.GetStartTimecode.return_value = "00:00:00:00"
                timeline.GetStartFrame.return_value = 0
                timeline.GetTrackCount.return_value = 1
                timeline.GetIsTrackLocked.return_value = False
                item = Mock()
                item.GetUniqueId.return_value = "placement"
                timeline.GetItemListInTrack.side_effect = [[], [], [item]]
                resolve = Mock()
                resolve.GetCurrentPage.return_value = "fairlight"
                project = Mock()
                response = {}
                identity = {"project": "test-project", "timeline": "test-timeline"}
                with tempfile.TemporaryDirectory() as folder:
                    source = Path(folder) / "owned-fixture.wav"
                    source.write_bytes(b"stub; the receiver's media verification is mocked")
                    request = {"path": str(source), "layout": {"id": "mono-v1", "roles": ["C"]},
                               "sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
                               "rate": source_rate, "samples": source_rate, "target": identity}
                    with patch.object(bridge, "same_target", return_value=(resolve, project, timeline, identity)), \
                         patch.object(bridge, "verify_placement") as verify:
                        bridge.place(request, response)
                        self.assertEqual(verify.call_args.args[4:6], (24, Fraction(24)))
                    project.InsertAudioToCurrentTrackAtPlayhead.assert_called_once_with(
                        str(source.resolve()), 0, timeline_rate
                    )
                self.assertEqual(response["timelineSampleRate"], timeline_rate)
                self.assertEqual(response["insertDurationSamples"], timeline_rate)

    def test_fractional_conversion_covers_last_sample(self):
        timeline = Mock()
        timeline.GetSetting.return_value = "48000"
        self.assertEqual(bridge.fairlight_duration(timeline, 1001, 44100), (48000, 1090))

    def test_missing_timeline_rate_is_refused(self):
        timeline = Mock()
        for value in ("", None, "0", "unknown"):
            with self.subTest(value=value):
                timeline.GetSetting.return_value = value
                with self.assertRaisesRegex(RuntimeError, "timeline sample rate"):
                    bridge.fairlight_duration(timeline, 44100, 44100)


class MarkerTests(unittest.TestCase):
    def timeline(self):
        timeline = Mock()
        values = {"timelineFrameRate": "25", "timelineDropFrameTimecode": "0"}
        timeline.GetSetting.side_effect = values.__getitem__
        timeline.GetCurrentTimecode.return_value = "01:00:00:00"
        timeline.GetStartTimecode.return_value = "01:00:00:00"
        timeline.GetStartFrame.return_value = 90000
        store = {}

        def add(frame, color, name, note, duration, custom):
            store[frame] = {"color": color, "name": name, "customData": custom}
            return True

        timeline.AddMarker.side_effect = add
        timeline.GetMarkers.side_effect = lambda: dict(store)
        return timeline, store

    def test_markers_follow_the_verified_placement(self):
        timeline, store = self.timeline()
        identity = {"project": "p", "timeline": "t"}
        request = {"target": identity, "recordFrame": 90050,
                   "markers": [{"id": "m1", "name": "Hit", "seconds": 0}, {"id": "m2", "name": "Tail", "seconds": 2.0}]}
        response = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, identity)):
            bridge.add_markers(request, response)
        self.assertTrue(response["ok"])
        self.assertEqual(sorted(store), [50, 100])  # Offsets from the timeline start at 25 fps.
        self.assertEqual(store[50]["customData"], "soundplus:m1")

    def test_existing_marker_is_skipped_not_replaced(self):
        timeline, store = self.timeline()
        store[50] = {"customData": "user"}
        identity = {"project": "p", "timeline": "t"}
        response = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, identity)):
            bridge.add_markers({"target": identity, "recordFrame": 90050,
                                "markers": [{"id": "m1", "name": "Hit", "seconds": 0}]}, response)
        self.assertEqual(store[50], {"customData": "user"})
        self.assertEqual(len(response["skipped"]), 1)

    def test_bad_colour_is_refused(self):
        timeline, _ = self.timeline()
        identity = {"project": "p", "timeline": "t"}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, identity)):
            with self.assertRaisesRegex(RuntimeError, "colour"):
                bridge.add_markers({"target": identity, "recordFrame": 90050, "color": "Ultraviolet",
                                    "markers": []}, {})


class BridgeV2Tests(unittest.TestCase):
    identity = {"project": "p", "timeline": "t"}

    def timeline(self, rate="24", start_tc="01:00:00:00", start=86400, cursor="01:00:02:00"):
        timeline = Mock()
        values = {"timelineFrameRate": rate, "timelineDropFrameTimecode": "0"}
        timeline.GetSetting.side_effect = values.__getitem__
        timeline.GetStartTimecode.return_value = start_tc
        timeline.GetStartFrame.return_value = start
        timeline.GetEndFrame.return_value = start + 1000
        state = {"cursor": cursor}
        timeline.GetCurrentTimecode.side_effect = lambda: state["cursor"]

        def set_tc(code):
            state["cursor"] = code
            return True

        timeline.SetCurrentTimecode.side_effect = set_tc
        timeline.GetName.return_value = "Reel"
        return timeline

    def test_drop_frame_timecode_round_trip(self):
        for nominal, drop in ((30, True), (60, True), (24, False)):
            for frame in range(0, nominal * 3600, 101):
                self.assertEqual(bridge.timecode_frame(bridge.frame_timecode(frame, nominal, drop), nominal, drop), frame)

    def test_read_timeline_reports_clock_and_markers(self):
        timeline = self.timeline()
        timeline.GetMarkers.return_value = {48: {"name": "Door", "color": "Red", "duration": 1, "customData": "x"}}
        project = Mock()
        project.GetName.return_value = "Show"
        response = {}
        with patch.object(bridge, "connect", return_value=(None, project, timeline, self.identity)):
            bridge.read_timeline({}, response)
        self.assertEqual(response["timing"]["playheadFrame"], 86448)
        self.assertEqual((response["timing"]["rateNum"], response["timing"]["rateDen"]), (24, 1))
        self.assertEqual(response["markers"][0], {"frame": 48, "name": "Door", "note": "", "color": "Red",
                                                  "duration": 1, "customData": "x"})

    def test_set_playhead_moves_and_verifies(self):
        timeline = self.timeline()
        response = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.set_playhead({"target": self.identity, "frame": 86400 + 24 * 75 + 5}, response)
        self.assertTrue(response["ok"])
        self.assertEqual(response["timecode"], "01:01:15:05")

    def test_set_playhead_detects_refusal(self):
        timeline = self.timeline()
        timeline.SetCurrentTimecode.side_effect = lambda code: True  # Claims success, never moves.
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            with self.assertRaisesRegex(RuntimeError, "did not move"):
                bridge.set_playhead({"target": self.identity, "frame": 90000}, {})

    def test_replace_keeps_position_or_fails(self):
        with tempfile.TemporaryDirectory() as folder:
            new = Path(folder) / "v002.wav"
            new.write_bytes(b"new version")
            digest = hashlib.sha256(new.read_bytes()).hexdigest()
            media = Mock()
            paths = {"File Path": "/old/v001.wav"}
            media.GetClipProperty.side_effect = lambda: dict(paths)

            def replace(path):
                paths["File Path"] = path
                return True

            media.ReplaceClip.side_effect = replace
            item = Mock()
            item.GetUniqueId.return_value = "item-1"
            item.GetStart.return_value = 86500
            item.GetEnd.return_value = 86600
            item.GetMediaPoolItem.return_value = media
            timeline = Mock()
            timeline.GetTrackCount.return_value = 1
            timeline.GetItemListInTrack.return_value = [item]
            media.GetMediaId.return_value = "m1"
            project = Mock()
            project.GetTimelineCount.return_value = 1
            project.GetTimelineByIndex.return_value = timeline
            timeline.GetTrackCount.side_effect = lambda kind: 1 if kind == "audio" else 0
            response = {}
            with patch.object(bridge, "same_target", return_value=(None, project, timeline, self.identity)):
                bridge.replace_item({"target": self.identity, "item": "item-1", "path": str(new), "sha256": digest},
                                    response)
            self.assertTrue(response["ok"])
            self.assertEqual(response["previousPath"], "/old/v001.wav")
            item.GetEnd.return_value = 86580  # Resolve shortened the item: must not be reported as success.
            paths["File Path"] = "/old/v001.wav"
            with patch.object(bridge, "same_target", return_value=(None, project, timeline, self.identity)):
                with self.assertRaisesRegex(RuntimeError, "position, length or track"):
                    item.GetEnd.side_effect = [86600, 86580]
                    bridge.replace_item({"target": self.identity, "item": "item-1", "path": str(new),
                                         "sha256": digest}, {})

    def test_replace_refuses_shared_media(self):
        with tempfile.TemporaryDirectory() as folder:
            new = Path(folder) / "v2.wav"
            new.write_bytes(b"v2")
            media = Mock()
            media.GetMediaId.return_value = "shared"
            items = []
            for uid in ("a", "b"):  # The same media used twice (e.g. two imported timelines).
                item = Mock()
                item.GetUniqueId.return_value = uid
                item.GetStart.return_value, item.GetEnd.return_value = 10, 20
                item.GetMediaPoolItem.return_value = media
                items.append(item)
            timeline = Mock()
            timeline.GetTrackCount.side_effect = lambda kind: 1 if kind == "audio" else 0
            timeline.GetItemListInTrack.return_value = items
            project = Mock()
            project.GetTimelineCount.return_value = 1
            project.GetTimelineByIndex.return_value = timeline
            with patch.object(bridge, "same_target", return_value=(None, project, timeline, self.identity)):
                with self.assertRaisesRegex(RuntimeError, "used 2 times"):
                    bridge.replace_item({"target": self.identity, "item": "a", "path": str(new),
                                         "sha256": hashlib.sha256(b"v2").hexdigest()}, {})
            media.ReplaceClip.assert_not_called()

    def render_project(self, status="Complete", write=True, folder=None, name="proxy"):
        project = Mock()
        project.GetRenderCodecs.return_value = {"H.264": "H264"}
        project.SaveAsNewRenderPreset.return_value = True
        project.SetCurrentRenderFormatAndCodec.return_value = True
        project.SetRenderSettings.return_value = True
        project.AddRenderJob.return_value = "job-1"

        def start(jobs, interactive):
            if write:
                (Path(folder) / (name + ".mov")).write_bytes(b"mov")
            return True

        project.StartRendering.side_effect = start
        project.IsRenderingInProgress.return_value = False
        project.GetRenderJobStatus.return_value = {"JobStatus": status}
        project.LoadRenderPreset.return_value = True
        timeline = Mock()
        timeline.GetStartFrame.return_value = 86400
        timeline.GetEndFrame.return_value = 90000
        return project, timeline

    def test_render_proxy_restores_settings_and_cleans_up(self):
        with tempfile.TemporaryDirectory() as folder:
            project, timeline = self.render_project(folder=folder)
            response = {}
            request = {"target": self.identity, "markIn": 86400, "markOut": 86640, "folder": folder, "name": "proxy"}
            with patch.object(bridge, "same_target", return_value=(None, project, timeline, self.identity)):
                bridge.render_proxy(request, response)
            self.assertTrue(response["ok"] and response["settingsRestored"])
            preset = project.SaveAsNewRenderPreset.call_args.args[0]
            project.LoadRenderPreset.assert_called_once_with(preset)
            project.DeleteRenderPreset.assert_called_once_with(preset)
            project.DeleteRenderJob.assert_called_once_with("job-1")
            settings = project.SetRenderSettings.call_args.args[0]
            self.assertEqual((settings["MarkIn"], settings["MarkOut"], settings["SelectAllFrames"]), (86400, 86640, False))

    def test_render_proxy_returns_to_the_editors_page(self):
        # Found live (UT-REV-02): rendering leaves Resolve on Deliver, which blocks every later sync call.
        with tempfile.TemporaryDirectory() as folder:
            project, timeline = self.render_project(folder=folder)
            resolve = Mock()
            pages = ["edit"]
            resolve.GetCurrentPage.side_effect = lambda: pages[-1]
            resolve.OpenPage.side_effect = lambda page: pages.append(page) or True
            write = project.StartRendering.side_effect
            project.StartRendering.side_effect = lambda *a: pages.append("deliver") or write(*a)
            response = {}
            with patch.object(bridge, "same_target", return_value=(resolve, project, timeline, self.identity)):
                bridge.render_proxy({"target": self.identity, "markIn": 86400, "markOut": 86500, "folder": folder,
                                     "name": "proxy"}, response)
            self.assertEqual(pages[-1], "edit")
            self.assertTrue(response["pageRestored"])

    def test_render_proxy_failure_still_restores(self):
        with tempfile.TemporaryDirectory() as folder:
            project, timeline = self.render_project(status="Failed", write=False, folder=folder)
            response = {}
            with patch.object(bridge, "same_target", return_value=(None, project, timeline, self.identity)):
                with self.assertRaisesRegex(RuntimeError, "Failed"):
                    bridge.render_proxy({"target": self.identity, "markIn": 86400, "markOut": 86500,
                                         "folder": folder, "name": "proxy"}, response)
            self.assertTrue(response["settingsRestored"])
            project.DeleteRenderJob.assert_called_once_with("job-1")
            project.DeleteRenderPreset.assert_called_once()

    def test_render_proxy_refuses_out_of_range_and_existing(self):
        with tempfile.TemporaryDirectory() as folder:
            project, timeline = self.render_project(folder=folder)
            (Path(folder) / "taken.mov").write_bytes(b"x")
            with patch.object(bridge, "same_target", return_value=(None, project, timeline, self.identity)):
                with self.assertRaisesRegex(RuntimeError, "outside"):
                    bridge.render_proxy({"target": self.identity, "markIn": 1, "markOut": 2, "folder": folder,
                                         "name": "p"}, {})
                with self.assertRaisesRegex(RuntimeError, "already exists"):
                    bridge.render_proxy({"target": self.identity, "markIn": 86400, "markOut": 86500,
                                         "folder": folder, "name": "taken"}, {})
            project.SaveAsNewRenderPreset.assert_not_called()

    def marker_timeline(self, markers):
        timeline = Mock()
        store = dict(markers)

        def add(frame, color, name, note, duration, custom):
            if frame in store:
                return False
            store[frame] = {"color": color, "name": name, "note": note, "customData": custom}
            return True

        def delete(custom):
            hits = [f for f, info in store.items() if info.get("customData") == custom]
            for f in hits:
                del store[f]
            return bool(hits)

        timeline.GetMarkers.side_effect = lambda: dict(store)
        timeline.AddMarker.side_effect = add
        timeline.DeleteMarkerByCustomData.side_effect = delete
        return timeline, store

    def test_marker_sync_touches_only_soundplus_markers(self):
        editor = {10: {"name": "Editor note", "customData": "", "color": "Red"},
                  20: {"name": "Old", "customData": "soundplus:a", "color": "Sand"},
                  30: {"name": "Gone", "customData": "soundplus:b", "color": "Sand"},
                  40: {"name": "Editor owned", "customData": "editor:x", "color": "Blue"}}
        timeline, store = self.marker_timeline(editor)
        response = {}
        request = {"target": self.identity, "markers": [
            {"id": "a", "frame": 25, "name": "Old", "color": "Sand"},      # moved
            {"id": "c", "frame": 50, "name": "New", "color": "Cyan"},      # added
            {"id": "d", "frame": 10, "name": "Clash", "color": "Cyan"}]}   # editor marker already there
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers(request, response)
        self.assertEqual((response["added"], response["moved"], response["removed"], response["skipped"]), (1, 1, 1, 1))
        self.assertEqual(store[10]["name"], "Editor note")          # never overwritten
        self.assertEqual(store[40]["customData"], "editor:x")       # never removed
        self.assertEqual(store[25]["customData"], "soundplus:a")
        self.assertNotIn(30, store)

    def test_marker_conflict_keeps_both_markers(self):
        # SP-05: moving a SoundPlus marker onto an editor marker's frame leaves both where they are.
        timeline, store = self.marker_timeline({20: {"name": "Hit", "note": "", "color": "Sand", "customData": "soundplus:a"},
                                                40: {"name": "Editor", "note": "", "color": "Red", "customData": ""}})
        response = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers({"target": self.identity, "markers": [{"id": "a", "frame": 40, "name": "Hit"}]}, response)
        self.assertEqual(store[20]["customData"], "soundplus:a")
        self.assertEqual(store[40]["name"], "Editor")
        self.assertEqual((response["moved"], response["skipped"], response["complete"]), (0, 1, False))
        self.assertEqual(response["conflicts"][0]["reason"], "editor marker")

    def test_marker_conflict_chain_blocks_other_moves(self):
        # A marker that must stay put still occupies its frame for other spots.
        timeline, store = self.marker_timeline({20: {"name": "A", "note": "", "color": "Sand", "customData": "soundplus:a"},
                                                30: {"name": "B", "note": "", "color": "Sand", "customData": "soundplus:b"},
                                                40: {"name": "Editor", "note": "", "color": "Red", "customData": ""}})
        response = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers({"target": self.identity, "markers": [{"id": "a", "frame": 40, "name": "A"},
                                                                      {"id": "b", "frame": 20, "name": "B"}]}, response)
        self.assertEqual((store[20]["customData"], store[30]["customData"]), ("soundplus:a", "soundplus:b"))
        self.assertEqual(len(response["conflicts"]), 2)
        self.assertFalse(response["complete"])

    def test_marker_note_and_colour_changes_persist(self):
        timeline, store = self.marker_timeline({20: {"name": "Hit", "note": "old", "color": "Sand", "customData": "soundplus:a"}})
        response = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers({"target": self.identity,
                                 "markers": [{"id": "a", "frame": 20, "name": "Hit", "note": "new", "color": "Cyan"}]},
                                response)
        self.assertEqual((store[20]["note"], store[20]["color"]), ("new", "Cyan"))
        self.assertEqual((response["updated"], response["complete"]), (1, True))
        again = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers({"target": self.identity,
                                 "markers": [{"id": "a", "frame": 20, "name": "Hit", "note": "new", "color": "Cyan"}]},
                                again)
        self.assertEqual((again["unchanged"], again["updated"], again["complete"]), (1, 0, True))

    def test_marker_failure_stays_visible_and_restores(self):
        timeline, store = self.marker_timeline({20: {"name": "Hit", "note": "", "color": "Sand", "customData": "soundplus:a"}})
        add = timeline.AddMarker.side_effect
        calls = []

        def flaky(frame, *rest):
            calls.append(frame)
            return False if frame == 25 else add(frame, *rest)
        timeline.AddMarker.side_effect = flaky
        response = {}
        request = {"target": self.identity, "markers": [{"id": "a", "frame": 25, "name": "Hit"}]}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers(request, response)
        self.assertFalse(response["complete"])
        self.assertEqual(store[20]["customData"], "soundplus:a")  # Restored, not lost.
        timeline.AddMarker.side_effect = add
        retry = {}
        with patch.object(bridge, "same_target", return_value=(None, None, timeline, self.identity)):
            bridge.sync_markers(request, retry)
        self.assertEqual((retry["moved"], retry["complete"]), (1, True))
        self.assertEqual(store[25]["customData"], "soundplus:a")

    def signature_timeline(self, start=100, enabled=True, zoom=1.0):
        item = Mock()
        item.GetStart.return_value, item.GetEnd.return_value = start, start + 48
        item.GetName.return_value = "Shot"
        item.GetLeftOffset.return_value = 0
        item.GetMediaPoolItem.return_value.GetMediaId.return_value = "m1"
        item.GetClipEnabled.return_value = True
        item.GetProperty.return_value = {"ZoomX": zoom, "Opacity": 100.0}
        item.GetCurrentVersion.return_value = {"versionName": "Version 1", "versionType": 0}
        item.GetNumNodes.return_value = 1
        item.GetLUT.return_value = ""
        item.GetFusionCompCount.return_value = 0
        t = Mock()
        t.GetTrackCount.side_effect = lambda kind: 1 if kind == "video" else 0
        t.GetItemListInTrack.return_value = [item]
        t.GetIsTrackEnabled.return_value = enabled
        t.GetSetting.side_effect = lambda key: {"timelineFrameRate": "24"}.get(key, "1920")
        return t

    def signature(self, timeline, identity=None):
        response = {}
        identity = identity or self.identity
        with patch.object(bridge, "connect", return_value=(None, None, timeline, identity)):
            bridge.timeline_signature({"target": self.identity, "markIn": 0, "markOut": 500}, response)
        return response

    def test_signature_changes_when_edit_changes(self):
        sigs = [self.signature(self.signature_timeline(start))["signature"] for start in (100, 100, 101)]
        self.assertEqual(sigs[0], sigs[1])
        self.assertNotEqual(sigs[1], sigs[2])

    def test_signature_covers_picture_settings(self):
        # SP-04: track enable and supported transform changes invalidate a cached proxy.
        base = self.signature(self.signature_timeline())
        self.assertNotEqual(base["signature"], self.signature(self.signature_timeline(enabled=False))["signature"])
        self.assertNotEqual(base["signature"], self.signature(self.signature_timeline(zoom=1.1))["signature"])
        self.assertIn("track and clip enable", base["covers"])
        self.assertIn("grade node parameter values", base["misses"])

    def test_signature_refuses_other_project_or_timeline(self):
        # SP-04: an identical edit in another project/timeline is refused, not reported as a match.
        for other in ({"project": "Q", "timeline": self.identity["timeline"]},
                      {"project": self.identity["project"], "timeline": "T2"}):
            with self.assertRaisesRegex(RuntimeError, "changed"):
                self.signature(self.signature_timeline(), identity=dict(other, resolveVersion="21"))

    def test_import_refuses_name_collision(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "spots.fcpxml"
            path.write_text("<fcpxml/>")
            project = Mock()
            existing = Mock()
            existing.GetName.return_value = "Spots"
            project.GetTimelineCount.return_value = 1
            project.GetTimelineByIndex.return_value = existing
            request = {"target": self.identity, "path": str(path), "timelineName": "Spots", "clips": 1,
                       "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            with patch.object(bridge, "same_target", return_value=(None, project, Mock(), self.identity)):
                with self.assertRaisesRegex(RuntimeError, "already exists"):
                    bridge.import_timeline(request, {})
            project.GetMediaPool.return_value.ImportTimelineFromFile.assert_not_called()

    def test_serve_answers_each_line_with_its_id(self):
        import io
        lines = io.StringIO('{"id": 7, "operation": "ping"}\n{"id": 8, "operation": "nope"}\n')
        out = io.StringIO()
        with patch.object(bridge.sys, "stdin", lines), patch.object(bridge.sys, "stdout", out):
            bridge.serve()
        replies = [json.loads(line) for line in out.getvalue().splitlines()]
        self.assertEqual(replies[0], {"ok": True, "id": 7, "pong": True})
        self.assertEqual((replies[1]["id"], replies[1]["ok"]), (8, False))


if __name__ == "__main__":
    unittest.main()
