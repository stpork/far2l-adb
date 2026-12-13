project(preview)

find_package(PkgConfig REQUIRED)

if(APPLE)
    option(PREVIEW_NATIVE "Use native macOS decoding by default (runtime-switchable)" ON)
else()
    set(PREVIEW_NATIVE OFF)
endif()

option(PREVIEW_FFMPEG "Link FFmpeg libraries (otherwise use optional ffmpeg executable)" OFF)
option(PREVIEW_HEIF "Enable optional runtime libheif decoder (requires headers to build)" ON)
option(PREVIEW_WEBP "Link the WebP image decoder when available" ON)
option(PREVIEW_TIFF "Link the TIFF image decoder when available" ON)

find_package(Threads REQUIRED)

set(SOURCES
    src/Plugin.cpp
    src/Settings.cpp
    src/FileActions.cpp
    src/Image.cpp
    src/ImageView.cpp
    src/ImageAtFull.cpp
    src/ImageAtQV.cpp
    src/PreviewLog.cpp
    src/decoder/ImageDecoder.cpp
    src/decoder/ImageDecoder_common.cpp
    src/decoder/ImageDecoder_stb.cpp
    src/decoder/ImageDecoder_heif.cpp
    src/decoder/ImageDecoder_webp.cpp
    src/decoder/ImageDecoder_tiff.cpp
    src/decoder/VideoDecoder_common.cpp
    src/decoder/VideoDecoder_cross.cpp
)

set(PREVIEW_NATIVE_LIBS "")
set(PREVIEW_CROSSPLATFORM_LIBS "")
set(PREVIEW_OPT_DEFS "")
set(PREVIEW_OPT_INCDIRS "")

if(APPLE)
    list(APPEND SOURCES src/decoder/ImageDecoder_mac.cpp src/decoder/VideoDecoder_mac.mm src/ImageClipboard_mac.mm src/FileActions_mac.mm)
    find_library(APPKIT AppKit REQUIRED)
    find_library(FOUNDATION Foundation REQUIRED)
    find_library(IMAGEIO ImageIO REQUIRED)
    find_library(COREGRAPHICS CoreGraphics REQUIRED)
    find_library(COREFOUNDATION CoreFoundation REQUIRED)
    find_library(ACCELERATE Accelerate REQUIRED)
    find_library(AVFOUNDATION AVFoundation REQUIRED)
    find_library(COREMEDIA CoreMedia REQUIRED)
    set(PREVIEW_NATIVE_LIBS ${APPKIT} ${FOUNDATION} ${IMAGEIO} ${COREGRAPHICS} ${COREFOUNDATION} ${ACCELERATE} ${AVFOUNDATION} ${COREMEDIA})
endif()

# In-process video decoding is opt-in; the CLI fallback needs no linked libraries.
if(PREVIEW_FFMPEG)
    pkg_check_modules(FFMPEG QUIET libavformat libavcodec libswscale libavutil)
    if(FFMPEG_FOUND)
        list(APPEND PREVIEW_OPT_DEFS -DHAVE_FFMPEG)
        list(APPEND PREVIEW_OPT_INCDIRS ${FFMPEG_INCLUDE_DIRS})
        foreach(lib_name ${FFMPEG_LIBRARIES})
            find_library(LIB_FFMPEG_${lib_name} NAMES ${lib_name} HINTS ${FFMPEG_LIBRARY_DIRS})
            if(LIB_FFMPEG_${lib_name})
                list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${LIB_FFMPEG_${lib_name}})
            else()
                list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${lib_name})
            endif()
        endforeach()
    endif()
endif()

# Image codecs can be disabled independently.
if(PREVIEW_WEBP)
    pkg_check_modules(WEBP QUIET libwebp)
    if(WEBP_FOUND)
        list(APPEND PREVIEW_OPT_DEFS -DHAVE_WEBP)
        list(APPEND PREVIEW_OPT_INCDIRS ${WEBP_INCLUDE_DIRS})
        foreach(lib_name ${WEBP_LIBRARIES})
            find_library(LIB_WEBP_${lib_name} NAMES ${lib_name} HINTS ${WEBP_LIBRARY_DIRS})
            if(LIB_WEBP_${lib_name})
                list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${LIB_WEBP_${lib_name}})
            else()
                list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${lib_name})
            endif()
        endforeach()
    endif()
endif()

if(PREVIEW_HEIF)
    pkg_check_modules(HEIF QUIET libheif)
    if(HEIF_FOUND)
        list(APPEND PREVIEW_OPT_DEFS -DHAVE_HEIF)
        list(APPEND PREVIEW_OPT_INCDIRS ${HEIF_INCLUDE_DIRS})
        # Resolve libheif at runtime: installing/removing it must not prevent Preview loading.
        list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${CMAKE_DL_LIBS})
    else()
        message(STATUS "Preview: libheif headers not found; runtime HEIF backend disabled")
    endif()
endif()

if(PREVIEW_TIFF)
    pkg_check_modules(TIFF QUIET libtiff-4)
    if(NOT TIFF_FOUND)
        pkg_check_modules(TIFF QUIET libtiff)
    endif()
    if(TIFF_FOUND)
        list(APPEND PREVIEW_OPT_DEFS -DHAVE_TIFF)
        list(APPEND PREVIEW_OPT_INCDIRS ${TIFF_INCLUDE_DIRS})
        foreach(lib_name ${TIFF_LIBRARIES})
            find_library(LIB_TIFF_${lib_name} NAMES ${lib_name} HINTS ${TIFF_LIBRARY_DIRS})
            if(LIB_TIFF_${lib_name})
                list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${LIB_TIFF_${lib_name}})
            else()
                list(APPEND PREVIEW_CROSSPLATFORM_LIBS ${lib_name})
            endif()
        endforeach()
    endif()
endif()

include_directories(
    ${PREVIEW_OPT_INCDIRS}
    .
    ../../far2l/far2sdk
    ../../WinPort
)

add_library(preview MODULE ${SOURCES})

target_link_libraries(preview utils far2l Threads::Threads ${PREVIEW_NATIVE_LIBS} ${PREVIEW_CROSSPLATFORM_LIBS})

target_compile_definitions(preview PRIVATE
    -DWINPORT_DIRECT
    -DUNICODE
    -D_UNICODE
    ${PREVIEW_OPT_DEFS}
)

if(APPLE)
    target_compile_definitions(preview PRIVATE PREVIEW_HAS_NATIVE=1)
    if(PREVIEW_NATIVE)
        target_compile_definitions(preview PRIVATE PREVIEW_NATIVE_DEFAULT=1)
    else()
        target_compile_definitions(preview PRIVATE PREVIEW_NATIVE_DEFAULT=0)
    endif()
else()
    target_compile_definitions(preview PRIVATE PREVIEW_HAS_NATIVE=0 PREVIEW_NATIVE_DEFAULT=0)
endif()

set_target_properties(preview PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${INSTALL_DIR}/Plugins/preview/plug"
    PREFIX ""
    SUFFIX ".far-plug-wide"
)

# Copy resource files (config and help)
set(CURRENT_TARGET "preview")
file(GLOB_RECURSE RESOURCE_FILES
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/configs
    "${CMAKE_CURRENT_SOURCE_DIR}/configs/*"
)
setup_target_auxiliary_files(${CURRENT_TARGET}
    RESOURCE_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/configs
    "${INSTALL_DIR}/Plugins/${CURRENT_TARGET}/"
)
add_dependencies(${CURRENT_TARGET} copy_aux_files_for_${CURRENT_TARGET})
