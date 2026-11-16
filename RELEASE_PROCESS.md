# SketchTape release process

## Version

One version string for the Audio Unit, Library, installer, and update manifest. Defined in `CMakeLists.txt` (`project(... VERSION 0.5.0)`) and `src/Brand.h`.

## Daily development

```bash
./scripts/build.sh
./scripts/install-local.sh
./scripts/install-library.sh
```

`SKETCHTAPE_DEVELOPMENT` defaults on, so all features stay available.

## Public package

```bash
./scripts/release.sh unsigned 0.5.0     # sanity-check packaging
./scripts/release.sh notarized 0.5.0    # when Apple credentials exist
```

Outputs land in `build/release/`:

- `SketchTape-{version}-macOS.pkg`
- `.sha256`
- `update-manifest.template.json`
- `GUMROAD_CHECKLIST.txt`

## After packaging

1. Install the package on a clean Mac or a second user account.
2. Confirm Logic lists **Audio Units → TorusHead → SketchTape**.
3. Confirm recordings still appear under `~/Music/Sketch Tape`.
4. Activate a Pro key (or mock) and relaunch offline.
5. Upload the installer to Gumroad Free and Pro.
6. Publish the update manifest if used.
