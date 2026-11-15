# Mark, capture and review with Sketch Tape

Build with `./scripts/build.sh`. The build signs both bundles in `build/` and does not touch your installed AU. Save and quit Logic before updating, then run:

```sh
./scripts/install-local.sh
./scripts/install-capture.sh
```

Open Logic and look for **Audio Units → MKP Works → Sketch Tape** on an insert slot. If an older component is still listed, rescan Sketch Tape in Plug-in Manager. The capture installer places a background app in your Applications folder. The plugin launches it on the first capture action. You can use audio and markers without installing it. For camera and desktop capture, allow **Sketch Tape Capture** under **System Settings → Privacy & Security → Camera** and **Screen & System Audio Recording** when prompted. Reopen the helper if macOS asks. Neither desktop nor camera tracks record audio.

1. **Record and mark.** Choose Free Record or Follow Transport, then use the red Record button. **MARK NOW** marks the current tape position or the review cursor.
2. **Review markers.** Pause or disarm capture to reveal playback controls. Use **Previous** and **Next** to cue markers and **Preview Mark** to play the cycle pass or up to four seconds on each side. The **Markers** menu lets you rename, delete, move, annotate, or recolor a marker. **Undo** and **Redo** work across reopened sessions. Use ⌘Z and ⇧⌘Z with plug-in focus in playback.
3. **Take a snapshot.** Expand **Video & Capture**, choose **Region**, **Display**, or **Window**, and select the target. To populate a device list, use **Refresh sources** in the corresponding menu. In Region mode, choose the display before clicking **Set Region**. Move and resize the outline on that display, then choose **Save & Hide** or **Lock Outline** to leave it visible and click-through. Reopen **Set Region** to adjust or hide it. Put the effect inside the outline and press **SNAPSHOT** in the AU. The button also works with the panel collapsed. Each snapshot needs a desktop image to succeed; camera permission does not substitute for screen permission.
4. **Record video.** In the same panel, choose **Desktop**, **Camera**, or **Camera + Desktop**, then select the camera and desktop source you want. **Camera Preview** is optional. Start audio first, wait for its counter to move, and click **Start Video**. Collapse the panel if you want: the compact indicator shows when video is active. Click **Stop Video** to finalize. Ending the audio tape by starting a new tape or closing the project also finalizes active video. The AU’s Record button pauses or disarms capture so you can resume it; use **Stop Video** separately if you want to end video at that point.
5. **Review media and export.** Open **Review Media** in the panel. Choose a snapshot to see it, or click a green diamond in the waveform ruler. Choose a video to play alongside the audio preview. To render an MP4, select audio in the waveform and choose **Export Video** and a layout. Use **Cancel Export** to stop the export. **Save Selection** and **Drag Audio into Project** still export WAV as before.

When copying a tape to another machine, copy the whole folder, including its `Media` directory and JSON sidecars. You can open existing tapes without an import or conversion. See [Architecture](../ARCHITECTURE.md) for timing, migration and limitations and [Validation](../VALIDATION.md) for the live hardware checklist.
