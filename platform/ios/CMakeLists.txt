cmake_minimum_required(VERSION 3.20)
set(CMAKE_SUPPRESS_REGENERATION ON)
project(decks4all LANGUAGES C OBJC)

get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(sdl "${CMAKE_CURRENT_BINARY_DIR}/sdl")
execute_process(COMMAND make -s print-src WORKING_DIRECTORY "${root}"
    OUTPUT_VARIABLE sources OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
separate_arguments(sources UNIX_COMMAND "${sources}")
list(TRANSFORM sources PREPEND "${root}/")
set(assets "${CMAKE_CURRENT_BINARY_DIR}/Assets.xcassets")
configure_file("${root}/platform/icons/decks4all-1024.png" "${assets}/AppIcon.appiconset/Icon.png" COPYONLY)
file(WRITE "${assets}/AppIcon.appiconset/Contents.json" [=[
{"images":[{"filename":"Icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],
 "info":{"author":"xcode","version":1}}
]=])
set(resources "${assets}" "${root}/assets/decks4all-splash.png" "${root}/LICENSE"
    "${root}/THIRD_PARTY.md" "${root}/cross/LICENSE-SDL2.txt")
set_source_files_properties(${resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_executable(decks4all MACOSX_BUNDLE ${sources} scene.m ${resources})
target_include_directories(decks4all PRIVATE "${sdl}/include-config-release/SDL2" "${sdl}/include" "${sdl}/include/SDL2")
target_compile_options(decks4all PRIVATE -O2 -fno-math-errno)
target_link_libraries(decks4all PRIVATE "${sdl}/libSDL2main.a" "${sdl}/libSDL2.a")
foreach(fw UIKit Foundation CoreFoundation CoreMIDI CoreAudio AudioToolbox AVFoundation
           CoreGraphics CoreMotion CoreVideo CoreBluetooth GameController Metal OpenGLES QuartzCore CoreHaptics)
    target_link_libraries(decks4all PRIVATE "-framework ${fw}")
endforeach()
file(STRINGS "${root}/src/od2.h" version REGEX "^#define OD2_VERSION ")
string(REGEX REPLACE ".*\"([0-9.]+)\".*" "\\1" version "${version}")
if(DEFINED ENV{OD2_BUILD_VERSION})
    set(version "$ENV{OD2_BUILD_VERSION}")
    if(NOT version MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
        message(FATAL_ERROR "Expected OD2_BUILD_VERSION in major.minor.patch format")
    endif()
    target_compile_definitions(decks4all PRIVATE OD2_VERSION="${version}")
endif()
set_target_properties(decks4all PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    XCODE_GENERATE_SCHEME YES
    XCODE_ATTRIBUTE_SUPPORTED_PLATFORMS "iphoneos"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    XCODE_ATTRIBUTE_SUPPORTS_MACCATALYST NO
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "br.com.decks4all.iphone"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_MARKETING_VERSION "${version}"
    XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION 15700)
