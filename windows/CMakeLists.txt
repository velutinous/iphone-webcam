cmake_minimum_required(VERSION 3.20)
project(Velvet LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
add_compile_options(/W4 /permissive- /EHsc /utf-8)

# Finds people in a webcam's picture. build.cmd fetches it with scripts/get-onnxruntime.ps1.
set(ONNXRUNTIME_DIR "" CACHE PATH "Folder with onnxruntime.dll and its headers")
if(NOT EXISTS "${ONNXRUNTIME_DIR}/onnxruntime_cxx_api.h")
    message(FATAL_ERROR "ONNX Runtime not found. Use build.cmd, or set ONNXRUNTIME_DIR (see scripts/get-onnxruntime.ps1).")
endif()

# Virtual camera media source, loaded by the Windows Camera Frame Server service.
add_library(VelvetSource SHARED
    source/MediaSource.cpp
    source/MediaSource.h
    source/Activate.cpp
    source/VelvetSource.def
    common/SharedFrame.h)
# C4458/C4324: noise from WRL's RuntimeClassFlags::value and module storage alignment.
target_compile_options(VelvetSource PRIVATE /wd4458 /wd4324)
target_link_libraries(VelvetSource PRIVATE mfplat mfuuid runtimeobject advapi32)

# Engine: discovery, connection, GPU H.264 decoding, virtual camera registration and preview (C API).
set(ENGINE_SOURCES
    engine/Engine.cpp
    engine/Engine.h
    engine/AnimatedFrame.h
    engine/Background.cpp
    engine/Background.h
    engine/Badge.cpp
    engine/ColorLut.cpp
    engine/ColorLut.h
    engine/VelvetEngine.h
    engine/DeviceBrowser.cpp
    engine/DeviceBrowser.h
    engine/Effects.h
    engine/FaceFinder.cpp
    engine/FaceFinder.h
    engine/FaceTracker.cpp
    engine/GpuDevice.cpp
    engine/GpuDevice.h
    engine/H264Decoder.cpp
    engine/H264Decoder.h
    engine/AudioBuffer.h
    engine/MicOutput.cpp
    engine/MicOutput.h
    engine/Outline.h
    engine/Overlay.h
    engine/PersonFinder.cpp
    engine/PersonFinder.h
    engine/PictureFeed.cpp
    engine/PictureFeed.h
    engine/SlowWatch.h
    engine/FrameWriter.cpp
    engine/FrameWriter.h
    engine/UsbMux.cpp
    engine/UsbMux.h
    engine/VideoEffects.cpp
    engine/VideoEffects.h
    engine/WebcamChoice.h
    engine/WebcamList.cpp
    engine/WebcamList.h
    engine/WebcamReader.cpp
    engine/WebcamReader.h
    common/SharedFrame.h)
set(ENGINE_LIBRARIES windowsapp mf mfreadwrite mfplat mfuuid mfsensorgroup wmcodecdspuuid windowscodecs d3d11 dxgi d3dcompiler gdiplus ws2_32 dnsapi ole32 advapi32 avrt propsys)
add_library(VelvetEngine SHARED ${ENGINE_SOURCES})
target_compile_definitions(VelvetEngine PRIVATE VELVET_EXPORTS)
target_include_directories(VelvetEngine SYSTEM PRIVATE ${ONNXRUNTIME_DIR})
target_link_libraries(VelvetEngine PRIVATE ${ENGINE_LIBRARIES})

# Command-line front end (the WPF desktop app in desktop/ is the main UI).
add_executable(VelvetCli cli/main.cpp)
target_link_libraries(VelvetCli PRIVATE VelvetEngine)

# Development tools: a fake iPhone stream server and a capture client for the virtual camera.
add_executable(FakePhone tools/FakePhone.cpp)
target_link_libraries(FakePhone PRIVATE mfplat mfuuid wmcodecdspuuid strmiids ws2_32 dnsapi ole32 oleaut32)

add_executable(PictureTest tools/PictureTest.cpp)
target_link_libraries(PictureTest PRIVATE VelvetEngine ws2_32)

add_executable(AudioBufferTest tools/AudioBufferTest.cpp)

add_executable(UsbTest tools/UsbTest.cpp engine/UsbMux.cpp)
target_link_libraries(UsbTest PRIVATE ws2_32)

add_executable(BackgroundTest tools/BackgroundTest.cpp engine/Background.cpp engine/VideoEffects.cpp engine/Badge.cpp engine/GpuDevice.cpp)
target_link_libraries(BackgroundTest PRIVATE VelvetEngine windowscodecs gdiplus mfplat mfuuid d3d11 dxgi d3dcompiler ole32)

add_executable(OverlayTest tools/OverlayTest.cpp engine/Background.cpp engine/ColorLut.cpp engine/FrameWriter.cpp engine/VideoEffects.cpp engine/Badge.cpp engine/GpuDevice.cpp)
target_link_libraries(OverlayTest PRIVATE VelvetEngine windowscodecs gdiplus mfplat mfuuid d3d11 dxgi d3dcompiler ole32 advapi32)

add_executable(ColorTest tools/ColorTest.cpp engine/ColorLut.cpp engine/VideoEffects.cpp engine/Badge.cpp engine/GpuDevice.cpp)
target_link_libraries(ColorTest PRIVATE gdiplus mfplat mfuuid d3d11 dxgi d3dcompiler ole32)

add_executable(CaptureTest tools/CaptureTest.cpp)
target_link_libraries(CaptureTest PRIVATE mfplat mf mfreadwrite mfuuid windowscodecs ole32)

add_executable(FrameTest tools/FrameTest.cpp engine/VideoEffects.cpp engine/Badge.cpp engine/GpuDevice.cpp)
target_link_libraries(FrameTest PRIVATE VelvetEngine gdiplus mfplat mfuuid d3d11 dxgi d3dcompiler ole32)

# VELVET_TEST_BUILD keeps their pictures out of the virtual camera of an installed Velvet.
add_executable(WebcamTest tools/WebcamTest.cpp tools/FakeWebcam.h ${ENGINE_SOURCES})
target_compile_definitions(WebcamTest PRIVATE VELVET_EXPORTS VELVET_TEST_BUILD)
target_compile_options(WebcamTest PRIVATE /wd4458)
target_include_directories(WebcamTest SYSTEM PRIVATE ${ONNXRUNTIME_DIR})
target_link_libraries(WebcamTest PRIVATE ${ENGINE_LIBRARIES})

add_executable(BlurTest tools/BlurTest.cpp engine/Background.cpp engine/VideoEffects.cpp engine/Badge.cpp engine/GpuDevice.cpp)
target_link_libraries(BlurTest PRIVATE windowscodecs gdiplus mfplat mfuuid d3d11 dxgi d3dcompiler ole32)

add_executable(PersonTest tools/PersonTest.cpp engine/FaceFinder.cpp engine/PersonFinder.cpp engine/Background.cpp engine/VideoEffects.cpp engine/Badge.cpp engine/GpuDevice.cpp)
target_include_directories(PersonTest SYSTEM PRIVATE ${ONNXRUNTIME_DIR})
target_link_libraries(PersonTest PRIVATE windowsapp windowscodecs gdiplus mfplat mfuuid d3d11 dxgi d3dcompiler ole32 user32 psapi avrt)
