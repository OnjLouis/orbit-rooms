cmake_minimum_required(VERSION 3.22)
project(OrbitRooms VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT EXISTS "${JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "Set JUCE_DIR to the JUCE 8 checkout documented in README.md")
endif()

set(formats VST3)
if(APPLE)
    list(APPEND formats AU)
    # Match Harmonic Thread's AU host-value and accessibility behavior.
    set(juce_source "${CMAKE_CURRENT_BINARY_DIR}/juce-source")
    file(COPY "${JUCE_DIR}/" DESTINATION "${juce_source}" PATTERN ".git" EXCLUDE)
    set(wrapper "${juce_source}/modules/juce_audio_plugin_client/juce_audio_plugin_client_AU_1.mm")
    file(READ "${wrapper}" au_source)
    set(old_value "const float value = (float) *(pv->inValue);")
    set(holder_anchor "        Rectangle<int> getSizeToContainChild()")
    string(FIND "${au_source}" "${old_value}" old_position)
    string(FIND "${au_source}" "${holder_anchor}" holder_position)
    if(old_position EQUAL -1 OR holder_position EQUAL -1)
        message(FATAL_ERROR "Review AU current-value handling and the editor wrapper before changing JUCE")
    endif()
    string(REPLACE "${old_value}" "const float value = pv->inValue != nullptr ? *pv->inValue\n                                    : param->getValue() * getMaximumParameterValue (param);" au_source "${au_source}")
    string(REPLACE "${holder_anchor}" "        std::unique_ptr<AccessibilityHandler> createAccessibilityHandler() override\n        {\n            return std::make_unique<AccessibilityHandler> (*this, AccessibilityRole::ignored);\n        }\n\n${holder_anchor}" au_source "${au_source}")
    file(WRITE "${wrapper}" "${au_source}")
elseif(MSVC)
    # Build JUCE's separately configured manifest helper with the parent CRT.
    set(juce_source "${CMAKE_CURRENT_BINARY_DIR}/juce-source")
    file(COPY "${JUCE_DIR}/" DESTINATION "${juce_source}" PATTERN ".git" EXCLUDE)
    set(utils "${juce_source}/extras/Build/CMake/JUCEUtils.cmake")
    file(READ "${utils}" helper_source)
    set(anchor "            \"-Dhelper_name=\${helper_name}\"")
    string(FIND "${helper_source}" "${anchor}" helper_position)
    if(helper_position EQUAL -1)
        message(FATAL_ERROR "Review the VST3 manifest helper before changing JUCE")
    endif()
    string(REPLACE "${anchor}" "${anchor}\n            \"-DCMAKE_BUILD_TYPE=$<CONFIG>\"\n            \"-DCMAKE_MSVC_RUNTIME_LIBRARY=\${CMAKE_MSVC_RUNTIME_LIBRARY}\"" helper_source "${helper_source}")
    file(WRITE "${utils}" "${helper_source}")
else()
    set(juce_source "${JUCE_DIR}")
endif()

add_subdirectory("${juce_source}" juce)
juce_add_plugin(OrbitRooms PRODUCT_NAME "Orbit Rooms" COMPANY_NAME OnjMusic
    BUNDLE_ID com.onjmusic.orbitrooms PLUGIN_MANUFACTURER_CODE OnjM PLUGIN_CODE OrRm
    FORMATS ${formats} IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Fx Spatial Reverb AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE AU_SANDBOX_SAFE TRUE)
target_sources(OrbitRooms PRIVATE Source/Plugin.cpp)
target_compile_definitions(OrbitRooms PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(OrbitRooms PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)

set(ORBIT_ROOMS_CLAP_DIR "" CACHE PATH "clap-juce-extensions checkout with submodules")
if(ORBIT_ROOMS_CLAP_DIR)
    add_subdirectory("${ORBIT_ROOMS_CLAP_DIR}" clap-juce-extensions)
    clap_juce_extensions_plugin(TARGET OrbitRooms CLAP_ID com.onjmusic.orbitrooms
        CLAP_FEATURES audio-effect stereo reverb utility)
endif()

set(ORBIT_ROOMS_VST2_HEADERS "" CACHE PATH "Xaymar VST2-compatible header directory")
if(WIN32 AND ORBIT_ROOMS_VST2_HEADERS)
    add_library(OrbitRooms_VST2 MODULE Source/Vst2Wrapper.cpp)
    target_include_directories(OrbitRooms_VST2 SYSTEM PRIVATE "${ORBIT_ROOMS_VST2_HEADERS}")
    target_link_libraries(OrbitRooms_VST2 PRIVATE OrbitRooms juce::juce_audio_utils juce::juce_recommended_config_flags)
    math(EXPR legacy_version "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
    target_compile_definitions(OrbitRooms_VST2 PRIVATE ORBIT_ROOMS_VST2_VERSION=${legacy_version})
    set_target_properties(OrbitRooms_VST2 PROPERTIES OUTPUT_NAME "Orbit Rooms"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/VST2")
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(orbit-dsp-tests Tests/DspTests.cpp)
    target_include_directories(orbit-dsp-tests PRIVATE Source)
    add_test(NAME orbit-dsp COMMAND orbit-dsp-tests)

    juce_add_console_app(orbit-host PRODUCT_NAME orbit-host)
    target_sources(orbit-host PRIVATE Tests/Host.cpp)
    target_compile_definitions(orbit-host PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(orbit-host PRIVATE juce::juce_audio_processors)
endif()

