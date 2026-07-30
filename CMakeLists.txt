cmake_minimum_required(VERSION 3.16)
project(northtown CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Wt REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CMARK REQUIRED IMPORTED_TARGET libcmark)
find_program(SASS_EXECUTABLE sass REQUIRED)

# Cache-busting query parameter for static assets; changes every rebuild.
string(TIMESTAMP BUILD_TIMESTAMP "%Y%m%d%H%M%S" UTC)

file(GLOB_RECURSE SOURCES src/*.cpp)

add_executable(northtown ${SOURCES})
target_include_directories(northtown PRIVATE src)
target_compile_definitions(northtown PRIVATE BUILD_VERSION="${BUILD_TIMESTAMP}")
target_link_libraries(northtown PRIVATE
  Wt::Wt Wt::HTTP wtdbo wtdbosqlite3 PkgConfig::CMARK
)

file(GLOB_RECURSE SCSS_SOURCES ${CMAKE_SOURCE_DIR}/resources/scss/*.scss)

add_custom_command(
  OUTPUT  ${CMAKE_SOURCE_DIR}/resources/css/northtown.css
  COMMAND ${SASS_EXECUTABLE} --no-source-map
          ${CMAKE_SOURCE_DIR}/resources/scss/northtown.scss
          ${CMAKE_SOURCE_DIR}/resources/css/northtown.css
  DEPENDS ${SCSS_SOURCES}
  COMMENT "Compiling SCSS -> CSS"
)

add_custom_target(scss_compile
  DEPENDS ${CMAKE_SOURCE_DIR}/resources/css/northtown.css
)
add_dependencies(northtown scss_compile)

add_custom_target(copy_resources ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_SOURCE_DIR}/resources $<TARGET_FILE_DIR:northtown>/resources
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_SOURCE_DIR}/content   $<TARGET_FILE_DIR:northtown>/content
  COMMENT "Copying resources and content to build directory"
)
add_dependencies(copy_resources northtown)

enable_testing()
add_subdirectory(tests)
