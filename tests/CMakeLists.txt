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

# test_site_url — NORTHTOWN_SITE_URL's shape check; header-only, no extra libs
add_executable(test_site_url test_site_url.cpp)
target_include_directories(test_site_url PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_site_url PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_site_url)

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
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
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

# test_nav_model — header-only nav derivation
add_executable(test_nav_model test_nav_model.cpp)
target_include_directories(test_nav_model PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_nav_model PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_nav_model)

# test_site_shell — Task 11's header_extra seam: a non-null widget lands
# inside the <header> landmark, opaque to site_shell itself, and the
# defaulted-nullptr case (every other construction site in the tree) still
# renders exactly what it rendered before that parameter existed.
#
# BUILD_VERSION comes from the GENERATED HEADER and from nothing else. The
# top-level CMakeLists.txt does not define it as a compile definition for
# `northtown` either — it writes build/generated/build_version.hpp and puts
# that directory on the include path with a directory-scoped
# include_directories(), which tests/ inherits. site_shell.cpp and
# test_site_shell.cpp each include the header directly.
#
# This target used to add `-DBUILD_VERSION="test"` on top of that, described
# by a comment claiming it matched what the top-level did. It did not, and it
# was not harmless: the header redefines the macro (a real
# "'BUILD_VERSION' redefined" warning on every build of this target), and the
# header wins because it is included after the command line. So the stamp
# assertion below — 16 lowercase hex characters — was passing on the REAL
# stamp while the build claimed to supply "test", which is 4 characters and
# would have failed it. Remove the -D and the same test passes on the same
# value, with nothing shadowed.
add_executable(test_site_shell test_site_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/site_shell.cpp)
target_include_directories(test_site_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_site_shell PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo)
catch_discover_tests(test_site_shell)

# contrast_css — verifies the compiled stylesheet's declared pairs meet WCAG AA.
# Independent of the SCSS-time check: ensure-contrast() returns a best-effort
# color when even black or white cannot reach the target, and this catches that.
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
  add_test(
    NAME    contrast_css
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_contrast.mjs
  )
else()
  message(STATUS "Node.js not found — skipping the CSS contrast gate")
endif()

# test_asset_image — asset key resolution and placeholder behavior
add_executable(test_asset_image test_asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_asset_image PRIVATE ${CMAKE_SOURCE_DIR}/src)
# Wt::Test supplies WTestEnvironment, without which a widget cannot be
# constructed outside a running application and the process segfaults.
target_link_libraries(test_asset_image PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_asset_image)

# test_media_resource — path traversal containment
add_executable(test_media_resource test_media_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_resource.cpp)
target_include_directories(test_media_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_resource PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_media_resource)

# test_seed_loader — JSON fixtures into the content database
add_executable(test_seed_loader test_seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_seed_loader PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_seed_loader PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_seed_loader)

# test_schedule_section — heading levels in the two event views
add_executable(test_schedule_section test_schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_schedule_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_schedule_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_schedule_section)

# test_media_db — identity keys that protect the per-person opt-out
add_executable(test_media_db test_media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_media_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_media_db)

# test_alumni_section — tier 2 alumni roster, published-only filtering
add_executable(test_alumni_section test_alumni_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/alumni_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_alumni_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_alumni_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_alumni_section)

# test_staff_section — tier 2 staff roster, published-only filtering, mailto links
add_executable(test_staff_section test_staff_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/staff_section.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_staff_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_staff_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_staff_section)

# test_sponsors_section — tier grouping/order, logo/link rendering, empty tiers
add_executable(test_sponsors_section test_sponsors_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/sponsors_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_sponsors_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sponsors_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_sponsors_section)

# test_robot_routing — legacy slug redirects
add_executable(test_robot_routing test_robot_routing.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/robot_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_robot_routing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_robot_routing PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 PkgConfig::CMARK)
catch_discover_tests(test_robot_routing)

# test_contact_guard — abuse controls, no widgets or database involved.
# Threads::Threads is needed for the rate limiter's concurrency test.
find_package(Threads REQUIRED)
add_executable(test_contact_guard test_contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp)
target_include_directories(test_contact_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_guard PRIVATE Catch2::Catch2WithMain Threads::Threads)
catch_discover_tests(test_contact_guard)

# test_contact_db — submission persistence
add_executable(test_contact_db test_contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_contact_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_contact_db)

# test_contact_form_section — widget-level accessibility properties
add_executable(test_contact_form_section test_contact_form_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/contact_form_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_contact_form_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_form_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_contact_form_section)

# test_auth_role — the authority model: role/capability mapping, no I/O
add_executable(test_auth_role test_auth_role.cpp)
target_include_directories(test_auth_role PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_role PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_auth_role)

# test_password_rules — NIST SP 800-63B policy, no database involved
add_executable(test_password_rules test_password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp)
target_include_directories(test_password_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_rules PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_password_rules)

# test_user_db — accounts, credentials, tokens, and the guards on removal.
# OpenSSL::Crypto supplies RAND_bytes and EVP_sha256 for token handling.
# Threads::Threads is needed for the concurrent-demotion regression test,
# which races two real connections against each other with std::thread.
add_executable(test_user_db test_user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_user_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_user_db)

