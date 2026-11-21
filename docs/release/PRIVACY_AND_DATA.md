# Privacy and data

- Audio and metadata stay on-device by default.
- CloudKit (when enabled) uses the user’s private database and quota; no SketchTape server account.
- External library sources are indexed in place; originals are never uploaded automatically.
- Diagnostics should avoid recording titles, notes, and absolute paths where practical.
- Uninstall must not silently delete `~/Music/Sketch Tape` recordings; document locations and ask before removal.
- Registration spool and catalogs live under `~/Library/Application Support/Sketch Tape/`.
