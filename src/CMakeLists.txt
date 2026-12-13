# ---------------------------------------------------------------------------
# onethou_core: file formats, DSP, project logic. Portable C++20.
# ---------------------------------------------------------------------------
add_library(onethou_core STATIC
    core/FileIo.cpp
    core/Json.cpp
    audio/AudioFile.cpp
    audio/SampleBuffer.cpp
    audio/Loader.cpp
    dsp/Fft.cpp
    dsp/Render.cpp
    dsp/Tempo.cpp
    mpc/Program.cpp
    mpc/Sequence.cpp
    project/Kit.cpp
    project/LoopExport.cpp
    project/MultiLoop.cpp
    project/Randomizer.cpp
    $<$<BOOL:${WIN32}>:platform/MediaDecoder.cpp>
)
target_include_directories(onethou_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(onethou_core PUBLIC onethou_flags)
if(WIN32)
    target_link_libraries(onethou_core PUBLIC mfplat mfreadwrite mfuuid ole32)
endif()

if(ONETHOU_CORE_ONLY)
    return()
endif()

# ---------------------------------------------------------------------------
# onethou.exe
# ---------------------------------------------------------------------------
add_executable(onethou WIN32
    main.cpp
    app/App.cpp
    app/Browser.cpp
    app/KitView.cpp
    app/LoopView.cpp
    app/LiveLoopView.cpp
    app/RandomView.cpp
    app/Player.cpp
    app/Widgets.cpp
    core/AppPaths.cpp
    core/Parameter.cpp
    gfx/DrawList.cpp
    gfx/FontAtlas.cpp
    gfx/Renderer.cpp
    platform/AsioDevice.cpp
    platform/AudioDevice.cpp
    platform/FileDialog.cpp
    platform/WasapiDevice.cpp
    platform/Window.cpp
    ui/Theme.cpp
    ui/Ui.cpp
    app.rc
)
target_link_libraries(onethou PRIVATE onethou_core onethou_flags onethou_wide_entry
    d3d11 dxgi d3dcompiler gdi32 user32 shell32 ole32 oleaut32 uuid avrt winmm advapi32)

set_target_properties(onethou PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
