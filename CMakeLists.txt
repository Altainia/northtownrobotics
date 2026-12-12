cmake_minimum_required(VERSION 3.16)
project(northtown CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# A switch over an enum that leaves a value out fails the build: a new
# outcome (a publish's places_failed, say) must be handled where it is
# switched on, never fall silently past every case.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	add_compile_options(-Werror=switch)
endif()

# 4.15 is a floor, not a preference: form_field.cpp's password show/hide
# toggle calls WPasswordEdit::setTextVisible(), new in 4.15. Stating it here
# turns an older Wt into one clear configure-time message rather than a
# compile error inside a widget. The Dockerfile's WT_VERSION matches.
find_package(Wt 4.15 REQUIRED)
find_package(PkgConfig REQUIRED)
# Random token generation (RAND_bytes) and token hashing (EVP_sha256) for
# src/auth. Password hashing is Wt::Auth::BCryptHashFunction, not this.
find_package(OpenSSL REQUIRED)
pkg_check_modules(CMARK REQUIRED IMPORTED_TARGET libcmark)
# The SVG cleaner (src/media/svg_clean.cpp) parses uploads with libxml2. Only
# the API present in 2.9 is used: Ubuntu 24.04, the Docker runtime, ships 2.9,
# while a development machine may have a much newer one.
find_package(LibXml2 REQUIRED)
# Raster uploads are resized with libvips (src/media/image_shrink.cpp). Only the
# 8.15 API is used: Ubuntu 24.04, the Docker runtime, ships 8.15.
pkg_check_modules(VIPS REQUIRED IMPORTED_TARGET vips)
find_program(SASS_EXECUTABLE sass REQUIRED)

# Cache-busting query parameter for static assets. Derived from the CONTENT of
# the files it busts and regenerated at BUILD time — see
# cmake/write_build_version.cmake for why a configure-time timestamp was wrong
# in both directions.
#
# Generated HERE as well as by the build-time target below, so the header
# always exists for any target that compiles a source including it. Without
# this, a test target that compiles site_shell.cpp has no dependency ordering
# it to run after build_version_header and fails on a clean tree, sometimes —
# which is the worst kind of build bug to own.
set(BUILD_VERSION_HEADER ${CMAKE_BINARY_DIR}/generated/build_version.hpp)
execute_process(COMMAND ${CMAKE_COMMAND}
  -DCSS_FILE=${CMAKE_SOURCE_DIR}/resources/css/northtown.css
  -DJS_DIR=${CMAKE_SOURCE_DIR}/resources/js
  -DOUT_FILE=${BUILD_VERSION_HEADER}
  -P ${CMAKE_SOURCE_DIR}/cmake/write_build_version.cmake)

# Directory-scoped, so tests/ inherits it: test_site_shell compiles
# src/widgets/site_shell.cpp directly, and site_shell.cpp includes
# build_version.hpp; src/widgets/icons.hpp includes it too (for tooltip.js's
# ?v= stamp), so every target that builds an icon control needs it as well.
#
# The count is stated exactly because the previous version of this comment said
# "several test targets compile site_shell.cpp and northtown_app.cpp directly",
# and a maintainer reading it would conclude that northtown_app is already
# under unit test. It is not, and nothing here links it: **no test target
# compiles src/northtown_app.cpp**, so no unit test can construct
# northtown_app or drive handle_path. That gap is real and is recorded in
# docs/known-issues.md; what covers handle_path's per-navigation authority
# refresh today is the e2e suite (admin.spec.ts, "the authorization boundary,
# revoked mid-session"), driving the real binary through a real browser.
#
# Adding a target that does compile northtown_app.cpp is a change to this
# build, not a helper extraction — see the same entry — so if you are here
# because you are about to do that, read it first.
include_directories(${CMAKE_BINARY_DIR}/generated)

# CONFIGURE_DEPENDS re-runs the glob at build time. Without it the file list is
# frozen at configure time, so a source added by a later task is silently left
# out until someone reruns cmake — and nothing warns you.
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)

# libxcrypt: auth::hash_password hashes through crypt_gensalt_rn / crypt_rn
# (src/auth/password_hash.hpp says why not Wt's own bcrypt compute).
find_library(CRYPT_LIBRARY crypt REQUIRED)

add_executable(northtown ${SOURCES})
target_include_directories(northtown PRIVATE src)

