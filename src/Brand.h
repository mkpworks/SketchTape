#pragma once
// Single place for visible product and publisher names.
// Audio Unit type/subtype/manufacturer codes and recording folders stay unchanged.
namespace sketch::brand {
inline constexpr const char *productName = "SketchTape";
inline constexpr const char *productNameSpaced = "Sketch Tape"; // legacy folder / support path
inline constexpr const char *publisherName = "TorusHead";
inline constexpr const char *publisherWebsite = "https://mkpworks.com/";
inline constexpr const char *version = "0.5.0";
inline constexpr const char *bundleId = "local.sketchaudio.sketchtape";
inline constexpr const char *libraryBundleId = "local.sketchaudio.library";
inline constexpr const char *libraryUrlScheme = "sketchtape-library";
} // namespace sketch::brand
