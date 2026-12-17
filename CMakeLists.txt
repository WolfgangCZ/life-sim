cmake_minimum_required(VERSION 3.20)
project(life_sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
# raylib 5.5 declares an old minimum version that CMake 4 rejects without this
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(raylib GIT_REPOSITORY https://github.com/raysan5/raylib.git GIT_TAG 5.5 GIT_SHALLOW TRUE)
FetchContent_Declare(raygui GIT_REPOSITORY https://github.com/raysan5/raygui.git GIT_TAG 4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(raylib raygui)

# Simulation core: no raylib dependency
add_library(sim STATIC src/sim.c src/sim.h src/dna.c src/dna.h src/random.h src/grounds.c src/grounds.h src/terrain.c src/terrain.h src/census.c src/census.h src/history.c src/history.h src/save.c src/lineage.c src/lineage.h src/jobs.c src/jobs.h)
find_package(Threads REQUIRED)
target_link_libraries(sim PUBLIC Threads::Threads)
target_include_directories(sim PUBLIC src)

add_executable(life_sim src/main.c)
target_include_directories(life_sim PRIVATE ${raygui_SOURCE_DIR}/src)
target_link_libraries(life_sim PRIVATE sim raylib)

add_executable(life_headless src/headless.c)
target_link_libraries(life_headless PRIVATE sim)

# Includes sim.c itself, so it links only the rest
add_executable(life_test tests/test_sim.c src/grounds.c src/terrain.c src/census.c src/history.c src/save.c src/lineage.c src/dna.c src/jobs.c)
target_link_libraries(life_test PRIVATE Threads::Threads)

# $<0:> stops Visual Studio from adding a Release/ subfolder
set_target_properties(life_sim life_headless life_test PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin$<0:>")

if(MSVC)
  target_compile_options(sim PRIVATE /W4 $<$<CONFIG:Release>:/O2>)
  target_compile_definitions(life_sim PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(sim PRIVATE -Wall -Wextra $<$<CONFIG:Release>:-O3>)
  target_link_libraries(sim PUBLIC m)
  target_link_libraries(life_test PRIVATE m)
  if(MINGW)  # no compiler DLLs needed next to the programs
    target_link_options(life_sim PRIVATE -static)
    target_link_options(life_headless PRIVATE -static)
    target_link_options(life_test PRIVATE -static)
  endif()
endif()