# test_members_section — which controls render for which session. A rendering
# bug in this widget is an authorization bug, so it is pinned at unit level
# rather than left to the e2e suite.
add_executable(test_members_section test_members_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/members_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/user_admin_widget.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  # Task 6: user_admin_widget.cpp now renders a QR beside the claim link
  # through qr::svg_for, and svg.cpp calls into matrix/encoder/galois in turn
  # — an undefined reference at link time without all four, not a missing
  # image.
  ${CMAKE_SOURCE_DIR}/src/qr/svg.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp
  # Task 12: members_section.cpp now calls into tasks::task_db for the
  # per-account preference toggles — an undefined reference at link time
  # without these, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: members_section now holds a mail::service&, and mail_service.cpp
  # itself calls into every other mail/*.cpp file below — an undefined
  # reference at link time without all of them, not a missing screen. Same
  # full set test_mail_service links, plus contact_db.cpp: mail::service's
  # own tick_now() reads the contact digest through contact_db, which none of
  # this target's other sources construct.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp
  # Part C: build_reset_form() composes its message through
  # mail::compose_password_reset — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/mail/reset_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp)
target_include_directories(test_members_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_members_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_members_section)

# test_user_admin_widget — attribute-presence facts (per-row aria-label) that
# axe found only by rendering a real logged-in roster. Source and link lists
# are test_members_section's, minus contact_guard.cpp: this widget has no
# rate-limiter dependency of its own.
add_executable(test_user_admin_widget test_user_admin_widget.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/user_admin_widget.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  # Task 6: user_admin_widget.cpp now renders a QR beside the claim link
  # through qr::svg_for, and svg.cpp calls into matrix/encoder/galois in turn
  # — an undefined reference at link time without all four, not a missing
  # image.
  ${CMAKE_SOURCE_DIR}/src/qr/svg.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_user_admin_widget PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_admin_widget PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_user_admin_widget)

# test_claim_page — the page's three states, each of which must carry exactly
# one <h1>. The e2e axe sweep can only reach a live token, so the states that
# only appear after a rebuild are pinned here.
add_executable(test_claim_page test_claim_page.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/claim_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_claim_page PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_claim_page PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_claim_page)

# test_session_cookie — the cookie attributes, which are easy to get wrong and
# invisible from outside. Whether it is actually set is an e2e question.
add_executable(test_session_cookie test_session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp)
target_include_directories(test_session_cookie PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_session_cookie PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_session_cookie)

# test_section_types — the declared registry the renderer dispatches from and
# the editor reads. Header-only, no database and no widgets.
add_executable(test_section_types test_section_types.cpp)
target_include_directories(test_section_types PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_section_types PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_section_types)

# test_content_writes — the update/delete/reorder path the admin editors use.
# Separate from test_content_db, which covers seeding and the read queries.
add_executable(test_content_writes test_content_writes.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_writes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_writes PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_writes)

# test_entity_snapshot — tier-1 entity <-> JSON, shared by revisions and
# export. No database and no widgets: the serialisation is the unit.
add_executable(test_entity_snapshot test_entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp)
target_include_directories(test_entity_snapshot PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_entity_snapshot PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_entity_snapshot)

# --export-content's own guards, driven through the real binary.
#
# No new executable: these follow contrast_css's precedent above and run a built
# target directly. The guard they cover protects the only hand-written copy of
# the site's content, and it lives in main.cpp — which has no unit test and
# needs none for a std::filesystem::exists check, but did need something that
# re-runs when the code changes rather than a transcript in a report.
#
# The approot EXISTS and holds no northtown.db. That is the whole point, and the
# first version of these two tests got it wrong: they pointed --approot at a
# NONEXISTENT directory, where SQLite cannot create a database whatever the
# guard does, so the command exits non-zero either way and both tests passed
# with the code under test deleted. Vacuous. An existing-but-empty directory is
# the actual shape of a typo'd --approot and the only case where the guard is
# load-bearing — without it, content_db manufactures a database there and the
# export writes empty fixtures over the destination with exit 0.
#
# The directory is made by a setup fixture rather than at configure time. It has
# to exist when the test RUNS, and a configure-time file(MAKE_DIRECTORY) is a
# build artefact — it survives until something deletes it, which is exactly what
# a `rm -rf` of a stale directory or a mutated run leaving a northtown.db behind
# would do. The reset step is why this is two tests rather than one: a stray
# database in that directory would silently make the guard tests pass for the
# wrong reason ever after.
set(EXPORT_GUARD_APPROOT     ${CMAKE_CURRENT_BINARY_DIR}/approot-without-a-database)
set(EXPORT_GUARD_DESTINATION ${CMAKE_CURRENT_BINARY_DIR}/export-guard-destination)

add_test(
  NAME    export_guard_reset
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${EXPORT_GUARD_APPROOT} ${EXPORT_GUARD_DESTINATION}
)
set_tests_properties(export_guard_reset PROPERTIES FIXTURES_SETUP export_guard)

add_test(
  NAME    export_guard_make_approot
  COMMAND ${CMAKE_COMMAND} -E make_directory ${EXPORT_GUARD_APPROOT}
)
set_tests_properties(export_guard_make_approot PROPERTIES
  FIXTURES_SETUP export_guard
  DEPENDS        export_guard_reset
)

add_test(
  NAME    export_content_refuses_a_missing_database
  COMMAND $<TARGET_FILE:northtown>
          --approot ${EXPORT_GUARD_APPROOT}
          --export-content ${EXPORT_GUARD_DESTINATION}
)
set_tests_properties(export_content_refuses_a_missing_database PROPERTIES
  FIXTURES_REQUIRED       export_guard
  PASS_REGULAR_EXPRESSION "no database at.*approot-without-a-database"
)

# Separate case rather than a second property on the one above:
# PASS_REGULAR_EXPRESSION makes ctest ignore the exit code entirely, so the
# message and the exit status cannot be asserted by the same test. The exit
# status matters on its own — a script driving this command reads 0 as success,
# and silently exporting nothing is the failure this whole guard exists for.
add_test(
  NAME    export_content_refuses_a_missing_database_with_a_failing_exit_code
  COMMAND $<TARGET_FILE:northtown>
          --approot ${EXPORT_GUARD_APPROOT}
          --export-content ${EXPORT_GUARD_DESTINATION}
)
set_tests_properties(export_content_refuses_a_missing_database_with_a_failing_exit_code PROPERTIES
  FIXTURES_REQUIRED export_guard
  # Runs after the case above, so a mutated build that got as far as creating a
  # database in the approot does not have this one silently exit 1 for a
  # different reason.
  DEPENDS           export_content_refuses_a_missing_database
  WILL_FAIL         TRUE
)

# test_content_export — the database back out to tier-1 fixtures, and the round
# trip that closes: fixtures seed, the CMS edits, export produces fixtures
# again. seed_loader.cpp is linked because the round trip is only a round trip
# if the real reader can read what the writer wrote — a test that re-parsed the
# export with the exporter's own code would pass on a private format nothing
# else understands. No widgets: the serialisation and the file writing are the
# unit, and the dashboard button that calls them is pinned in test_admin_shell.
add_executable(test_content_export test_content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/content/seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_content_export PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_export PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_export)

# test_revision_db — content history: numbering, per-entity isolation, the
# actor/summary fields the history screen reads, and revert_to, which writes a
# restored snapshot over live content rows. Threads::Threads is needed for the
# concurrent-save race test, which races two real connections against each
# other with std::thread (see test_user_db's equivalent).
#
# revert_to lives in history_view.cpp beside the screen that calls it, which is
# why a database-level test file links the admin widget tail (admin_shell,
# page_editor, form_field) and user_db behind it. Splitting the function into
# its own translation unit purely to shorten this list would put the write path
# somewhere other than the screen that drives it, which is worse.
add_executable(test_revision_db test_revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  # admin_shell.cpp routes /admin into the dashboard, the inbox, the
  # media screen and the people screen beneath it; linking one without
  # the others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # The screen now reconciles <media_dir>/tasks/ against the task_attachment
  # table and reports what disagrees. attachment_orphans.cpp asks the SERVING
  # route (attachment_resource::parse_attachment_kind / stored_name_for) what
  # names this store can hold rather than keeping a second copy of that rule,
  # so the resource comes with it — an undefined reference at link time
  # otherwise, not a missing feature.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # ... and task_db itself, which attachment_review.cpp calls for
  # all_attachments/remove_attachment/settings. task_db_collab.cpp holds the
  # Part B half of that class (mentions.cpp is what IT calls) — the three are
  # one class split across three files, so linking one alone is an undefined
  # reference.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  # media_editor.cpp now calls into manifest_writer, which media_scanner.cpp
  # and manifest_document.cpp alone do not provide — an undefined reference,
  # not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  # dashboard_view.cpp now reads the inbox's unhandled count, so its object
  # file references contact_db's member functions whether or not this file's
  # tests exercise that path — an undefined reference at link time, not a
  # missing screen.
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_revision_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_revision_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_revision_db)

# test_history_view — the /admin/history screen and the wiring between its
# Revert button and revert_to. The logic that button reaches is pinned in
# test_revision_db.cpp; this file exists so the button is pinned to it. A
# render-only test here would leave the connection deletable with ctest green.
add_executable(test_history_view test_history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  # admin_shell.cpp routes /admin into the dashboard, the inbox, the
  # media screen and the people screen beneath it; linking one without
  # the others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_history_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_history_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_history_view)

# test_admin_shell — the admin frame's structure and the routing function
# behind it. A missing or duplicated h1 is an axe failure, and the sub-nav's
# aria-current is the only non-visual signal of which screen is active.
#
# The database sources are here for render_admin_screen's tests, not the
# widget's: a render_context holds references to five stores, so pinning which
# /admin/* paths answer and which become the site's 404 means standing all of
# them up. Tasks 10-13 reuse the same fixture.
add_executable(test_admin_shell test_admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  # admin_shell.cpp routes /admin into the dashboard, the inbox, the
  # media screen and the people screen beneath it; linking one without
  # the others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  # render_admin_screen dispatches /admin/pages and /admin/pages/<slug> into
  # the page editor, and /admin/history into the history view, so the shell no
  # longer links without either.
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # content_page.cpp and its section renderers, pulled in by Task 9's preview
  # test: a page is rendered through the same dispatcher the live site uses,
  # not a stub, so the h1/banner ordering check is real.
  ${CMAKE_SOURCE_DIR}/src/pages/content_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/section_renderers.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/alumni_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/contact_form_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/members_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/user_admin_widget.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/schedule_section.cpp
  # Task 6: user_admin_widget.cpp now renders a QR beside the claim link
  # through qr::svg_for, and svg.cpp calls into matrix/encoder/galois in turn
  # — an undefined reference at link time without all four, not a missing
  # image.
  ${CMAKE_SOURCE_DIR}/src/qr/svg.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/sponsors_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/staff_section.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp
  # Part C: build_reset_form() composes its message through
  # mail::compose_password_reset — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/mail/reset_mail.cpp)
target_include_directories(test_admin_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_admin_shell PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto PkgConfig::CMARK)
catch_discover_tests(test_admin_shell)

# test_page_editor — which fields render for which section type, and that
# person-typed text survives WText's format-before-text ordering.
add_executable(test_page_editor test_page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  # admin_shell.cpp routes /admin into the dashboard, the inbox, the
  # media screen and the people screen beneath it; linking one without
  # the others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  # admin_shell.cpp routes /admin/history into the history view; linking one
  # without the other is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_page_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_page_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_page_editor)

# test_entity_editors — the robot, sponsor and event editors. Three screens
# rather than one engine, so the shape each guard protects is different: a
# robot's slug can 500 two pages at once, a sponsor's tier can remove it from
# the site with no error anywhere, and an event's empty end time must survive a
# round trip through a form as an empty end time.
#
# The same source and link lists as test_page_editor, plus the three editors:
# admin_shell.cpp routes into all four, so linking one without the others is an
# undefined reference rather than a missing screen.
add_executable(test_entity_editors test_entity_editors.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  # admin_shell.cpp routes /admin into the dashboard, the inbox, the
  # media screen and the people screen beneath it; linking one without
  # the others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_entity_editors PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_entity_editors PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_entity_editors)

# test_inbox_view — the contact inbox, including its plain-text rendering rule.
# Source and link lists copied from test_page_editor: admin_shell.cpp routes
# into the dashboard and history view, so linking one without the others is an
# undefined reference, not a missing screen.
add_executable(test_inbox_view test_inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  # admin_shell.cpp now also routes /admin/media into the media screen
  # and /admin/media/people into the people screen beneath it; linking
  # one without the others is an undefined reference, not a missing
  # screen.
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_inbox_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_inbox_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_inbox_view)

# test_media_editor — the assets and media items screen. Source and link
# lists copied from test_inbox_view: admin_shell.cpp routes into the
# dashboard and history view, so linking one without the others is an
# undefined reference, not a missing screen. Threads::Threads is needed for
# the concurrent-save race test, which races a background file-rewriter
# against manifest_writer::save()'s own reload-then-write window — the only
# way to make that refusal fire deterministically from outside.
find_package(Threads REQUIRED)
add_executable(test_media_editor test_media_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  # admin_shell.cpp now also routes /admin/media/people into the people
  # screen beneath the media screen; linking one without the other is an
  # undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_media_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_media_editor)

# test_people_editor — the staff and alumni screen, and the takedown. Source
# and link lists copied from test_media_editor: admin_shell.cpp routes into
# the same screens either way, so linking one without the others is an
# undefined reference, not a missing screen. Threads::Threads is unused here
# but kept for parity with the list it was copied from.
add_executable(test_people_editor test_people_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_people_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_people_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_people_editor)

# test_attachment_review — /admin/media/tasks: the board-wide list of every
# attached file, and the takedown that unlinks one. Source and link lists
# copied from test_people_editor for the reason that stanza gives — the
# admin_shell this screen builds on routes into every other admin screen,
# so linking one without the others is an undefined reference.
add_executable(test_attachment_review test_attachment_review.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  # /admin/media/tasks. admin_shell.cpp dispatches into it exactly as it
  # does /admin/media/people, so linking admin_shell without this is an
  # undefined reference, not a missing screen. tasks/permissions.cpp comes
  # with it: the screen re-derives permissions::take_down_attachments at
  # write time through permissions_for.
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # attachment_review.cpp reports what disagrees between <media_dir>/tasks/ and
  # the task_attachment table, through attachment_orphans.cpp — which asks the
  # serving route itself what names this store can hold. See the first target
  # in this file that links the pair.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  # media_editor.cpp now calls into media::sniff/filename_for/strip_metadata
  # for accept_upload, which media_scanner.cpp and manifest_document.cpp
  # alone do not provide — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  # render_context now holds a tasks::task_db&, and admin_test_fixture.hpp's
  # database bundle constructs one — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_attachment_review PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_review PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_attachment_review)

# test_manifest_document — the manifest as a value: parse, validate, serialise.
# No database and no writing; this is the validator both startup and the CMS use.
add_executable(test_manifest_document test_manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp)
target_include_directories(test_manifest_document PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_manifest_document PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_manifest_document)

# test_manifest_writer — the ONLY writer of media/manifest.json. Refusal,
# backup, atomic replace and re-scan. A test that passes against a broken
# writer costs a privacy guarantee, not a bug.
add_executable(test_manifest_writer test_manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_manifest_writer PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_manifest_writer PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_manifest_writer)

# test_upload_guard — sniffing, the size cap, and metadata stripping. This
# parses untrusted binary; per the spec it is the most important test group in
# the sub-project. Threads::Threads is needed for the concurrent-CRC-table
# regression test — Wt serves sessions from a thread pool, so several coaches
# calling strip_png at once is the ordinary case this guards against, not an
# edge case.
add_executable(test_upload_guard test_upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp)
target_include_directories(test_upload_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_upload_guard PRIVATE Catch2::Catch2WithMain Threads::Threads)
catch_discover_tests(test_upload_guard)

# test_task_db — the tasks schema, reads, and status parsing
add_executable(test_task_db test_task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_db)

# test_attachment_orphans — reconciling <media_dir>/tasks/ against the
# task_attachment table, in both directions, and deleting neither.
#
# attachment_resource.cpp is linked for parse_attachment_kind: the scanner asks
# the SERVING route what counts as a name this store can hold, rather than
# keeping a second copy of that rule. That drags in the auth/user_db chain
# (handleRequest opens one per request to check the session cookie) exactly as
# test_attachment_resource's own stanza records — an undefined reference at
# link time otherwise, not a missing feature.
add_executable(test_attachment_orphans test_attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_attachment_orphans PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_orphans PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_attachment_orphans)

# test_task_comments — the thread, its audit, and the rule that comments
# never touch task_record or bump the task's version.
add_executable(test_task_comments test_task_comments.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_comments PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_comments PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_comments)

# test_task_watch — the three-state watch row (absent / watching /
# explicitly unwatched), auto-watch on create and assignment, and the
# per-member preferences that gate it.
add_executable(test_task_watch test_task_watch.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_watch PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_watch PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_watch)

# test_task_notifications — the derived feed: unread activity computed from
# task_event and task_comment against a per-task read watermark, with no
# notification table of its own.
add_executable(test_task_notifications test_task_notifications.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_notifications PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_notifications PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_notifications)

# test_task_digest_source — who a daily task digest is actually built for. The
# only place auth/ and tasks/ meet for mail, and the only place the digest's
# two egress gates (a verified address, a role that still holds use_task_board)
# are reachable by a test: main.cpp is linked into no test binary.
add_executable(test_task_digest_source test_task_digest_source.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/digest_source.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_digest_source PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_digest_source PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_task_digest_source)

# test_task_migration — the Part A -> Part B upgrade path. Production's
# northtown.db takes this path and no other; a fresh file never does.
add_executable(test_task_migration test_task_migration.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_migration PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_migration)

# test_task_permissions — the single mapping from capabilities plus toggles to
# what the board lets someone do. Table-driven because a crossed wire between
# two toggles is invisible to any test that flips them together.
add_executable(test_task_permissions test_task_permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp)
target_include_directories(test_task_permissions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_permissions PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_task_permissions)

# test_mentions — the @display name parser. Display names are person-typed,
# contain spaces, are not unique, and change. Pure function with no Wt, no
# database: a parsing unit pinned across every ambiguous case.
add_executable(test_mentions test_mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp)
target_include_directories(test_mentions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mentions PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_mentions)

# test_task_concurrency — optimistic concurrency, sort_order renumbering, and
# the BEGIN IMMEDIATE guard. A silently discarded write is the one failure
# mode the design refuses to ship; this is the file that proves it.
# Threads::Threads is needed for the two genuine two-connection race tests,
# which race real std::thread-driven connections against each other, exactly
# as test_user_db.cpp's and test_revision_db.cpp's concurrent-write races do.
find_package(Threads REQUIRED)
add_executable(test_task_concurrency test_task_concurrency.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_concurrency PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_concurrency PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_task_concurrency)

# test_tasks_routing — screen resolution and task-id parsing. Header-only.
add_executable(test_tasks_routing test_tasks_routing.cpp)
target_include_directories(test_tasks_routing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tasks_routing PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_tasks_routing)

# test_task_people — task types, assignees, and the cross-sub-project purge
# that keeps a removed account's assignments from outliving the account.
add_executable(test_task_people test_task_people.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_people PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_people PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_task_people)

# test_board_view — column semantics, the move menu, the live region, and
# focus restoration after the board re-renders. The focus assertion covers the
# one failure axe cannot see.
add_executable(test_board_view test_board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_board_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_board_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_board_view)

# test_task_editor — form wiring, markdown descriptions, the conflict
# recovery that must keep what the person typed, the assignee picker (Task
# 8b), and date-field validation.
#
# auth/user_db.cpp and auth/password_rules.cpp (plus OpenSSL::Crypto) are
# linked for the reason test_settings_view's own comment gives: task_editor
# now takes an auth::user_db& (Task 8b) to resolve assignee names, and
# without a REAL user_db behind it, every id in this suite would resolve
# through nothing at all rather than exercising list_users_with_capability
# and find_user_by_id the way tasks_shell.cpp wires them in production.
add_executable(test_task_editor test_task_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_editor.cpp
  # Task 9: task_editor now mounts comment_thread as its own last child.
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # Task 15: comment_thread.cpp now calls tasks::accept_attachment for its
  # own upload form, which media::sniff/strip_metadata (upload_guard.cpp)
  # is what attachment_guard.cpp itself is built on — an undefined
  # reference, not a missing screen, without both.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_task_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_editor PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto)
catch_discover_tests(test_task_editor)

# test_comment_thread — Task 9's comment thread: markdown bodies, the
# Mentioned line, soft-delete, and the author/manage_tasks split that gates
# Edit and Delete. Same source list as test_task_editor above, plus
# comment_thread.cpp itself, for the identical reason: auth::user_db& must
# be real so list_users_with_capability and find_user_by_id are actually
# exercised rather than resolving through nothing.
add_executable(test_comment_thread test_comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # Task 15: the attachment upload form calls tasks::accept_attachment
  # (attachment_guard.cpp), which is built on media::sniff/strip_metadata
  # (media/upload_guard.cpp) — see test_task_editor's identical comment
  # above.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_comment_thread PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_comment_thread PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto)
catch_discover_tests(test_comment_thread)

# test_settings_view — the /tasks/settings screen: the five toggles, task
# type CRUD (including the colour and name validation Task 10 owns), and the
# settings change log.
#
# auth/user_db.cpp and auth/password_rules.cpp (plus OpenSSL::Crypto) are
# linked, unlike the brief's original source list, so the actor-lookup
# callback's REAL branch (settings_view's fourth constructor parameter,
# wired to auth::user_db::find_user_by_id in production) has something to
# call into. Review round 1 on this task found that omitting user_db.cpp
# left every actor id in this suite resolving through the default empty
# callback — the "a removed member" fallback was pinned, but the live
# lookup, and the dangling-reference bug the wiring at tasks_shell.cpp
# originally had, were both invisible to a suite that could never reach
# that branch. See "a settings change under a real account renders its
# display name" in test_settings_view.cpp.
add_executable(test_settings_view test_settings_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/settings_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_settings_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_settings_view PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_settings_view)

# test_timeline_view — the read-only build-season timeline: a real table
# (caption, scoped headers, bars as colspan'd cells carrying their span as
# CSS custom properties), the window-overlap filter, and the undated-task
# note that keeps this view from silently disagreeing with the board about
# how much work exists.
#
# form_field.cpp is linked even though the brief's file list omits it:
# timeline_view.cpp calls add_form_field() for the window-size select's
# label, exactly as board_view.cpp and task_editor.cpp do for their own
# controls, and the executable will not link without it.
add_executable(test_timeline_view test_timeline_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_timeline_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_timeline_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_timeline_view)

# test_notifications_view — the /tasks/notifications screen: newest-first
# ordering (unread_for's own contract), the empty-state sentence, Mark all
# as read, each row's real <a> anchor to /tasks/<id>, and every notification
# kind rendered as a sentence rather than its raw stored token.
#
# auth/user_db.cpp and auth/password_rules.cpp (plus OpenSSL::Crypto) are
# linked for the same reason test_comment_thread's own stanza gives:
# notifications_view takes an auth::user_db& to resolve an actor id to a
# display name (and to "a removed member" when it does not resolve), and
# without a REAL user_db behind it that branch is never actually exercised.
add_executable(test_notifications_view test_notifications_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/notifications_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_notifications_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_notifications_view PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_notifications_view)

# test_notification_badge — Task 11's header control: the accessible name
# carrying the unread count as words, the disclosure (collapsed until
# pressed, aria-expanded tracking, Escape closing the panel and restoring
# focus to the button — the one failure axe cannot see), the five-item newest
# -first cap, the zero-unread wording, and the session_wants_notification_
# badge guard northtown_app calls before ever constructing this widget.
#
# Same source and link list as test_notifications_view above: auth/user_db.cpp
# and auth/password_rules.cpp (plus OpenSSL::Crypto) so find_user_by_id and
# the "a removed member" fallback are exercised through a REAL user_db.
add_executable(test_notification_badge test_notification_badge.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/notification_badge.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_notification_badge PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_notification_badge PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_notification_badge)

# test_tasks_shell — render_tasks_screen's routing (Task 8b, closing a gap:
# tasks_shell.cpp had zero coverage) and the settings screen's own
# capability gate. Needs a real render_context, so this links admin_test_fixture.hpp's
# database bundle rather than test_settings_view's shorter list — but NOT the
# admin widget tail (admin_shell.cpp, page_editor.cpp, and the rest):
# render_tasks_screen never calls into src/admin, and editor_fixture only
# needs each store's own constructor to run, not any admin screen's routing
# function. Model for the auth/user_db.cpp + auth/password_rules.cpp +
# OpenSSL::Crypto line is test_settings_view's own stanza, per the review
# finding recorded there: task_editor now takes an auth::user_db&, and
# without a REAL one behind it, tasks_shell.cpp's own ctx.users wiring
# (the exact dangling-capture site Task 10's Critical came from) is never
# actually exercised.
add_executable(test_tasks_shell test_tasks_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/tasks_shell.cpp
  # tasks_shell.cpp routes into all five screens; linking one without the
  # others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_editor.cpp
  # Task 9: task_editor now mounts comment_thread as its own last child.
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/settings_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_view.cpp
  # Task 10: the fourth screen, /tasks/notifications.
  ${CMAKE_SOURCE_DIR}/src/tasks/notifications_view.cpp
  # The fifth screen, /tasks/archive.
  ${CMAKE_SOURCE_DIR}/src/tasks/archive_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # Task 15: comment_thread.cpp's attachment upload form calls
  # tasks::accept_attachment, which is built on media::sniff/strip_metadata
  # — see test_task_editor's identical comment.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  # render_context's remaining stores, so editor_fixture (admin_test_fixture.hpp)
  # can construct a real one: content_db, media_db (plus manifest_writer's own
  # media_scanner.cpp/manifest_document.cpp — the same pairing test_people_editor's
  # comment explains), contact_db/contact_guard (the rate_limiter type), and
  # admin::revision_db.
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  # revision_db.cpp calls entity_kind_from_string/to_string, which live in
  # entity_snapshot.cpp — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp
  # Task 5: render_context (and, for test_members_section, members_section
  # itself) now holds a mail::service&. mail_service.cpp itself calls into
  # every other mail/*.cpp file below — an undefined reference at link time
  # without all of them, not a missing screen. Same full set test_mail_service
  # links.
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_tasks_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tasks_shell PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto PkgConfig::CMARK)
catch_discover_tests(test_tasks_shell)

# test_attachment_guard — Task 13's allow-list: size, then sniff (reusing
# media::sniff/strip_metadata wholesale, per upload_guard.cpp), then the
# named CAD/document extension list. Pure-ish unit like test_upload_guard:
# no database, so no src/db/immediate_sqlite3.cpp (header-only, does not
# exist) and no wtdbo link.
add_executable(test_attachment_guard test_attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp)
target_include_directories(test_attachment_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_guard PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_attachment_guard)

# test_attachment_resource — Task 14's containment rule and membership gate.
# authorized() takes auth::session_data by value, so the tests exercising it
# construct that struct directly and need no live database or cookie —  but
# attachment_resource.cpp itself links auth::user_db (handleRequest opens one
# per request to verify the session cookie), which pulls in the same
# migrator/password_rules/OpenSSL chain test_user_db needs. No
# src/db/immediate_sqlite3.cpp (header-only, does not exist).
add_executable(test_attachment_resource test_attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_attachment_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_resource PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_attachment_resource)

# test_archive_view — the /tasks/archive screen: the archived rows and only
# those, the empty-state sentence (rather than a <ul> a screen reader
# announces as "list, 0 items"), each row's real <a> anchor to /tasks/<id>
# carrying the task title as its own text, and the assignee names.
#
# auth/user_db.cpp and auth/password_rules.cpp (plus OpenSSL::Crypto) are
# linked for the reason test_notifications_view's stanza gives: archive_view
# takes an auth::user_db& to resolve an assignee id to a display name (and to
# "a removed member" when it does not resolve), and without a REAL user_db
# behind it that branch is never actually exercised.
add_executable(test_archive_view test_archive_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/archive_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_archive_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_archive_view PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_archive_view)

# test_mail_config — environment parsing for the mail module: the
# unconfigured state (which is what today's deployment is in), the port
# default, and the strict HH:MM parser that refuses to coerce a malformed
# time into one nobody chose.
add_executable(test_mail_config test_mail_config.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_mail_config PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_config PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_mail_config)

# test_mail_queue — the outbox: round-trip, delete-on-success (a queued
# message can carry a live takeover link, so it lives no longer than
# delivery takes), the body redaction on permanent failure, and the
# per-recipient digest watermark that is deliberately NOT task_read_mark.
add_executable(test_mail_queue test_mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_mail_queue PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_queue PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_mail_queue)

# test_mail_sender — the drain policy against a fake transport: success
# clears the row, a temporary failure keeps it (SMTP down for a minute must
# not lose a password reset), a permanent one abandons immediately rather
# than burning retries behind it, and the attempt cap stops a queue that
# would never drain.
add_executable(test_mail_sender test_mail_sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_mail_sender PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_sender PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_mail_sender)

# test_mail_scheduler — the due rule, which is pure and therefore fully
# testable: not before their time, not twice in a day, again tomorrow, and
# LATE rather than never when the site was down across the window. is_due
# takes an already-local time so none of this needs a timezone database.
add_executable(test_mail_scheduler test_mail_scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp)
target_include_directories(test_mail_scheduler PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_scheduler PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_mail_scheduler)

# test_contact_digest — what the digest says and, more importantly, what it
# does not: counts, names and a link, never a submission's body or address.
# A stored submission is person-identifying data the team chose to keep in
# one place, and mail spreads it to every inbox that address forwards to.
add_executable(test_contact_digest test_contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp)
target_include_directories(test_contact_digest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_digest PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_contact_digest)

# test_task_digest — what the task digest says and, more importantly, what it
# does not: a title, an actor's name, what happened and a link, never a
# comment's thread content, which stays behind the members gate.
add_executable(test_task_digest test_task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp)
target_include_directories(test_task_digest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_digest PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_task_digest)

# test_smtp_transport — the two things testable without a server: an
# unreachable host is TEMPORARY (abandoning it would lose a password reset
# because SMTP restarted), and send() never throws, because it runs on the
# sending thread and an escape would take every queued message with it.
# Real delivery is covered by scripts/verify-deployment.sh.
add_executable(test_smtp_transport test_smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_smtp_transport PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_smtp_transport PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_smtp_transport)

# test_mail_service — the thread's lifecycle, and above all the unconfigured
# path: no thread, no error, nothing to guard. That is the state today's
# deployment and every dev machine are in, so it has to be uneventful.
add_executable(test_mail_service test_mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_mail_service PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_service PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_mail_service)

# test_auth_migration — the auth domain's FIRST migration. The upgrade path
# is the only one a live northtown.db can take (CLAUDE.md forbids deleting it
# to re-seed), and the schema-equality case is the highest-value assertion
# here: a migration that produces a different shape from createTables() works
# today and breaks on whatever the next migration assumes.
add_executable(test_auth_migration test_auth_migration.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_auth_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_migration PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_auth_migration)

# test_user_email — the optional account address: stored unverified, proved
# once by a single-use token, un-verified again by any change, and invisible
# to senders until proved. verified_email() is the function every sender
# asks, and "present but unverified reads as absent" is the assertion that
# matters most in this file.
add_executable(test_user_email test_user_email.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_user_email PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_email PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_user_email)

# test_verify_page — the page behind a verification link: it confirms on
# arrival, explains an invalid link rather than 404ing (whoever followed it
# did nothing wrong), and prints neither the token nor the address.
add_executable(test_verify_page test_verify_page.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/verify_page.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_verify_page PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_verify_page PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_verify_page)

# test_password_reset — the self-service reset's dangerous half. The
# assertions that matter: an unverified address gets NOTHING (a claim link
# is a complete account takeover), an unknown username mints nothing at all,
# and asking twice leaves ONE live link rather than two.
add_executable(test_password_reset test_password_reset.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_password_reset PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_reset PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_password_reset)

# test_reset_mail — what the reset message says, and what it does not: no
# username (half a credential), no repeated address, a link built from the
# site URL it was handed rather than a hardcoded host, and an explicit "if
# you did not ask for this, ignore it".
add_executable(test_reset_mail test_reset_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/reset_mail.cpp)
target_include_directories(test_reset_mail PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_reset_mail PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_reset_mail)

# test_qr_galois — GF(256) arithmetic and Reed-Solomon error-correction
# codewords, the bottom layer of the claim-link QR encoder. Field structure
# (commutativity, invertibility) plus a known-answer vector from the QR
# specification's own worked example, which is the only check that catches
# a generator built against the wrong primitive polynomial.
add_executable(test_qr_galois test_qr_galois.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp)
target_include_directories(test_qr_galois PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_qr_galois PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_qr_galois)

# test_qr_encoder — byte-mode bit stream, version selection, capacity
# refusal, block splitting and interleaving. The layer above test_qr_galois:
# this is what turns text into the final interleaved codeword sequence.
add_executable(test_qr_encoder test_qr_encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp)
target_include_directories(test_qr_encoder PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_qr_encoder PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_qr_encoder)

# test_qr_matrix — function patterns (finder, timing, alignment, dark
# module, reserved format-information areas) and the zigzag data-placement
# walk. Depends on encoder.cpp/galois.cpp for qr::encode() to produce the
# symbol_data it places; the matrix itself has no dependency on either.
add_executable(test_qr_matrix test_qr_matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp)
target_include_directories(test_qr_matrix PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_qr_matrix PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_qr_matrix)

# test_qr_svg — the finished matrix rendered as inline SVG: the accessible
# name, the quiet-zone viewBox, aria-label escaping, and the refusal path.
# Depends on the whole pipeline (encoder/galois for encode(), matrix for
# finalize()) to produce the symbol svg_for() renders.
add_executable(test_qr_svg test_qr_svg.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/svg.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp)
target_include_directories(test_qr_svg PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_qr_svg PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_qr_svg)
