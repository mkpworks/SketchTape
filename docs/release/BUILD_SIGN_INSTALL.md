# Build, sign, install

## Local development

```sh
cd /Users/Shared/LogicRecorderPlugin
./scripts/build.sh
./deps/cmake-3.31.8-macos-universal/CMake.app/Contents/bin/ctest --test-dir build --output-on-failure
./scripts/install-local.sh
./scripts/install-library.sh
```

Manual contract tests (when CMake reconfigure is blocked by Xcode license):

```sh
# service_contracts, schema_migration, library_agent, analyzers, search_plan
# built via clang++ into build/*_tests — see Phase completion notes
```

Library agent binary target: `sketchtape_library_agent` (Unix-domain socket under Application Support).

## Validation

```sh
DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer auval -v aufx SkTp SkAu
```

Refresh registration after install: `scripts/refresh-au.command`.

## Signing / notarization

See `APPLE_SIGNING.md` and `scripts/release.sh` modes: `development`, `unsigned`, `signed`, `notarized`.  
**Blocked:** Developer ID and notarization credentials are not present on this machine (`IMPLEMENTATION_STATUS.md`).

## iOS

`mobile-ios/` sources require a new Xcode multiplatform target and provisioning. Not part of the macOS PKG yet.
