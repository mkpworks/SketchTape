cmake_minimum_required(VERSION 3.22)
project(LogicRecorderPlugin VERSION 0.5.0 LANGUAGES C CXX OBJCXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0)
add_subdirectory(deps/JUCE EXCLUDE_FROM_ALL)

set(SKETCH_PRODUCT_NAME "SketchTape")
set(SKETCH_PUBLISHER_NAME "TorusHead")
set(SKETCH_PUBLISHER_WEBSITE "https://mkpworks.com/")
option(SKETCHTAPE_DEVELOPMENT "Enable all features and developer edition overrides" ON)
option(SKETCH_INSTALL_AFTER_BUILD "Install the AU and refresh host registration" OFF)

juce_add_plugin(Tape COMPANY_NAME "${SKETCH_PUBLISHER_NAME}" COMPANY_WEBSITE "${SKETCH_PUBLISHER_WEBSITE}"
  BUNDLE_ID local.sketchaudio.sketchtape
  PLUGIN_MANUFACTURER_CODE SkAu PLUGIN_CODE SkTp FORMATS AU PRODUCT_NAME "${SKETCH_PRODUCT_NAME}"
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE COPY_PLUGIN_AFTER_BUILD FALSE
  CAMERA_PERMISSION_ENABLED TRUE
  CAMERA_PERMISSION_TEXT "SketchTape records the camera you select alongside the audio take."
  PLIST_TO_MERGE "${CMAKE_CURRENT_SOURCE_DIR}/config/au-permissions.plist")
