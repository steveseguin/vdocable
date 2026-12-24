cmake_minimum_required(VERSION 3.24)
project(vdocable VERSION 0.1.3 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
option(VDO_CABLE_BUILD_TESTS "Build VDO Cable tests" ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32)
    add_definitions(-DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_COROUTINE_ABI=1)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(game_capture_default "${CMAKE_CURRENT_SOURCE_DIR}/../../game-capture/native-qt")
if(NOT EXISTS "${game_capture_default}" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../game-capture/native-qt")
    set(game_capture_default "${CMAKE_CURRENT_SOURCE_DIR}/../../../game-capture/native-qt")
endif()
set(VDO_CABLE_GAME_CAPTURE_ROOT "${game_capture_default}" CACHE PATH "Path to game-capture/native-qt")

find_package(Threads REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets)

include(FetchContent)

# Opus 1.4 declares CMake 3.1, which CMake 4 no longer accepts.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4 AND NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()

FetchContent_Declare(
    mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG v3.6.8
)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON CACHE BOOL "" FORCE)
add_compile_definitions(MBEDTLS_SSL_DTLS_SRTP)
FetchContent_MakeAvailable(mbedtls)

set(MbedTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MbedTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MbedX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MbedCrypto_LIBRARY mbedcrypto CACHE STRING "" FORCE)
set(MBEDTLS_INCLUDE_DIRS "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARIES mbedtls mbedx509 mbedcrypto CACHE STRING "" FORCE)
set(MbedTLS_FOUND TRUE CACHE BOOL "" FORCE)
set(MBEDTLS_FOUND TRUE CACHE BOOL "" FORCE)

if(NOT TARGET MbedTLS::mbedtls)
    add_library(MbedTLS::mbedtls ALIAS mbedtls)
endif()
if(NOT TARGET MbedTLS::mbedx509)
    add_library(MbedTLS::mbedx509 ALIAS mbedx509)
endif()
if(NOT TARGET MbedTLS::mbedcrypto)
    add_library(MbedTLS::mbedcrypto ALIAS mbedcrypto)
endif()

FetchContent_Declare(
    libdatachannel
    GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
    # Includes the Mbed TLS datagram length fix for Chromium DTLS handshakes.
    GIT_TAG v0.24.9
)
set(NO_MEDIA OFF CACHE BOOL "" FORCE)
set(USE_MBEDTLS ON CACHE BOOL "" FORCE)
set(NO_WEBSOCKET OFF CACHE BOOL "" FORCE)
set(PREFER_SYSTEM_LIB OFF CACHE BOOL "" FORCE)
set(USE_SYSTEM_SRTP OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_INSTALL OFF CACHE BOOL "" FORCE)
set(LIBSRTP_INSTALL_CMAKE OFF CACHE BOOL "" FORCE)
set(CMAKE_SKIP_INSTALL_RULES ON CACHE BOOL "" FORCE)
set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
set(NO_TESTS ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(libdatachannel)

if(TARGET datachannel-static)
    target_link_directories(datachannel-static PUBLIC ${CMAKE_BINARY_DIR}/lib)
endif()
if(TARGET juice-static)
    target_link_directories(juice-static PUBLIC ${CMAKE_BINARY_DIR}/lib)
endif()

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.13.0
)
FetchContent_MakeAvailable(spdlog)

FetchContent_Declare(
    opus
    GIT_REPOSITORY https://github.com/xiph/opus.git
    GIT_TAG v1.4
)
set(OPUS_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(opus)

set(GAME_CAPTURE_ROOT ${VDO_CABLE_GAME_CAPTURE_ROOT})
if(NOT EXISTS "${GAME_CAPTURE_ROOT}/include/versus/signaling/vdo_signaling.h")
    message(FATAL_ERROR "Missing Game Capture dependency at ${GAME_CAPTURE_ROOT}. Clone steveseguin/game-capture beside this repo or set -DVDO_CABLE_GAME_CAPTURE_ROOT=<path>.")
endif()

set(ROUTER_SOURCES
    src/app/audio_route_publisher.cpp
    src/audio/route_mixer.cpp
    src/webrtc/receiver_report.cpp
    src/ui/main_window.cpp
    src/ui/route_presets.cpp
    src/ui/preset_dialog.cpp
    src/ui/route_widget.cpp
    src/util/router_text.cpp
    src/webrtc/audio_webrtc_client.cpp
    ${GAME_CAPTURE_ROOT}/src/signaling/vdo_signaling.cpp
    ${GAME_CAPTURE_ROOT}/src/audio/opus_encoder.cpp
    ${GAME_CAPTURE_ROOT}/src/audio/audio_format_converter.cpp
    ${GAME_CAPTURE_ROOT}/src/audio/window_audio_capture_core.cpp
)

set(ROUTER_HEADERS
    include/router/app/audio_route_publisher.h
    include/router/ui/main_window.h
    include/router/ui/route_widget.h
    include/router/util/router_text.h
    include/router/webrtc/audio_webrtc_client.h
)

add_library(vdocable_core STATIC ${ROUTER_SOURCES} ${ROUTER_HEADERS})
set_target_properties(vdocable_core PROPERTIES AUTOMOC ON)
add_executable(vdocable WIN32 src/main.cpp)
target_link_libraries(vdocable PRIVATE vdocable_core)
if(WIN32)
    target_sources(vdocable PRIVATE resources/app.rc)
    # Newer Game Capture checkouts share the process capture implementation with ASIO inputs.
    if(EXISTS "${GAME_CAPTURE_ROOT}/src/audio/asio_input.cpp")
        FetchContent_Declare(cwasio
            URL https://codeload.github.com/s13n/cwASIO/zip/a7f1080f3b38df6cd750ffc042f883a24d17ad5d
            URL_HASH SHA256=c74794376bd6c8a385b37a15c19e3bf4cf85a5045257adb1538ac3f2885c6373
            SOURCE_SUBDIR headers-only
        )
        FetchContent_MakeAvailable(cwasio)
        target_sources(vdocable_core PRIVATE ${GAME_CAPTURE_ROOT}/src/audio/asio_input.cpp)
        target_include_directories(vdocable_core PRIVATE "${cwasio_SOURCE_DIR}/src")
        qt_add_resources(vdocable cwasio_notice PREFIX "/licenses/cwASIO"
            BASE "${cwasio_SOURCE_DIR}" FILES "${cwasio_SOURCE_DIR}/LICENSE")
    endif()
endif()

target_compile_definitions(vdocable PRIVATE
    APP_VERSION="${PROJECT_VERSION}"
)

target_include_directories(vdocable_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${GAME_CAPTURE_ROOT}/include
    PRIVATE
        ${opus_SOURCE_DIR}/include
        ${libdatachannel_SOURCE_DIR}/deps/json/include
)

target_link_libraries(vdocable_core
    PUBLIC Qt6::Widgets
    PRIVATE
        Threads::Threads
        spdlog::spdlog
        datachannel-static
        mbedtls
        mbedx509
        mbedcrypto
        opus
)

if(WIN32)
    target_link_libraries(vdocable_core PRIVATE
        crypt32
        ole32
        oleaut32
        uuid
        user32
        gdi32
        shlwapi
        winmm
        runtimeobject
    )
endif()

if(VDO_CABLE_BUILD_TESTS)
    enable_testing()
    add_executable(vdocable_logic_test
        tests/router_text_test.cpp
        src/util/router_text.cpp
    )
    target_include_directories(vdocable_logic_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(vdocable_logic_test PRIVATE Threads::Threads)
    target_link_libraries(vdocable_logic_test PRIVATE mbedcrypto)
    add_test(NAME vdocable_logic_test COMMAND vdocable_logic_test)
    add_executable(vdocable_audio_test tests/router_audio_test.cpp
        src/audio/route_mixer.cpp src/webrtc/receiver_report.cpp)
    target_include_directories(vdocable_audio_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME vdocable_audio_test COMMAND vdocable_audio_test)
    add_executable(vdocable_ui_test tests/main_window_test.cpp)
    target_link_libraries(vdocable_ui_test PRIVATE vdocable_core)
    add_test(NAME vdocable_ui_test COMMAND vdocable_ui_test)
    add_executable(vdocable_preset_test tests/preset_test.cpp)
    target_link_libraries(vdocable_preset_test PRIVATE vdocable_core)
    add_test(NAME vdocable_preset_test COMMAND vdocable_preset_test)
    add_test(NAME vdocable_temporary_test COMMAND vdocable --temporary --auto-exit-ms 150)
    set_tests_properties(vdocable_preset_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    set_tests_properties(vdocable_ui_test vdocable_preset_test vdocable_temporary_test PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        TIMEOUT 30
    )
    if(WIN32)
        add_executable(vdocable_stream_test tests/streaming_test.cpp tests/silent_capture.cpp)
        add_executable(vdocable_wasapi_test EXCLUDE_FROM_ALL tests/streaming_test.cpp)
        target_compile_definitions(vdocable_wasapi_test PRIVATE VDO_TEST_WASAPI)
        foreach(test_target vdocable_stream_test vdocable_wasapi_test)
            target_include_directories(${test_target} PRIVATE
                ${libdatachannel_SOURCE_DIR}/deps/json/include ${opus_SOURCE_DIR}/include)
            target_link_libraries(${test_target} PRIVATE vdocable_core datachannel-static opus)
        endforeach()
        add_test(NAME vdocable_stream_test COMMAND vdocable_stream_test)
        set_tests_properties(vdocable_stream_test PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
            TIMEOUT 60
        )
        add_test(NAME vdocable_release_test COMMAND powershell -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/release_test.ps1")
    endif()
endif()
