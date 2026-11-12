cmake_minimum_required(VERSION 3.22)
project(LogicRecorderPlugin VERSION 0.4.0 LANGUAGES C CXX OBJCXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
add_subdirectory(deps/JUCE EXCLUDE_FROM_ALL)
juce_add_plugin(Tape COMPANY_NAME "MKP Works" COMPANY_WEBSITE "https://mkpworks.com/" BUNDLE_ID local.sketchaudio.sketchtape
  PLUGIN_MANUFACTURER_CODE SkAu PLUGIN_CODE SkTp FORMATS AU PRODUCT_NAME "Sketch Tape"
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE COPY_PLUGIN_AFTER_BUILD FALSE)
option(SKETCH_INSTALL_AFTER_BUILD "Install the AU and refresh host registration" OFF)
if(SKETCH_INSTALL_AFTER_BUILD)
add_custom_command(TARGET Tape_AU POST_BUILD
  COMMAND /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/post-build-au.sh"
          "$<TARGET_BUNDLE_DIR:Tape_AU>"
  COMMENT "Signing, installing and refreshing Sketch Tape for Logic"
  VERBATIM)
else()
  add_custom_command(TARGET Tape_AU POST_BUILD COMMAND /usr/bin/codesign --force --sign - --timestamp=none "$<TARGET_BUNDLE_DIR:Tape_AU>" VERBATIM)
endif()
target_sources(Tape PRIVATE src/Plugin.cpp src/Editor.cpp src/CapturePanel.cpp src/CaptureLaunch.mm)
target_compile_definitions(Tape PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(Tape PRIVATE juce::juce_audio_processors juce::juce_audio_devices juce::juce_video)
add_library(recorder STATIC src/Recorder.cpp src/Storage.mm src/Timeline.mm src/MusicalMap.mm src/MarkerEdits.mm)
set_source_files_properties(src/MusicalMap.mm src/MarkerEdits.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(recorder PUBLIC src)
target_link_libraries(recorder PUBLIC "-framework Foundation")
target_link_libraries(Tape PRIVATE recorder)
enable_testing()
add_executable(engine_tests tests/Engine.cpp)
target_link_libraries(engine_tests PRIVATE recorder "-framework AudioToolbox")
add_test(NAME engine COMMAND engine_tests)
add_test(NAME long_caf COMMAND engine_tests --long)
add_executable(processor_tests tests/Processor.cpp)
target_include_directories(processor_tests PRIVATE deps/JUCE/modules src)
target_compile_definitions(processor_tests PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(processor_tests PRIVATE Tape recorder)
add_test(NAME processor COMMAND processor_tests)
add_executable(soak tests/Soak.cpp)
target_link_libraries(soak PRIVATE recorder)
add_executable(au_host tests/AUHost.mm)
target_link_libraries(au_host PRIVATE "-framework Cocoa" "-framework AudioToolbox" "-framework CoreAudioKit")
add_executable(recovery_tests tests/Recovery.cpp)
target_link_libraries(recovery_tests PRIVATE recorder)
add_test(NAME recovery COMMAND recovery_tests)

# The agent has no dependency from the AU and can be installed independently.
set(SKETCH_CAPTURE_APP "${CMAKE_BINARY_DIR}/Sketch Tape Capture.app")
set(SKETCH_CAPTURE_BIN "${SKETCH_CAPTURE_APP}/Contents/MacOS/SketchTapeCapture")
file(GLOB SKETCH_CAPTURE_SWIFT CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/companion/*.swift")
add_custom_command(OUTPUT "${SKETCH_CAPTURE_BIN}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${SKETCH_CAPTURE_APP}/Contents/MacOS"
  COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/companion/Info.plist" "${SKETCH_CAPTURE_APP}/Contents/Info.plist"
  COMMAND /usr/bin/xcrun swiftc -sdk "${CMAKE_OSX_SYSROOT}" -module-cache-path "${CMAKE_BINARY_DIR}/SwiftModuleCache" -target arm64-apple-macos14.0 -swift-version 5 -O
          ${SKETCH_CAPTURE_SWIFT} -o "${SKETCH_CAPTURE_BIN}"
  COMMAND /usr/bin/codesign --force --sign - --timestamp=none "${SKETCH_CAPTURE_APP}"
  DEPENDS ${SKETCH_CAPTURE_SWIFT} companion/Info.plist VERBATIM)
add_custom_target(capture_app ALL DEPENDS "${SKETCH_CAPTURE_BIN}")

add_executable(marker_tests tests/MarkerEdits.cpp)
target_link_libraries(marker_tests PRIVATE recorder)
add_test(NAME marker_edits COMMAND marker_tests)
