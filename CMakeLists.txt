cmake_minimum_required(VERSION 3.20)
project(terryc C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(taylor
  GIT_REPOSITORY https://github.com/ternary-club/taylor.git
  GIT_TAG v1.0.0)
FetchContent_MakeAvailable(taylor)

if(NOT MSVC)
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(terry src/lex.c src/parse.c src/gen.c src/terry.c)
target_include_directories(terry PUBLIC include PRIVATE src)
target_link_libraries(terry PUBLIC ternary)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "WASI" AND NOT EMSCRIPTEN)
  add_executable(terryc cli/terryc.c)
  target_link_libraries(terryc PRIVATE terry)
  install(TARGETS terryc)
endif()
