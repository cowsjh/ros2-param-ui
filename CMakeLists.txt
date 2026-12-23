cmake_minimum_required(VERSION 3.22)
project(param_ui CXX)
include(CTest)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC_SEARCH_PATHS ${CMAKE_SOURCE_DIR}/ui)
add_compile_options(-Wall -Wextra)

find_package(ament_cmake REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(param_ui
  src/main.cpp src/main_window.cpp src/param.cpp src/param_row.cpp src/path_edit.cpp src/ssh.cpp src/builder.cpp
  src/build_dialog.cpp src/demo_data.cpp
  ui/main_window.ui ui/build_settings.ui resources/resources.qrc)
target_link_libraries(param_ui PRIVATE Qt6::Widgets)
install(TARGETS param_ui DESTINATION lib/${PROJECT_NAME})

if(BUILD_TESTING)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  add_executable(test_path_edit test/test_path_edit.cpp src/path_edit.cpp src/ssh.cpp)
  target_link_libraries(test_path_edit PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME test_path_edit COMMAND test_path_edit)
  add_executable(test_param test/test_param.cpp src/param.cpp)
  target_link_libraries(test_param PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME test_param COMMAND test_param)
  add_executable(test_builder test/test_builder.cpp src/builder.cpp src/ssh.cpp)
  target_link_libraries(test_builder PRIVATE Qt6::Core Qt6::Test)
  # One process per case, so that ctest -j runs the colcon builds side by side.
  foreach(case onlyPackagesWithChangedYamlAreBuilt linkedWorkspaceNeedsNoBuild cancelStopsTheWholeGroup missingRepoIsAnError)
    add_test(NAME builder_${case} COMMAND test_builder ${case})
  endforeach()
  set_tests_properties(test_path_edit PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()
ament_package()
