cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
# Windows: runtime incluido, para no pedir instalar nada más
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(PocketRef VERSION 0.4.0 LANGUAGES C CXX)
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8)
endif()

if(JUCE_DIR_LOCAL)
  add_subdirectory(${JUCE_DIR_LOCAL} juce EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.10 GIT_SHALLOW ON)
  FetchContent_MakeAvailable(JUCE)
endif()

set(PR_FORMATS VST3 Standalone)
if(APPLE)
  list(APPEND PR_FORMATS AU)
endif()
option(PR_INSTALL "Copiar el plugin a la carpeta de plugins del usuario" OFF)

juce_add_plugin(PocketRef
  COMPANY_NAME "DLT Records"
  BUNDLE_ID "com.dltrecords.pocketref"
  PLUGIN_MANUFACTURER_CODE Dltr
  PLUGIN_CODE Pkrf
  FORMATS ${PR_FORMATS}
  PRODUCT_NAME "PocketRef"
  VST3_CATEGORIES Fx Analyzer
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE
  AU_MAIN_TYPE kAudioUnitType_Effect
  COPY_PLUGIN_AFTER_BUILD ${PR_INSTALL})

juce_add_binary_data(PocketRefWeb SOURCES web/index.html
  assets/Pixel.ttf assets/Rubik.ttf assets/RubikBlack.ttf
  assets/Pixel.woff2 assets/Rubik.woff2 assets/RubikBlack.woff2)
set_target_properties(PocketRefWeb PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(PR_SOURCES Source/Processor.cpp Source/Editor.cpp Source/Server.cpp third_party/qrcodegen.cpp)
set(PR_DEFS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
set(PR_LIBS juce::juce_audio_utils juce::juce_dsp PocketRefWeb)

target_sources(PocketRef PRIVATE ${PR_SOURCES})
target_compile_definitions(PocketRef PUBLIC ${PR_DEFS})
target_link_libraries(PocketRef PRIVATE ${PR_LIBS} PUBLIC juce::juce_recommended_config_flags)

option(PR_TESTS "Compilar el host de prueba" OFF)
if(PR_TESTS)
  juce_add_console_app(PocketRefTestHost)
  target_sources(PocketRefTestHost PRIVATE tests/TestHost.cpp ${PR_SOURCES})
  target_compile_definitions(PocketRefTestHost PRIVATE ${PR_DEFS} JUCE_MODAL_LOOPS_PERMITTED=1 JucePlugin_Name="PocketRef")
  target_link_libraries(PocketRefTestHost PRIVATE ${PR_LIBS} juce::juce_recommended_config_flags)
  juce_add_console_app(PocketRefCodecTest)
  target_sources(PocketRefCodecTest PRIVATE tests/CodecTest.cpp)
  target_compile_definitions(PocketRefCodecTest PRIVATE ${PR_DEFS})
  target_link_libraries(PocketRefCodecTest PRIVATE juce::juce_dsp juce::juce_recommended_config_flags)
endif()
