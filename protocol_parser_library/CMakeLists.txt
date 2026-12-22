cmake_minimum_required(VERSION 3.16)
project(tnrp VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Dual-mode UDP backend. OFF (default) => raw winsock2/POSIX sockets, for the
# headless bridge. ON => QUdpSocket, for linking into the native Qt recorder.
option(TNRP_USE_QT "Use QUdpSocket instead of raw sockets for UDP" OFF)
option(TNRP_BUILD_TESTS "Build libtnrp native regression tests" OFF)

include(FetchContent)

# All JSON (serialise + parse) goes through glaze. zlib remains for TNRD V1
# gzip compatibility; chunked Zstandard is the default TNRD V6 codec.
if(NOT TARGET glaze::glaze)
    FetchContent_Declare(glaze
        GIT_REPOSITORY https://github.com/stephenberry/glaze.git
        GIT_TAG v7.8.3
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(glaze)
endif()

if(NOT TARGET zlibstatic)
    # tnrp links zlibstatic only; skip zlib's shared variant (z.dll).
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib
        GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG v1.3.2
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(zlib)
endif()

if(NOT TARGET libzstd_static)
    set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
    set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ZSTD_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
    set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "" FORCE)
    set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)

    if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.18")
        FetchContent_Declare(zstd
            GIT_REPOSITORY https://github.com/facebook/zstd.git
            GIT_TAG v1.5.7
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR build/cmake)
        FetchContent_MakeAvailable(zstd)
    else()
        FetchContent_Declare(zstd
            GIT_REPOSITORY https://github.com/facebook/zstd.git
            GIT_TAG v1.5.7
            GIT_SHALLOW TRUE)
        FetchContent_GetProperties(zstd)
        if(NOT zstd_POPULATED)
            FetchContent_Populate(zstd)
        endif()
        add_subdirectory(${zstd_SOURCE_DIR}/build/cmake ${zstd_BINARY_DIR})
    endif()
endif()

