# Apple signing and notarization

Required only for public distribution.

## Identities

- Developer ID Application — signs `SketchTape.component` and `SketchTape Library.app`
- Developer ID Installer — signs the `.pkg`

Set:

```bash
export APPLE_TEAM_ID=XXXXXXXXXX
export APPLE_APPLICATION_IDENTITY="Developer ID Application: … (TEAMID)"
export APPLE_INSTALLER_IDENTITY="Developer ID Installer: … (TEAMID)"
```

Never commit certificates or private keys.

## Release modes

```bash
./scripts/release.sh unsigned 0.5.0    # local package, labeled not for public use
./scripts/release.sh signed 0.5.0      # requires Application + Installer identities
./scripts/release.sh notarized 0.5.0   # signed package + notarytool + stapler
```

Notarization uses `xcrun notarytool` with credentials already configured for the Apple ID / team (for example via `notarytool store-credentials`).

If credentials are missing, the script stops. It does not relabel a failed notarization as a shippable release.

## Verification

```bash
codesign --verify --deep --strict "SketchTape.component"
spctl --assess --type install "SketchTape-0.5.0-macOS.pkg"
xcrun stapler validate "SketchTape-0.5.0-macOS.pkg"
```
