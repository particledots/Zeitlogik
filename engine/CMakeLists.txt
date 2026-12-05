# The zeitlogik engine. Plain C++17, no JUCE, no plugin code.
# The clock section (Spread, Probability), the logic gates with their normals, and the note handling (timing, what was
# sent, shared notes, all-off). Reusable for later plugins.

add_library(zeitlogik_engine STATIC
    src/Clock.cpp
    src/Logic.cpp
    src/Engine.cpp
    src/Presets.cpp
)

target_include_directories(zeitlogik_engine PUBLIC include)
target_compile_features(zeitlogik_engine PUBLIC cxx_std_17)

if(ZEITLOGIK_BUILD_TESTS)
    add_executable(zeitlogik_engine_test tests/engine_test.cpp)
    target_link_libraries(zeitlogik_engine_test PRIVATE zeitlogik_engine)
    add_test(NAME engine COMMAND zeitlogik_engine_test)
endif()
