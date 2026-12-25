# ZL Equalizer as a WCLAP, see circuit-forge/cmake/circuit-forge.cmake for the two configurations. It needs the submodules
# highway, zldsp_fft and, for the editor, nlopt.
cmake_minimum_required(VERSION 3.25)
project(zl-equalizer-wclap VERSION 1.4.2 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CIRCUIT_FORGE "${CMAKE_CURRENT_LIST_DIR}/../../circuit-forge" CACHE PATH "circuit-forge checkout")

# Name and manufacturer as in the original's release. The name is also the folder of the user's files
set(CIRCUIT_FORGE_JUCE_DEFINITIONS
    JucePlugin_Name="ZL Equalizer 2" JucePlugin_Desc="ZL Equalizer 2" JucePlugin_Manufacturer="ZL"
    JucePlugin_VersionString="${PROJECT_VERSION}" JucePlugin_IsSynth=0 JucePlugin_WantsMidiInput=0
    JucePlugin_ProducesMidiOutput=0 JucePlugin_IsMidiEffect=0 JucePlugin_EditorRequiresKeyboardFocus=0)
include("${CIRCUIT_FORGE}/cmake/circuit-forge-juce.cmake")

set(ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(SRC "${ROOT}/source")
set(BUNDLE "${CMAKE_BINARY_DIR}/zl-equalizer.wclap")

set(BINARY_DATA)
if(CIRCUIT_FORGE_VARIANT STREQUAL "editor") # only the editor has fonts and icons. The two logos aren't under the licence
    file(GLOB_RECURSE ICONS CONFIGURE_DEPENDS "${ROOT}/assets/icons/*.svg")
    circuit_forge_binary_data(BINARY_DATA BinaryData ${ICONS} "${ROOT}/assets/font/Inter-Subset-Medium.ttf"
        "${CMAKE_CURRENT_LIST_DIR}/fonts/NotoSansSC-Medium-Subset.otf")
endif()

# Highway's functions are in its headers, but for the few that allocate and stop
add_library(highway STATIC "${ROOT}/highway/hwy/aligned_allocator.cc" "${ROOT}/highway/hwy/abort.cc"
    "${ROOT}/highway/hwy/per_target.cc" "${ROOT}/highway/hwy/targets.cc")
target_include_directories(highway PUBLIC "${ROOT}/highway")
target_compile_definitions(highway PUBLIC HWY_COMPILE_ONLY_STATIC HWY_STATIC_DEFINE)
target_compile_options(highway PRIVATE ${CIRCUIT_FORGE_COMPILE_OPTIONS} -w)

file(GLOB_RECURSE DSP_SOURCES CONFIGURE_DEPENDS "${SRC}/dsp/*.cpp" "${SRC}/zlp/*.cpp")
add_library(zl_equalizer_processor OBJECT "${SRC}/PluginProcessor.cpp" ${DSP_SOURCES} ${BINARY_DATA})
target_include_directories(zl_equalizer_processor PUBLIC "${SRC}" "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(zl_equalizer_processor PUBLIC
    ZL_EQ_BAND_NUM=24 # as in the original's release
    ZL_PLUGIN_CURRENT_VERSION="${PROJECT_VERSION}" ZL_PLUGIN_CURRENT_HASH="ba876721")
target_compile_options(zl_equalizer_processor PRIVATE -w)
target_link_libraries(zl_equalizer_processor PUBLIC circuit_forge_juce highway)

if(CIRCUIT_FORGE_VARIANT STREQUAL "editor")
    set(BUILD_SHARED_LIBS OFF)
    foreach(option PYTHON OCTAVE MATLAB GUILE SWIG TESTS JAVA FORTRAN)
        set(NLOPT_${option} OFF CACHE BOOL "" FORCE)
    endforeach()
    add_subdirectory("${ROOT}/nlopt" nlopt EXCLUDE_FROM_ALL) # EQ match
    target_compile_options(nlopt PRIVATE ${CIRCUIT_FORGE_COMPILE_OPTIONS} -w)

    file(GLOB_RECURSE UI_SOURCES CONFIGURE_DEPENDS "${SRC}/panel/*.cpp" "${SRC}/gui/*.cpp" "${SRC}/state/*.cpp")
    add_executable(zl_equalizer_editor editor.cpp "${SRC}/PluginEditor.cpp" ${UI_SOURCES})
    target_link_libraries(zl_equalizer_processor PUBLIC nlopt)
    target_compile_definitions(zl_equalizer_processor PUBLIC # its createEditor() includes the panels
        ZLEQUALIZER_NO_THREADS=1     # the curves and analysers run from the page's message loop
        ZLEQUALIZER_STOCK_JUCE=1     # not the author's fork
        ZLEQUALIZER_TEXT_LOGO=1      # the logos aren't under the licence
        ZLEQUALIZER_IMPORT_PRESETS=1) # there is no folder to open
    target_compile_options(zl_equalizer_editor PRIVATE -w)
    target_link_libraries(zl_equalizer_editor PRIVATE zl_equalizer_processor)
    circuit_forge_editor(zl_equalizer_editor BUNDLE "${BUNDLE}" PAGE "${CMAKE_CURRENT_LIST_DIR}/index.html")
else()
    target_compile_definitions(zl_equalizer_processor PUBLIC ZLEQUALIZER_HEADLESS=1)
    add_executable(zl_equalizer_module module.cpp "${CIRCUIT_FORGE}/modules/wclap_juce/plugin.cpp")
    target_link_libraries(zl_equalizer_module PRIVATE zl_equalizer_processor)
    circuit_forge_module(zl_equalizer_module BUNDLE "${BUNDLE}")
endif()
