# Dependency and distribution notices

**JUCE 9.0.5.** The build uses the official JUCE tag and verifies its commit. The original framework license and SPDX dependency inventory are preserved under `notices/`. The complete upstream notices accompany the unchanged checkout in `deps/JUCE/`. JUCE modules are offered under AGPLv3 or the JUCE commercial licence. Choosing a final source licence for Sketch Tape is pending. [Pinned JUCE source](https://github.com/juce-framework/JUCE/tree/d60b7a78030661574a615b586d9325ba7a7fa7dd) · [JUCE 9 licence](https://juce.com/legal/juce-9-licence/)

The JUCE 9 EULA reviewed on November 6, 2026 lists Starter as free with an annual revenue or funding limit of US$20,000 over the preceding 12 months. For individuals, the calculation concerns revenue or funding from their framework use. For a company, it concerns total revenue or funding of the entity and its affiliates. Check the licence holder, seat requirements and chosen licensing route before public distribution. The prototype does not determine eligibility. [JUCE 9 EULA §§1.2–1.2.1](https://juce.com/legal/juce-9-licence/)

**CMake 3.31.8.** The macOS universal archive is a build tool staged inside the workspace. Its copyright notice is under `notices/`, and its third-party notices remain with the distribution in `deps/`. [Kitware release](https://github.com/Kitware/CMake/releases/tag/v3.31.8)

**Apple platform components.** Xcode, its SDK, the system C++ runtime, AudioToolbox, AppKit and Foundation are Apple platform dependencies. Local ad hoc signing supports testing. Public Developer ID signing and notarization are separate distribution steps.

## WavPack 5.8.1

The portable PCM encoder/decoder is statically linked from `third_party/wavpack`.
Source: https://www.wavpack.com/wavpack-5.8.1.tar.xz
License: BSD, reproduced in `third_party/wavpack/COPYING`.
Source archive SHA-256 and local build details: `third_party/wavpack/ORIGIN.md`.
