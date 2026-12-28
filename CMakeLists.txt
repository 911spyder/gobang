cmake_minimum_required(VERSION 3.20)
project(gobang CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(MSVC)
  add_compile_options(/W4)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  add_compile_options(-Wall -Wextra)
endif()

add_library(engine STATIC src/patterns.cpp src/board.cpp src/eval.cpp src/net.cpp src/search.cpp src/threats.cpp)
target_include_directories(engine PUBLIC src)
if(NOT MSVC)
  # The search recurses up to 256 plies deep, so large local arrays would overflow the stack.
  target_compile_options(engine PRIVATE -Wframe-larger-than=2048)
endif()

# Gomocup requires the "pbrain-" prefix, and "64" in the name of x64 builds.
add_executable(pbrain-gobang64 src/main.cpp src/protocol.cpp)
target_link_libraries(pbrain-gobang64 PRIVATE engine)
if(MINGW)
  target_link_options(pbrain-gobang64 PRIVATE -static)
endif()

find_package(Threads REQUIRED)
add_executable(tuner tools/tuner.cpp)
target_link_libraries(tuner PRIVATE engine Threads::Threads)

enable_testing()
add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE engine)
foreach(part basic proofs-freestyle proofs-standard)
  add_test(NAME engine-${part} COMMAND engine_tests ${part})
endforeach()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME protocol COMMAND Python3::Interpreter
           ${CMAKE_SOURCE_DIR}/tests/protocol_tests.py $<TARGET_FILE:pbrain-gobang64>)
  add_test(NAME match_runner COMMAND Python3::Interpreter
           ${CMAKE_SOURCE_DIR}/tests/match_tests.py)
endif()