file(GLOB_RECURSE SKETCH_LIBRARY_WEB CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/library/Web/*")
if(SKETCH_INSTALL_AFTER_BUILD)
add_custom_command(TARGET Tape_AU POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_DIR:Tape_AU>/Contents/Resources"
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/library/Web" "$<TARGET_BUNDLE_DIR:Tape_AU>/Contents/Resources/Web"
  COMMAND /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/post-build-au.sh"
          "$<TARGET_BUNDLE_DIR:Tape_AU>"
  COMMENT "Embedding workspace, signing, installing and refreshing SketchTape for Logic"
  VERBATIM)
else()
  add_custom_command(TARGET Tape_AU POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_DIR:Tape_AU>/Contents/Resources"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/library/Web" "$<TARGET_BUNDLE_DIR:Tape_AU>/Contents/Resources/Web"
    COMMAND /bin/bash -c "/usr/libexec/PlistBuddy -c 'Add :NSScreenCaptureUsageDescription string SketchTape records a selected screen area alongside the audio take.' \"$<TARGET_BUNDLE_DIR:Tape_AU>/Contents/Info.plist\" 2>/dev/null || /usr/libexec/PlistBuddy -c 'Set :NSScreenCaptureUsageDescription SketchTape records a selected screen area alongside the audio take.' \"$<TARGET_BUNDLE_DIR:Tape_AU>/Contents/Info.plist\""
    COMMAND /usr/bin/codesign --force --sign - --timestamp=none "$<TARGET_BUNDLE_DIR:Tape_AU>"
    VERBATIM)
endif()
target_sources(Tape PRIVATE src/Plugin.cpp src/Editor.cpp src/License.cpp src/Updates.cpp src/VideoCapture.mm
  src/HostProject.mm)
set_source_files_properties(src/VideoCapture.mm src/HostProject.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_compile_definitions(Tape PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
  $<$<BOOL:${SKETCHTAPE_DEVELOPMENT}>:SKETCHTAPE_DEVELOPMENT=1>)
target_link_libraries(Tape PRIVATE juce::juce_audio_processors juce::juce_audio_devices juce::juce_gui_extra
  "-framework AVFoundation" "-framework ScreenCaptureKit" "-framework CoreMedia" "-framework CoreVideo"
  "-framework CoreImage" "-framework ImageIO" "-framework AppKit" "-framework QuartzCore")
add_subdirectory(third_party/wavpack EXCLUDE_FROM_ALL)
add_library(recorder STATIC src/Recorder.cpp src/Storage.mm src/Media.mm src/Timeline.mm src/MusicalMap.mm src/MarkerEdits.mm
  src/VideoClock.cpp)
set_source_files_properties(src/MusicalMap.mm src/MarkerEdits.mm src/Media.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(recorder PUBLIC src)
target_link_libraries(recorder PUBLIC wavpack "-framework Foundation" "-framework AudioToolbox")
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

add_executable(marker_tests tests/MarkerEdits.cpp)
target_link_libraries(marker_tests PRIVATE recorder)
add_test(NAME marker_edits COMMAND marker_tests)

add_executable(recording_state_tests tests/RecordingState.cpp)
target_include_directories(recording_state_tests PRIVATE src)
add_test(NAME recording_state COMMAND recording_state_tests)

add_executable(feature_tests tests/Features.cpp src/License.cpp src/Updates.cpp)
target_include_directories(feature_tests PRIVATE src)
target_compile_definitions(feature_tests PRIVATE SKETCHTAPE_DEVELOPMENT=1)
add_test(NAME features COMMAND feature_tests)

# Phase 1 shared domain/service contract tests (in-memory; no AU behavior change).
add_executable(service_contract_tests tests/contracts/ServiceContracts.cpp)
target_include_directories(service_contract_tests PRIVATE src shared)
target_compile_definitions(service_contract_tests PRIVATE SKETCHTAPE_DEVELOPMENT=1)
add_test(NAME service_contracts COMMAND service_contract_tests)

add_executable(video_clock_tests tests/VideoClock.cpp)
target_link_libraries(video_clock_tests PRIVATE recorder)
add_test(NAME video_clock COMMAND video_clock_tests)

# Shared, non-real-time library service. Tape folders remain authoritative.
find_package(SQLite3 REQUIRED)
add_library(sketch_storage STATIC shared/storage/SchemaMigration.cpp)
target_include_directories(sketch_storage PUBLIC shared src)
target_link_libraries(sketch_storage PUBLIC SQLite::SQLite3)

add_library(sketch_agent STATIC
  shared/agent/RegistrationSpool.cpp
  shared/agent/LibraryAgentServer.cpp)
target_include_directories(sketch_agent PUBLIC shared src)
target_link_libraries(sketch_agent PUBLIC sketch_storage)

add_executable(sketchtape_library_agent mac-library-agent/main.cpp)
target_link_libraries(sketchtape_library_agent PRIVATE sketch_agent)

add_executable(library_agent_tests tests/contracts/LibraryAgent.cpp)
target_link_libraries(library_agent_tests PRIVATE sketch_agent)
add_test(NAME library_agent COMMAND library_agent_tests)

add_library(sketch_library STATIC src/Library.mm src/WorkspaceHost.mm src/StandaloneRecorderBridge.mm
  shared/agent/CatalogRegistration.cpp)
set_source_files_properties(src/Library.mm src/WorkspaceHost.mm src/StandaloneRecorderBridge.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(sketch_library PUBLIC src shared)
target_link_libraries(sketch_library PUBLIC recorder sketch_storage sketch_agent SQLite::SQLite3
  "-framework Foundation" "-framework ImageIO" "-framework CoreGraphics"
  "-framework WebKit" "-framework AVFoundation" "-framework AppKit" "-framework QuartzCore"
  "-framework CoreMedia")
target_link_libraries(Tape PRIVATE sketch_library)
add_executable(library_tests tests/Library.mm)
set_source_files_properties(tests/Library.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(library_tests PRIVATE sketch_library)
add_test(NAME library COMMAND library_tests)

add_executable(schema_migration_tests tests/contracts/SchemaMigration.cpp)
target_link_libraries(schema_migration_tests PRIVATE sketch_storage)
add_test(NAME schema_migration COMMAND schema_migration_tests)

add_executable(analyzer_tests tests/contracts/Analyzers.cpp shared/analyzers/DspAnalyzer.cpp)
target_include_directories(analyzer_tests PRIVATE shared src)
add_test(NAME analyzers COMMAND analyzer_tests)

add_executable(search_plan_tests tests/contracts/SearchPlan.cpp shared/search/QueryPlan.cpp)
target_include_directories(search_plan_tests PRIVATE shared src)
add_test(NAME search_plan COMMAND search_plan_tests)

add_executable(catalog_registration_tests tests/contracts/CatalogRegistration.cpp)
target_link_libraries(catalog_registration_tests PRIVATE sketch_library)
add_test(NAME catalog_registration COMMAND catalog_registration_tests)

set(SKETCH_LIBRARY_APP "${CMAKE_BINARY_DIR}/SketchTape Library.app")
set(SKETCH_LIBRARY_BIN "${SKETCH_LIBRARY_APP}/Contents/MacOS/SketchTapeLibrary")
set(SKETCH_LIBRARY_PLIST "${CMAKE_BINARY_DIR}/SketchTapeLibrary-Info.plist")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/library/Info.plist.in" "${SKETCH_LIBRARY_PLIST}" @ONLY)
add_custom_command(OUTPUT "${SKETCH_LIBRARY_BIN}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${SKETCH_LIBRARY_APP}/Contents/MacOS"
  COMMAND "${CMAKE_COMMAND}" -E copy "${SKETCH_LIBRARY_PLIST}" "${SKETCH_LIBRARY_APP}/Contents/Info.plist"
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/library/Web" "${SKETCH_LIBRARY_APP}/Contents/Resources/Web"
  COMMAND /usr/bin/xcrun swiftc -sdk "${CMAKE_OSX_SYSROOT}" -module-cache-path "${CMAKE_BINARY_DIR}/SwiftModuleCache" -target arm64-apple-macos13.0 -swift-version 5 -O
    -I "${CMAKE_CURRENT_SOURCE_DIR}/src"
    -import-objc-header "${CMAKE_CURRENT_SOURCE_DIR}/library/Bridge.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/library/main.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/Attachments.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/Screenshot.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/StandaloneCapture.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/RecorderPanel.swift" "$<TARGET_FILE:sketch_library>" "$<TARGET_FILE:sketch_agent>" "$<TARGET_FILE:sketch_storage>" "$<TARGET_FILE:recorder>" "$<TARGET_FILE:wavpack>"
    -lc++ -lsqlite3 -framework Foundation -framework AudioToolbox -framework ImageIO -framework CoreGraphics -framework WebKit -framework AVFoundation -framework AppKit -framework ScreenCaptureKit -framework CoreAudio -o "${SKETCH_LIBRARY_BIN}"
  COMMAND /usr/bin/codesign --force --sign - --timestamp=none "${SKETCH_LIBRARY_APP}"
  DEPENDS sketch_library sketch_agent sketch_storage recorder library/main.swift library/Attachments.swift library/Screenshot.swift library/StandaloneCapture.swift library/RecorderPanel.swift library/Bridge.h src/WorkspaceHost.h src/StandaloneRecorderBridge.h ${SKETCH_LIBRARY_PLIST} ${SKETCH_LIBRARY_WEB} VERBATIM)
add_custom_target(library_app ALL DEPENDS "${SKETCH_LIBRARY_BIN}")
add_executable(media_tests tests/Media.cpp)
target_link_libraries(media_tests PRIVATE recorder)
add_test(NAME media COMMAND media_tests)
add_executable(music_tests tests/Music.mm)
set_source_files_properties(tests/Music.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(music_tests PRIVATE sketch_library)
add_test(NAME music_automation_double COMMAND music_tests)
add_executable(image_tests tests/Images.mm)
set_source_files_properties(tests/Images.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(image_tests PRIVATE sketch_library)
add_test(NAME images COMMAND image_tests)

set(SKETCH_CLIPBOARD_TEST "${CMAKE_BINARY_DIR}/clipboard_tests")
add_custom_command(OUTPUT "${SKETCH_CLIPBOARD_TEST}"
  COMMAND /usr/bin/xcrun swiftc -sdk "${CMAKE_OSX_SYSROOT}" -module-cache-path "${CMAKE_BINARY_DIR}/SwiftModuleCache" -target arm64-apple-macos13.0 -swift-version 5 -O -D IMAGE_CLIPBOARD_TESTS
    -I "${CMAKE_CURRENT_SOURCE_DIR}/src"
    -import-objc-header "${CMAKE_CURRENT_SOURCE_DIR}/library/Bridge.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/library/main.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/Attachments.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/Screenshot.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/StandaloneCapture.swift" "${CMAKE_CURRENT_SOURCE_DIR}/library/RecorderPanel.swift" "${CMAKE_CURRENT_SOURCE_DIR}/tests/Clipboard.swift"
    "$<TARGET_FILE:sketch_library>" "$<TARGET_FILE:sketch_agent>" "$<TARGET_FILE:sketch_storage>" "$<TARGET_FILE:recorder>" "$<TARGET_FILE:wavpack>"
    -lc++ -lsqlite3 -framework Foundation -framework AudioToolbox -framework ImageIO -framework CoreGraphics -framework WebKit -framework AVFoundation -framework AppKit -framework ScreenCaptureKit -framework CoreAudio -o "${SKETCH_CLIPBOARD_TEST}"
  DEPENDS sketch_library sketch_agent sketch_storage recorder library/main.swift library/Attachments.swift library/Screenshot.swift library/StandaloneCapture.swift library/RecorderPanel.swift tests/Clipboard.swift library/Bridge.h VERBATIM)
add_custom_target(clipboard_test_binary ALL DEPENDS "${SKETCH_CLIPBOARD_TEST}")
add_test(NAME clipboard COMMAND "${SKETCH_CLIPBOARD_TEST}")
