cmake_minimum_required(VERSION 3.20)
project(FbsCoreCheck LANGUAGES CXX)
add_library(fbs_core STATIC src/Server/Game/extensions/extension_runtime.cpp
  src/Server/Game/modes/game_mode.cpp)
target_compile_features(fbs_core PUBLIC cxx_std_20)
target_include_directories(fbs_core PUBLIC src)
if(MSVC)
  target_compile_options(fbs_core PUBLIC /utf-8 /W4)
endif()
add_executable(fbs_example example.cpp)
target_link_libraries(fbs_example PRIVATE fbs_core)
enable_testing()
add_executable(fbs_tests tests/test_main.cpp tests/test_circle_contact.cpp
  tests/test_map_geometry.cpp tests/test_core.cpp tests/test_extensions_and_shortcuts.cpp
  tests/test_game_mode.cpp)
target_link_libraries(fbs_tests PRIVATE fbs_core)
add_test(NAME core COMMAND fbs_tests)
add_test(NAME example COMMAND fbs_example)