# Paired-display transport security. libsodium supplies X25519, Ed25519,
# ChaCha20-Poly1305 and BLAKE2b; CPace (by libsodium's author) is the PAKE
# behind matching-code pairing, so a short code is never sent and cannot be
# brute-forced offline. libsodium-cmake wraps the unmodified 1.0.20 sources.
if(NOT TARGET sodium)
    set(SODIUM_DISABLE_TESTS ON CACHE BOOL "" FORCE)
    set(SODIUM_MINIMAL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(Sodium
        GIT_REPOSITORY https://github.com/robinlinden/libsodium-cmake.git
        GIT_TAG 9b2848dfc1b917a9410f0de9d81059b26cbfaa8d
        GIT_SUBMODULES libsodium)
    FetchContent_MakeAvailable(Sodium)
endif()

FetchContent_Declare(cpace
    GIT_REPOSITORY https://github.com/jedisct1/cpace.git
    GIT_TAG 41701e79157d6d4d5792eac5713cc4008447e5a0)
# No CMakeLists upstream, so this only downloads the sources.
FetchContent_MakeAvailable(cpace)
if(NOT TARGET tnrp_cpace)
    enable_language(C)
    add_library(tnrp_cpace STATIC ${cpace_SOURCE_DIR}/src/crypto_cpace.c)
    target_include_directories(tnrp_cpace PUBLIC ${cpace_SOURCE_DIR}/src)
    target_link_libraries(tnrp_cpace PUBLIC sodium)
    set_target_properties(tnrp_cpace PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
set_target_properties(sodium PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(tnrp STATIC
    src/protocols/protocol.cpp
    src/protocols/f1_24.cpp
    src/protocols/f1_25.cpp
    src/protocols/f1_26.cpp
    src/TimeUtils.cpp
    src/DisplayNames.cpp
    src/Labels.cpp
    src/CardColors.cpp
    src/TeamColors.cpp
    src/AnalysisMap.cpp
    src/AnalysisMapPaint.cpp
    src/LapDelta.cpp
    src/LapProgress.cpp
    src/DriverLapHistory.cpp
    src/LapMeasures.cpp
    src/MergedLapTimeline.cpp
    src/LapTracker.cpp
    src/RecordStream.cpp
    src/RecordingNames.cpp
    src/RecordingDiscard.cpp
    src/SecondaryStream.cpp
    src/RowPairing.cpp
    src/LiveV6Store.cpp
    src/Strategy.cpp
    src/Parser.cpp
    src/AnyRow.cpp
    src/TnrdCodec.cpp
    src/tnrd/TNRD_V1.cpp
    src/tnrd/TNRD_V2.cpp
    src/tnrd/TNRD_V3.cpp
    src/tnrd/TNRD_V4.cpp
    src/tnrd/TNRD_V5.cpp
    src/tnrd/TNRD_V6.cpp
    src/tnrd/TNRD_V1_Reader.cpp
    src/tnrd/TNRD_V2_Reader.cpp
    src/tnrd/TNRD_V3_Reader.cpp
    src/tnrd/TNRD_V4_Reader.cpp
    src/tnrd/TNRD_V5_Reader.cpp
    src/tnrd/TNRD_V6_Reader.cpp
    src/tnrd/TNRD_V1_Exporter.cpp
    src/tnrd/TNRD_V2_Exporter.cpp
    src/tnrd/TNRD_V3_Exporter.cpp
    src/tnrd/TNRD_V4_Exporter.cpp
    src/tnrd/TNRD_V5_Exporter.cpp
    src/tnrd/TNRD_V6_Exporter.cpp
    src/TnrdWriter.cpp
    src/TnrdReader.cpp
    src/UdpListener.cpp
    src/PairCrypto.cpp
    src/PairDiscovery.cpp
    src/PairLapData.cpp
    src/PairServer.cpp
    src/PhoneRecording.cpp
    src/BackgroundThread.cpp
    src/TrackMaps.cpp
    src/TrackMapBuilder.cpp
    src/TrackMapTracker.cpp
    src/Engine.cpp
    src/ParquetExport.cpp
    src/parquet/ParquetWriter.cpp
    src/parquet/ThriftCompact.cpp
    src/NetworkSetup.cpp
    src/Updates.cpp
)

# Public headers (tnrp/*.h) under include/; internal headers (protocols/*) under src/.
target_include_directories(tnrp
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# glaze is in public headers. Both compression libraries are implementation
# details, but static-library consumers still receive their link dependencies.
target_link_libraries(tnrp PUBLIC glaze::glaze PRIVATE zlibstatic libzstd_static
    sodium tnrp_cpace)

# PairDiscovery and PairServer use the native socket API in both backend modes.
# DNS-SD advertising uses the OS responder where there is one: Windows 10
# 1809+ DnsServiceRegister (loaded at run time from dnsapi.dll) and Apple's
# dns_sd. Elsewhere libtnrp answers mDNS itself.
if(WIN32)
    target_link_libraries(tnrp PUBLIC ws2_32)
    # NetworkSetup: adapter list (iphlpapi), Windows Firewall COM API (ole32,
    # oleaut32) and the elevated firewall step (shell32).
    target_link_libraries(tnrp PUBLIC iphlpapi ole32 oleaut32 shell32)
endif()

# zlib's generated zconf.h lives in its build dir; expose it to consumers too.
target_include_directories(tnrp PUBLIC
    $<BUILD_INTERFACE:${zlib_SOURCE_DIR}>
    $<BUILD_INTERFACE:${zlib_BINARY_DIR}>)

if(TNRP_USE_QT)
    find_package(Qt6 QUIET COMPONENTS Core Network)
    if(NOT Qt6_FOUND)
        find_package(Qt5 REQUIRED COMPONENTS Core Network)
        target_link_libraries(tnrp PUBLIC Qt5::Core Qt5::Network)
    else()
        target_link_libraries(tnrp PUBLIC Qt6::Core Qt6::Network)
    endif()
    target_compile_definitions(tnrp PUBLIC TNRP_USE_QT)
    message(STATUS "tnrp: UDP backend = QUdpSocket (Qt)")
else()
    message(STATUS "tnrp: UDP backend = raw sockets")
endif()

# Match the recorder's optimization posture for the hot parse/record path.
if(NOT MSVC)
    target_compile_options(tnrp PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3 -fno-math-errno>)
else()
    target_compile_options(tnrp PRIVATE $<$<NOT:$<CONFIG:Debug>>:/O2>)
    target_compile_definitions(tnrp PRIVATE NOMINMAX)
endif()

if(TNRP_BUILD_TESTS)
    enable_testing()
    add_executable(team_colors tests/TeamColors.cpp)
    target_link_libraries(team_colors PRIVATE tnrp)
    add_test(NAME team_colors COMMAND team_colors)
    add_executable(tnrd_v4_roundtrip tests/TnrdV4RoundTrip.cpp)
    target_include_directories(tnrd_v4_roundtrip PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tnrd_v4_roundtrip PRIVATE tnrp)
    add_test(NAME tnrd_v4_roundtrip COMMAND tnrd_v4_roundtrip)
    add_executable(tnrd_v5_roundtrip tests/TnrdV5RoundTrip.cpp)
    target_include_directories(tnrd_v5_roundtrip PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tnrd_v5_roundtrip PRIVATE tnrp)
    add_test(NAME tnrd_v5_roundtrip COMMAND tnrd_v5_roundtrip)
    add_executable(tnrd_v6_recovery tests/TnrdV6Recovery.cpp)
    target_include_directories(tnrd_v6_recovery PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tnrd_v6_recovery PRIVATE tnrp)
    add_test(NAME tnrd_v6_recovery COMMAND tnrd_v6_recovery)
    add_executable(tnrd_v6_recording_scopes tests/TnrdV6RecordingScopes.cpp)
    target_include_directories(tnrd_v6_recording_scopes PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tnrd_v6_recording_scopes PRIVATE tnrp)
    add_test(NAME tnrd_v6_recording_scopes COMMAND tnrd_v6_recording_scopes)
    add_executable(tnrd_reader_versions tests/TnrdReaderVersions.cpp)
    target_include_directories(tnrd_reader_versions PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tnrd_reader_versions PRIVATE tnrp)
    add_test(NAME tnrd_reader_versions COMMAND tnrd_reader_versions)
    add_executable(parser_rewind tests/ParserRewind.cpp)
    target_link_libraries(parser_rewind PRIVATE tnrp)
    add_test(NAME parser_rewind COMMAND parser_rewind)
    add_executable(v4_lap_boundary tests/V4LapBoundary.cpp)
    target_include_directories(v4_lap_boundary PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(v4_lap_boundary PRIVATE tnrp)
    add_test(NAME v4_lap_boundary COMMAND v4_lap_boundary)
    add_executable(strategy_processor tests/StrategyProcessor.cpp)
    target_link_libraries(strategy_processor PRIVATE tnrp)
    add_test(NAME strategy_processor COMMAND strategy_processor)
    add_executable(strategy_rollback tests/StrategyRollback.cpp)
    target_include_directories(strategy_rollback PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(strategy_rollback PRIVATE tnrp)
    add_test(NAME strategy_rollback COMMAND strategy_rollback)
    add_executable(network_setup tests/NetworkSetup.cpp)
    target_link_libraries(network_setup PRIVATE tnrp)
    add_test(NAME network_setup COMMAND network_setup)
    add_executable(analysis_map_paint tests/AnalysisMapPaint.cpp)
    target_link_libraries(analysis_map_paint PRIVATE tnrp)
    add_test(NAME analysis_map_paint COMMAND analysis_map_paint)
    add_executable(updates tests/Updates.cpp)
    target_link_libraries(updates PRIVATE tnrp sodium)
    add_test(NAME updates COMMAND updates)
    add_executable(udp_restart tests/UdpRestart.cpp)
    target_link_libraries(udp_restart PRIVATE tnrp)
    add_test(NAME udp_restart COMMAND udp_restart)
    add_executable(row_pairing tests/RowPairing.cpp)
    target_link_libraries(row_pairing PRIVATE tnrp)
    add_test(NAME row_pairing COMMAND row_pairing)
    add_executable(merged_lap_timeline tests/MergedLapTimeline.cpp)
    target_link_libraries(merged_lap_timeline PRIVATE tnrp)
    add_test(NAME merged_lap_timeline COMMAND merged_lap_timeline)
    add_executable(recording_names tests/RecordingNames.cpp)
    target_link_libraries(recording_names PRIVATE tnrp)
    add_test(NAME recording_names COMMAND recording_names)
    add_executable(v6_patches tests/V6Patches.cpp)
    target_link_libraries(v6_patches PRIVATE tnrp)
    add_test(NAME v6_patches COMMAND v6_patches)
    add_executable(records tests/Records.cpp)
    target_link_libraries(records PRIVATE tnrp)
    add_test(NAME records COMMAND records)
    add_executable(lap_tracker tests/LapTracker.cpp)
    target_link_libraries(lap_tracker PRIVATE tnrp)
    add_test(NAME lap_tracker COMMAND lap_tracker)
endif()

# Offline length-prefixed UDP capture converter. Kept out of the default build;
# tools/udp_capture_to_tnrd/convert_capture.py builds this target explicitly.
# tools/ is gitignored, so only define the target when the local source exists.
set(TNR_UDP_CAPTURE_TOOL_SRC
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/udp_capture_to_tnrd/UdpCaptureToTnrd.cpp)
if(EXISTS ${TNR_UDP_CAPTURE_TOOL_SRC})
    add_executable(udp_capture_to_tnrd EXCLUDE_FROM_ALL ${TNR_UDP_CAPTURE_TOOL_SRC})
    target_link_libraries(udp_capture_to_tnrd PRIVATE tnrp)
endif()
