# SketchTape distribution

Publisher: **TorusHead**  
Product: **SketchTape** (one binary for Free and Pro)

## Artifacts

| Artifact | Destination |
| --- | --- |
| `SketchTape.component` | `/Library/Audio/Plug-Ins/Components/` (installer) or `~/Library/Audio/Plug-Ins/Components/` (local install) |
| `SketchTape Library.app` | `/Applications/` (installer) or `~/Applications/` (local install) |

Local development still uses `./scripts/build.sh` and `./scripts/install-local.sh`.

## Identity that must not change

- Audio Unit type / subtype / manufacturer: `aufx` / `SkTp` / `SkAu`
- Bundle id: `local.sketchaudio.sketchtape`
- Recording library folder: `~/Music/Sketch Tape`
- Application Support: `~/Library/Application Support/Sketch Tape`

Visible names (`SketchTape`, `TorusHead`) come from `src/Brand.h`.

## Free and Pro

Both editions ship in the same installer. Pro is unlocked at runtime by a Gumroad license key. Feature availability is controlled by `src/Features.h`. Until product tiers are decided, every registered feature is enabled for Free and Pro in development builds.

## License storage

`~/Library/Application Support/Sketch Tape/license-v1.json` (mode 0600)  
`~/Library/Application Support/Sketch Tape/license-config.json` (copy from `config/license-config.example.json`)

## Update checking

Optional HTTPS JSON manifest URL in `license-config.json` → `updateManifestUrl`. Settings → Check for Updates opens the public download URL when a newer version is advertised. Updates are never applied over a running Audio Unit.
