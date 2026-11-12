# Transport controls rollback snapshot

Saved before this task's changes, November 8, 2026 (America/New_York).
The workspace has no Git repository. These are exact copies of the five modified source/test files.

To restore from /Users/Shared/LogicRecorderPlugin:

```sh
cp backups/transport-controls-before/Editor.cpp src/Editor.cpp
cp backups/transport-controls-before/TransportControls.h src/TransportControls.h
cp backups/transport-controls-before/Plugin.h src/Plugin.h
cp backups/transport-controls-before/Plugin.cpp src/Plugin.cpp
cp backups/transport-controls-before/Processor.cpp tests/Processor.cpp
```

Rebuild after restoring. This snapshot does not change the installed Audio Unit.
