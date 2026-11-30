cmake_minimum_required(VERSION 3.28)
# Optional official template bootstrap (Windows automatic dependency download).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake")
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)
  project(${_name} VERSION ${_version} LANGUAGES C CXX)
  include(compilerconfig)
  include(defaults)
  include(helpers)
else()
  project(obs-remote-studio VERSION 0.5.0 LANGUAGES CXX)
endif()
# Release identity supplied by CI.
set(ORS_RELEASE_TAG "v0.0.0-alpha.0" CACHE STRING "Plugin release tag")

if(NOT ORS_RELEASE_TAG MATCHES
    [=[^v?[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta|rc)\.[0-9]+)?$]=])
    message(FATAL_ERROR "Invalid ORS_RELEASE_TAG: ${ORS_RELEASE_TAG}")
endif()

message(STATUS "OBS Remote Studio version: ${ORS_RELEASE_TAG}")

add_library(ors-release-identity INTERFACE)
target_compile_definitions(ors-release-identity INTERFACE
    "ORS_RELEASE_TAG=\"${ORS_RELEASE_TAG}\"")

enable_testing()
add_executable(ors-build-version-test tests/release_build_version_test.cpp)
target_compile_features(ors-build-version-test PRIVATE cxx_std_17)
target_link_libraries(ors-build-version-test PRIVATE ors-release-identity)
add_test(NAME ors-build-version
    COMMAND ors-build-version-test "${ORS_RELEASE_TAG}")

find_package(libobs CONFIG REQUIRED)
find_package(obs-frontend-api CONFIG REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network)
add_library(${PROJECT_NAME} MODULE src/plugin.cpp src/transform_math.hpp src/scene_follow.hpp src/preview_refresh.hpp src/reconnect_policy.hpp src/production.hpp src/production_alpha2.hpp src/release_version.hpp src/release_assets.hpp src/release_update.hpp)
target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_17)
target_link_libraries(${PROJECT_NAME} PRIVATE ors-release-identity)
target_link_libraries(${PROJECT_NAME} PRIVATE OBS::libobs Qt6::Core Qt6::Widgets Qt6::Network)
if(WIN32)
  target_link_libraries(${PROJECT_NAME} PRIVATE shell32)
endif()
if(TARGET OBS::obs-frontend-api)
  target_link_libraries(${PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
elseif(TARGET OBS::frontend-api)
  target_link_libraries(${PROJECT_NAME} PRIVATE OBS::frontend-api)
else()
  message(FATAL_ERROR "No OBS frontend API target found")
endif()
set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "" OUTPUT_NAME "obs-remote-studio")
if(COMMAND set_target_properties_plugin)
  set_target_properties_plugin(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "obs-remote-studio")
else()
  install(TARGETS ${PROJECT_NAME} LIBRARY DESTINATION bin/64bit RUNTIME DESTINATION bin/64bit)
endif()

# Standalone update staging helper (no OBS or Qt runtime dependency).
add_subdirectory(updater)

# Opt-in URL policy regression test (no OBS runtime needed).
add_executable(ors-github-update-source-test EXCLUDE_FROM_ALL tests/github_update_source_test.cpp)
target_compile_features(ors-github-update-source-test PRIVATE cxx_std_17)
target_link_libraries(ors-github-update-source-test PRIVATE Qt6::Core)