target_link_libraries(northtown PRIVATE
  Wt::Wt Wt::HTTP wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS ${CRYPT_LIBRARY}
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

# Regenerated on every build, and ordered AFTER scss_compile so it hashes the
# CSS this build produced rather than the previous one's. northtown depends on
# it, and a target dependency completes before the dependent target compiles
# any of its own sources — which is what makes the header available to them.
add_custom_target(build_version_header
  COMMAND ${CMAKE_COMMAND}
          -DCSS_FILE=${CMAKE_SOURCE_DIR}/resources/css/northtown.css
          -DJS_DIR=${CMAKE_SOURCE_DIR}/resources/js
          -DOUT_FILE=${BUILD_VERSION_HEADER}
          -P ${CMAKE_SOURCE_DIR}/cmake/write_build_version.cmake
  BYPRODUCTS ${BUILD_VERSION_HEADER}
  COMMENT "Stamping the asset cache-busting version from asset content"
)
add_dependencies(build_version_header scss_compile)
add_dependencies(northtown build_version_header)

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
#
# Silent failure here is worse than useless: a build that can't find Wt's
# resources still succeeds, ships a binary that 404s the transitions
# stylesheet on EVERY page, and only the (not-ctest) e2e suite would ever
# catch it — so a unit-tests-only CI pipeline would report green on a
# visibly broken site. This must fail the configure step, not warn.
set(WT_RESOURCES_SRC "" CACHE PATH
  "Path to Wt's installed resources/ directory (theme CSS, the CSS3-transitions \
stylesheet WApplication requests on every page). Auto-detected from Wt_DIR and \
common install locations if not set.")

get_filename_component(WT_PREFIX_3UP "${Wt_DIR}/../../.." ABSOLUTE)
get_filename_component(WT_PREFIX_4UP "${Wt_DIR}/../../../.." ABSOLUTE)
# Two prefix depths, because Wt_DIR sits at <prefix>/lib/cmake/wt on a plain
# install but at <prefix>/lib/<triple>/cmake/wt on a multiarch/distro one —
# one directory further up.
set(WT_RESOURCES_CANDIDATES
  "${WT_PREFIX_3UP}/share/Wt/resources"
  "${WT_PREFIX_4UP}/share/Wt/resources"
  "/usr/local/share/Wt/resources"
  "/usr/share/Wt/resources"
)
list(REMOVE_DUPLICATES WT_RESOURCES_CANDIDATES)

if(NOT WT_RESOURCES_SRC)
  foreach(candidate IN LISTS WT_RESOURCES_CANDIDATES)
    if(EXISTS "${candidate}")
      set(WT_RESOURCES_SRC "${candidate}" CACHE PATH "" FORCE)
      break()
    endif()
  endforeach()
endif()

if(NOT WT_RESOURCES_SRC OR NOT EXISTS "${WT_RESOURCES_SRC}")
  string(REPLACE ";" "\n  " WT_RESOURCES_TRIED "${WT_RESOURCES_CANDIDATES}")
  message(FATAL_ERROR
    "Could not find Wt's own resources/ directory (theme CSS, plus the "
    "CSS3-transitions stylesheet WApplication requests on every page load). "
    "Without it, the build would succeed but every page 404s its "
    "transitions stylesheet at runtime.\n"
    "WT_RESOURCES_SRC is currently: '${WT_RESOURCES_SRC}'\n"
    "Candidates tried:\n"
    "  ${WT_RESOURCES_TRIED}\n"
    "Pass -DWT_RESOURCES_SRC=/path/to/Wt/resources to override.")
endif()

add_custom_target(copy_wt_resources ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${WT_RESOURCES_SRC}" $<TARGET_FILE_DIR:northtown>/resources/wt-resources
  COMMENT "Copying Wt's own resources (themes, transition CSS) into the docroot"
)
add_dependencies(copy_wt_resources northtown)

# ON for development, where `ctest --test-dir build` is the gate. OFF for the
# deployment image, which needs the northtown binary and nothing else: tests/
# pulls Catch2 in through FetchContent when the system has no package for it,
# so leaving this ON makes the image clone Catch2 at configure time and build
# roughly sixty test binaries it will never run.
option(NORTHTOWN_BUILD_TESTS "Build the unit tests" ON)
if(NORTHTOWN_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
