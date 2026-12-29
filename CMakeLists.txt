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

# Gomocup's computers have AVX2, and so does nearly every PC since 2013.
option(GOBANG_AVX2 "Use AVX2 on x86-64" ON)
if(GOBANG_AVX2 AND (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" OR CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64"))
  if(MSVC)
    add_compile_options(/arch:AVX2)
  else()
    add_compile_options(-march=haswell)
    if(MINGW)
      # Windows aligns the stack to 16 bytes only, which GCC does not always allow for.
      add_compile_options(-Wa,-muse-unaligned-vector-move)
    endif()
  endif()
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
  # No DLLs to ship, no symbols, and more room than the default 1 MB for long forced lines.
  target_link_options(pbrain-gobang64 PRIVATE -static -s -Wl,--stack,8388608)
endif()
# The program looks for its networks in its own folder.
add_custom_command(TARGET pbrain-gobang64 POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
                   ${CMAKE_SOURCE_DIR}/nets/freestyle15.bin ${CMAKE_SOURCE_DIR}/nets/freestyle20.bin
                   ${CMAKE_SOURCE_DIR}/nets/standard15.bin $<TARGET_FILE_DIR:pbrain-gobang64>)

find_package(Threads REQUIRED)
add_executable(tuner tools/tuner.cpp)
target_link_libraries(tuner PRIVATE engine Threads::Threads)
if(MINGW)
  target_link_options(tuner PRIVATE -static)
endif()

enable_testing()
add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE engine)
if(MINGW)
  target_link_options(engine_tests PRIVATE -static)
endif()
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
