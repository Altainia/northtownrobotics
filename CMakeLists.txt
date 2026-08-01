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

# CONFIGURE_DEPENDS re-runs the glob at build time. Without it the file list is
# frozen at configure time, so a source added by a later task is silently left
# out until someone reruns cmake — and nothing warns you.
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)

add_executable(northtown ${SOURCES})
target_include_directories(northtown PRIVATE src)
target_compile_definitions(northtown PRIVATE BUILD_VERSION="${BUILD_TIMESTAMP}")
target_link_libraries(northtown PRIVATE
  Wt::Wt Wt::HTTP wtdbo wtdbosqlite3 PkgConfig::CMARK
)

# Same reasoning, and here the consequence is worse: a new partial would not
# appear in the dependency graph, edits to it would not trigger a recompile, and
# the contrast gate would keep validating stale CSS while reporting success.
file(GLOB_RECURSE SCSS_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/resources/scss/*.scss)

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

# WApplication unconditionally requests its own resourcesUrl() + a
# CSS3-transitions stylesheet on every page load (see Wt/WApplication.C),
# using files that ship with the Wt installation itself, not with this repo.
# Wt's httpd normally serves those from a "resources" subfolder of the
# docroot, but this site has its own published page at that exact path
# (/resources — see wt_config.template.xml, which moves Wt's reserved prefix
# to "wt-resources/" to free up /resources for that page). Wt's
# --resources-dir CLI fallback cannot help here: StaticReply.C hardcodes that
# fallback to requests literally starting with "/resources/", so it does not
# follow the rename. The fix used everywhere Wt is documented to expect it is
# the docroot-subfolder approach instead: give the renamed prefix a real
# subfolder in the docroot, populated from the Wt install itself.
get_filename_component(WT_INSTALL_PREFIX "${Wt_DIR}/../../.." ABSOLUTE)
set(WT_RESOURCES_SRC "${WT_INSTALL_PREFIX}/share/Wt/resources")

if(EXISTS "${WT_RESOURCES_SRC}")
  add_custom_target(copy_wt_resources ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${WT_RESOURCES_SRC}" $<TARGET_FILE_DIR:northtown>/resources/wt-resources
    COMMENT "Copying Wt's own resources (themes, transition CSS) into the docroot"
  )
  add_dependencies(copy_wt_resources northtown)
else()
  message(WARNING
    "Wt resources folder not found at ${WT_RESOURCES_SRC} — "
    "every page will 404 on its transitions stylesheet at runtime. "
    "Set Wt_DIR correctly or copy Wt's resources/ into "
    "build/resources/wt-resources/ by hand.")
endif()

enable_testing()
add_subdirectory(tests)
