# Put a sound on a cut

A short walkthrough for SoundPlus 0.2 on macOS. Use a clip of a door closing, a few recordings of doors, and optionally a note from an instrument. You can finish with a WAV without a model, account or connected video editor.

The next version adds **File**, **Edit**, **View**, **Track**, **Transport**, **Effects** and **Picture** to the Mac menu bar. Use **View** to switch workspaces. **Transport** controls the current Library preview or the shared design playback. Build 4 predates these changes.

## 1. Find the attack

Add a folder in **Library**, or drop it onto the window. To work with just one file, choose **Open sound**. The original stays where it is. Keep the drive connected while editing.

| In Library search | What you get |
| --- | --- |
| `door mono under 4s wav` | Mono WAV recordings matching door, shorter than four seconds |
| `rain stereo over 10 seconds` | Longer stereo recordings matching rain |
| `min:2 max:4` | Recordings from two through four seconds, including the boundaries |

**Filters** adds or removes a constraint. **Clear filters** keeps the search words. **Show all sounds** also resets the search and source scope. Character filters such as **Sharp attack** and **Short tail** depend on measured data.

Audition a recording. Mark the part you want on the waveform. The selection includes IN and ends just before OUT. Choose **Add to Edit**. For a simple audio-only export you can jump straight to step 5.

## 2. Put it on the frame

Use **Picture → Open video file**. Run **Detect cuts and hits**, then review the suggestions. If the reference starts a frame early, choose **Slip picture later 1 frame** before accepting. **Accept a single cue** lets you keep just the cut you want. **Accept proposals as spots** accepts the batch.

Select the audio clip, set its sync point at the impact, and use **Picture → Place clip sync on cue**. Use **Tools** to nudge the clip one frame earlier or later. A sync point that would push the start of the clip before zero needs a shorter lead-in or a later cue. If the overlap count appears, right-click where the clips overlap and choose **Select overlapping clip** to pick the one you intend to change.

Use **M** to mute a track and **S** to solo it. Drag the triangle at the top of a fade to move the end of the fade-in or the start of the fade-out. Hold **Shift** to pick the fade-out when the handles overlap.

| To change an audio clip | Gesture |
| --- | --- |
| Trim the source | Drag an edge below the fade handle. |
| Fit the sound to a cut and keep its pitch | Hold **Option** before dragging the right edge. Watch the duration and percentage. Hold **Command** as well to bypass snapping. Release to render, or press **Escape** to cancel the drag. |
| Copy in multitrack Edit | Option-drag the clip body. |
| Slip the source within a multitrack clip | Shift-Option-drag the clip body. In the layer canvas, use Option-drag on the body. |

Choose **Edit → Stretch Clip** to reveal **Stretch (keep pitch)** under **Controls → Mix**. Drag the slider to preview the new edge or type a percentage. The edge and slider share one duration. A two-second clip at 150% lasts three seconds. Set it to 125% and it lasts two and a half seconds. Double-click the slider to return to 100%. The adjacent **Rate / pitch linked** control changes playback speed and pitch together.

Use an unlocked audio clip outside a source pool. The duration range is 25–400%, subject to the timeline limit. The selected original audio can span up to ten minutes. Release to render. The track, effects and start stay in place, and the fades scale with duration. **Command-Z** undoes the edit. **Effects → Render stretched copy** separately creates a new clip and mutes the selected one.

Keep both the original recording and the **Design Tools** output folder. New edits reuse the verified original range, including later trims. When that original is unavailable, the last good render remains on the timeline. Older projects without a saved stretch origin use the current audio as 100%.

Use **Space** or **Play** to pause and resume. Edit, Perform, the MIDI editor and Deliver share the design playhead. Library auditions keep their own position and range. If you import notes before choosing an instrument, the audio in the mix can still play. Load a sample or instrument to hear the notes and complete the mix. Recorded takes replay from the start for accurate effect history.

**Command-K** searches commands. Try `open video`, `split`, `effects`, `piano roll` or `export wav`. Use the arrow keys and Return to run a command. Escape closes the search. **Command-S** saves the design.

## 3. Change the perspective

Expand a track’s automation lane and click its parameter. Search for an effect or control, such as `Filter` or `Low-pass`. The menu lists the effect and parameter before the clip and slot number. Changing the visible curve leaves the other enabled curves playing. The playhead crosses the clip, parameter selector and curve.

Open **Tools → Effects and plug-ins**. Check the heading above **Add effect**. Use the clip’s inserts for a single door sound, track inserts for every sound on that track, or master inserts for the mix.

Try **Thin walls** for the door in the next room. **Radio**, **Small room** and **Canyon** give other starting points. Adjust, bypass or undo the effect while comparing the same moment. **Tools → Print effects to new clips** offers separate offline operations.

## 4. Add a musical accent or a performance

- Choose **Tools → New MIDI instrument and piano roll**. Choose a sound for the instrument. Draw a C4, select it and use **Notes → Build minor triad**. The new notes are E-flat (D♯) and G. Use **Notes** to change the octave, length or velocity of the selection.
- With two free audio clips, try **Tools → Blend two free clips on empty pad**. Move on the pad to balance the sources. Pads A–D share a clock. Switching pads leaves the others playing. **Square Surround** in Edit moves a track in space.
- Keep the Audio and MIDI Instrument tracks separate. Expand a track’s automation lane to inspect the displayed parameter. Switching curves leaves other enabled automation playing.

## 5. Leave with the right file

In **Deliver**, check the output path, format and total duration. Three seconds of audio plus a one-second tail yields a four-second file. Set the fixed tail to zero only if it is safe to cut off the decay. **Play design** previews the live design. Choose **Render Design** for a new file.

Read the mix comparison and file check together. A valid checksum proves the file matches its saved receipt. An older version can pass that check. If the mix has changed, render again before dragging the current version.

For a direct transfer, use the **route** icon beside the drag control to check scope, destination and copy settings. The initial Edit scope is **Entire track**, even when one clip is selected. Choose **Selected clip** to isolate it. Check remembered choices before sending. Verify placement, timing and media after reopening the project in the receiving editor.

For a portable project, open **Edit → Project tools → Collect project**. Choose **Audio and cues only** to leave the movie out, or include the reference movie when you have rights to share it. Check each file before approving the copy. Reopen the collected folder on the intended system and check dependencies before delivery.

[Requirements](FILMMAKER_REQUIREMENTS.md) · [Verification and limits](FILMMAKER_BUILD.md)
