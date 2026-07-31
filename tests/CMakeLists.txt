find_package(Catch2 3 QUIET)

if(NOT Catch2_FOUND)
  include(FetchContent)
  FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1
  )
  FetchContent_MakeAvailable(Catch2)
endif()

include(CTest)
include(Catch)

# test_paths — header-only, no extra libs
add_executable(test_paths test_paths.cpp)
target_include_directories(test_paths PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_paths PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_paths)

# test_migrator — schema migration engine
add_executable(test_migrator test_migrator.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_migrator PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_migrator PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_migrator)

# test_content_db — tier 1 entities and queries
add_executable(test_content_db test_content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_db)

# test_content_entities — robots, sponsors, events
add_executable(test_content_entities test_content_entities.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_entities PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_entities PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_entities)

# test_media_scanner — tier 2 store, manifest scanning, unresolved-key detection
add_executable(test_media_scanner test_media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_media_scanner PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_scanner PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_media_scanner)

# test_markdown — cmark wrapper
add_executable(test_markdown test_markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp)
target_include_directories(test_markdown PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_markdown PRIVATE Catch2::Catch2WithMain PkgConfig::CMARK)
catch_discover_tests(test_markdown)
