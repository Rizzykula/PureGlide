cmake_minimum_required(VERSION 3.22)
project(PureGlide VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.8 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(FORMATS VST3 Standalone)
if(APPLE)
  list(APPEND FORMATS AU)
endif()

function(pureglide target name code is_synth is_fx midi_out)
  juce_add_plugin(${target}
    PRODUCT_NAME "${name}" COMPANY_NAME "PureGlide" BUNDLE_ID "com.pureglide.${code}"
    PLUGIN_MANUFACTURER_CODE Pglx PLUGIN_CODE ${code} FORMATS ${FORMATS}
    IS_SYNTH ${is_synth} IS_MIDI_EFFECT ${is_fx}
    NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT ${midi_out}
    COPY_PLUGIN_AFTER_BUILD FALSE ${ARGN})
  target_sources(${target} PRIVATE src/${target}.cpp)
  target_compile_definitions(${target} PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
  target_link_libraries(${target}
    PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endfunction()

pureglide(Synth "JustBend" Pgsy TRUE FALSE FALSE VST3_CATEGORIES Instrument Synth)
pureglide(MidiFx "JustBend MIDI" Pgmf FALSE TRUE TRUE VST3_CATEGORIES Fx Tools)
pureglide(BendOne "BendOne" Pgbo TRUE FALSE FALSE VST3_CATEGORIES Instrument Synth)
pureglide(Scope "JustScope" Qlsc FALSE FALSE FALSE VST3_CATEGORIES Fx Analyzer)
pureglide(Draw "JustDraw" Qldr TRUE FALSE FALSE VST3_CATEGORIES Instrument Synth)

enable_testing()
add_executable(tuning_tests tests/test_tuning.cpp)
add_test(NAME tuning COMMAND tuning_tests)
add_executable(midifx_tests tests/test_midifx.cpp)
target_link_libraries(midifx_tests PRIVATE MidiFx)
add_test(NAME midifx COMMAND midifx_tests)
target_compile_definitions(midifx_tests PRIVATE $<TARGET_PROPERTY:MidiFx,COMPILE_DEFINITIONS>)
target_include_directories(midifx_tests PRIVATE $<TARGET_PROPERTY:MidiFx,INCLUDE_DIRECTORIES>)
add_executable(bendone_tests tests/test_bendone.cpp)
target_link_libraries(bendone_tests PRIVATE BendOne)
target_compile_definitions(bendone_tests PRIVATE $<TARGET_PROPERTY:BendOne,COMPILE_DEFINITIONS>)
target_include_directories(bendone_tests PRIVATE $<TARGET_PROPERTY:BendOne,INCLUDE_DIRECTORIES>)
add_test(NAME bendone COMMAND bendone_tests)
add_executable(synthbend_tests tests/test_synthbend.cpp)
target_link_libraries(synthbend_tests PRIVATE Synth)
target_compile_definitions(synthbend_tests PRIVATE $<TARGET_PROPERTY:Synth,COMPILE_DEFINITIONS>)
target_include_directories(synthbend_tests PRIVATE $<TARGET_PROPERTY:Synth,INCLUDE_DIRECTORIES>)
add_test(NAME synthbend COMMAND synthbend_tests)
add_executable(scope_tests tests/test_scope.cpp)
target_link_libraries(scope_tests PRIVATE Scope)
target_compile_definitions(scope_tests PRIVATE $<TARGET_PROPERTY:Scope,COMPILE_DEFINITIONS>)
target_include_directories(scope_tests PRIVATE $<TARGET_PROPERTY:Scope,INCLUDE_DIRECTORIES>)
add_test(NAME scope COMMAND scope_tests)
add_executable(draw_tests tests/test_draw.cpp)
target_link_libraries(draw_tests PRIVATE Draw)
target_compile_definitions(draw_tests PRIVATE $<TARGET_PROPERTY:Draw,COMPILE_DEFINITIONS>)
target_include_directories(draw_tests PRIVATE $<TARGET_PROPERTY:Draw,INCLUDE_DIRECTORIES>)
add_test(NAME draw COMMAND draw_tests)
