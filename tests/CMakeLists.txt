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

# ---------------------------------------------------------------------------
# Module source groups.
#
# Every test target below is a plain add_executable with an explicit source
# list, because a unit test that links a module it does not use is a
# dependency nobody chose. That is still true — these variables do not change
# what any target links. What they change is that a module's file list is
# written ONCE instead of being hand-copied into every target that needs it.
#
# The lists are not a taxonomy imposed on the targets; each one is a set of
# files that the targets already linked together, all or none. Three real
# bugs came out of maintaining them by hand: two sources listed twice in one
# target, a `-DBUILD_VERSION="test"` that the generated header silently
# shadowed, and one feature that grew the same seven-line block in eight
# targets at once. See docs/known-issues.md, "Testing traps".
#
# RULES for editing these:
#   * Add a file here only when EVERY target that uses the group needs it —
#     a group is not a convenient bundle, it is a set that travels together.
#     If one target needs a different subset, that target keeps a literal
#     list. Several do; that is the intended outcome, not an oversight.
#   * A target that needs a group plus one more file writes ${GROUP} and then
#     the extra file. Do not grow the group to avoid the extra line.
#   * Never write a group AND one of its own members. CMake de-dupes sources
#     before it generates anything, so that mistake is invisible in the build
#     files — it is the same silence that hid `attachment_orphans.cpp` being
#     listed twice in `test_revision_db`, in a new form. The check at the
#     bottom of this file exists for exactly that and fails the configure.
#
# Targets whose source list is idiosyncratic stay literal on purpose:
# test_password_rules (password_rules.cpp alone), test_mentions,
# test_task_permissions, test_manifest_document, test_media_db, the four
# mail/* unit tests that each link one or two mail files, and the qr/* unit
# tests below the top of the encoder stack. Each links a strict subset of a
# group, and pulling in the whole group to shorten the line would be exactly
# the silent coupling this file is trying not to have.

# The auth store. user_db.cpp is split across these the way one class is
# split across files: password_rules.cpp holds the policy it enforces.
# Linking one alone is an undefined reference. 28 targets. date_format.cpp is here because the
# account's Dates and times setting is read and written as display:: slugs; a
# target in this group must not list it a second time.
set(NTR_AUTH_SRC
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/random_token.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_hash.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/display_name_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp)

# The task store. tasks::task_db is one class split across task_db.cpp,
# task_db_collab.cpp (the Part B half) and task_db_checklists.cpp, and
# mentions.cpp and checklist_rules.cpp are what they call — so all or none.
# 27 targets. NOT the task screens: those are per-target, since a screen test
# links its own screen and no others.
set(NTR_TASK_DB_SRC
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_collab.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_db_checklists.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/checklist_rules.cpp
  # task_search.cpp is pure; every screen that links the store may search.
  ${CMAKE_SOURCE_DIR}/src/tasks/task_search.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/mentions.cpp)

# The task page: task_editor is one class split across three files (the
# header, the side panel, and the rest), and it builds the shared assignee
# picker and the archive popup's body on a modal_dialog — so all of them or
# none.
#
# NTR_TASK_EDITOR_SRC is the same without the popups (modal_dialog.cpp and
# the confirm_popup.cpp its "Revert changes…" and a comment's Delete ask in):
# the admin core already carries those two, and its /admin/media/tasks opens
# a task in the quick look (quick_look.cpp, the editor, its activity feed).
set(NTR_TASK_EDITOR_SRC
  ${CMAKE_SOURCE_DIR}/src/tasks/task_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_header.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_details_panel.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/archive_form.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/assignee_picker.cpp
  # The checklists under the description, and the "Sam · Dec 4" a tick shows.
  ${CMAKE_SOURCE_DIR}/src/tasks/checklist_panel.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/date_text.cpp
  # The description's and the archive reason's Markdown editor.
  ${CMAKE_SOURCE_DIR}/src/widgets/md_editor.cpp
  # Copy…'s form (the editor's popup and /tasks/<id>/copy), and its switches.
  ${CMAKE_SOURCE_DIR}/src/tasks/copy_task_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_switch.cpp)
set(NTR_TASK_PAGE_SRC
  ${NTR_TASK_EDITOR_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp)

# The tier-2 media store: the manifest, its scanner, and the database it
# writes into. 15 targets. manifest_writer.cpp is deliberately NOT here — it
# is the CMS write path and only the admin targets link it. image_source.cpp's
# draft overlay merges album states, so album_state.cpp and draft_payload.cpp
# come with it.
set(NTR_MEDIA_SRC
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/image_source.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_scanner.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_document.cpp)

# The mail module. This is the seven-line block that grew in eight targets at
# once: mail_service.cpp calls into every other file here, so a target that
# holds a mail::service& needs all eight or it does not link. 11 targets.
# reset_mail.cpp is NOT here — only three targets compose a reset message.
set(NTR_MAIL_SRC
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)

# The image guard: media::sniff and strip_metadata, and the SVG cleaner that
# strip_metadata dispatches an SVG to. upload_guard.cpp calls clean_svg, so the
# two travel together. image_shrink.cpp, which shrinks raster uploads, rides
# along. So every target that lists this group links two libraries:
# LibXml2::LibXml2, which svg_clean.cpp parses SVG with, and PkgConfig::VIPS,
# which image_shrink.cpp resizes with. 13 targets list it literally, and every
# ${NTR_ADMIN_CORE_SRC} target gets it through that group.
set(NTR_IMAGE_GUARD_SRC
  ${CMAKE_SOURCE_DIR}/src/media/upload_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/media/svg_clean.cpp
  ${CMAKE_SOURCE_DIR}/src/media/image_shrink.cpp)

# The QR encoder stack. qr::svg_for calls into matrix, which calls encoder,
# which calls galois — an undefined reference at link time without all four,
# not a missing image. 4 targets. The qr/* unit tests each link a prefix of
# this chain instead, and keep their literal lists.
set(NTR_QR_SRC
  ${CMAKE_SOURCE_DIR}/src/qr/svg.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/matrix.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/encoder.cpp
  ${CMAKE_SOURCE_DIR}/src/qr/galois.cpp)

# Everything /admin routes into, plus the stores an admin::render_context
# holds. This is one closed set, not a convenience bundle: admin_shell.cpp
# dispatches into the dashboard, the inbox, the media screen, the people
# screen, /admin/media/tasks, the four content editors, the history view and
# /attendance/terminals (with the attendance store it reads), so linking any
# one of them means linking all of them. The tail is what
# those screens call in turn — attachment_review.cpp reaches
# attachment_orphans.cpp, which asks attachment_resource.cpp what names the
# store can hold; media_editor.cpp reaches upload_guard.cpp,
# manifest_writer.cpp and media_store.cpp; dashboard_view.cpp reads the inbox count through
# contact_db.cpp; render_context holds a tasks::task_db&.
#
# Every target that links it does so through ${NTR_ADMIN_SCREEN_SRC} below:
# most with only their own test file beside it, and the five
# attendance-screen targets with the attendance sources they test.
set(NTR_ADMIN_CORE_SRC
  ${CMAKE_SOURCE_DIR}/src/admin/admin_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/dashboard_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/worklist_pages.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/needs_input.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_worklist.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_repoint.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_worklists.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_subject.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_review.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/key_chooser.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/image_picker.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/placement_form.cpp
  # The switches come with the task editor group, below.
  ${CMAKE_SOURCE_DIR}/src/admin/upload_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/inbox_view.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/reply_mailto.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_in_use.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_library.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/media_library_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_order.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_cards.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/attachment_review.cpp
  # The attachments page opens a live task in the quick look.
  ${CMAKE_SOURCE_DIR}/src/tasks/quick_look.cpp
  ${NTR_TASK_EDITOR_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/photo_tray_view.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_listing.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_editor_frame.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/review_flow.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/page_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/section_list.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_publish.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_publish_steps.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_draft_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_checks.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_item_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/placed_image_field.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/robot_album.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/sponsor_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/event_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/history_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/terminals_view.cpp
  # /admin/documents: the team documents' headings and rows, and the store
  # that deletes a row with its file.
  ${CMAKE_SOURCE_DIR}/src/admin/documents_admin.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/document_highlight_form.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/highlight.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_db.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_store.cpp
  # /admin/accounts: the table and its Manage and Create bodies, the record
  # link (attendance::record_path) and the claim link's QR.
  ${CMAKE_SOURCE_DIR}/src/admin/accounts_view.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/accounts_diff.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/account_manage.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_routes.cpp
  ${NTR_QR_SRC}
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_orphans.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${NTR_MEDIA_SRC}
  ${NTR_AUTH_SRC}
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)

# The admin core as the screen-level targets actually link it: plus the
# mail module (render_context holds a mail::service&) and contact_guard.cpp
# (the inbox's rate limiter). Sixteen targets link exactly this and their own
# test file (test_accounts_view, test_admin_routes, test_attachment_review,
# test_dashboard_view, test_disclosure, test_entity_editors, test_history_view,
# test_image_picker, test_inbox_view, test_key_chooser, test_media_editor,
# test_media_store, test_media_worklist, test_page_editor, test_people_editor,
# test_terminals_view); six more add sources of their own.
# test_photo_tray_view also links it.
# test_revision_db links ${NTR_ADMIN_CORE_SRC} without these; it stands up no
# render_context.
#
# The public renderers come with it: /admin/pages/<slug>/preview
# (draft_preview.cpp) draws a page through content_page and every section
# renderer the live site uses, so admin_shell.cpp's dispatcher reaches all of
# them, and the members gate behind them reaches the mail module. That is why
# test_revision_db links this group too now, and why every target holding it
# links cmark (the loop at the bottom of this file).
set(NTR_PUBLIC_RENDER_SRC
  ${CMAKE_SOURCE_DIR}/src/admin/draft_preview.cpp
  # /admin/<item>/changes (draft_changes_view.cpp): the changes model over
  # live_payload, and the word and Markdown diffs under it.
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes_view.cpp
  # Its "Comment on this change" links and the review task's quotes.
  ${CMAKE_SOURCE_DIR}/src/admin/review_comment.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/live_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes_fields.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes_albums.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/md_runs.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/word_diff.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/content_page.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/robot_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/section_renderers.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/gallery.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/alumni_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/contact_form_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/members_section.cpp
  # The members gate's Sign in with Google.
  ${CMAKE_SOURCE_DIR}/src/auth/google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/change_password_form.cpp
  # The Signing in card's Google and password rows.
  ${CMAKE_SOURCE_DIR}/src/widgets/sign_in_methods.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sign_in_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/name_form.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/password_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/sponsors_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/staff_section.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  # build_reset_form() composes its message through
  # mail::compose_password_reset.
  ${CMAKE_SOURCE_DIR}/src/mail/reset_mail.cpp)
set(NTR_ADMIN_SCREEN_SRC
  ${NTR_ADMIN_CORE_SRC}
  ${NTR_MAIL_SRC}
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${NTR_PUBLIC_RENDER_SRC})
# ---------------------------------------------------------------------------

# test_paths — header-only, no extra libs
add_executable(test_paths test_paths.cpp)
target_include_directories(test_paths PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_paths PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_paths)

# test_google_returns — what became of a Google press, shared between the
# pressing session and the resources the browser comes back through: the
# nonce, taking a sign-in once, a cancel's way back, the lifetime.
add_executable(test_google_returns test_google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/random_token.cpp)
target_include_directories(test_google_returns PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_google_returns PRIVATE Catch2::Catch2WithMain Wt::Wt OpenSSL::Crypto)
catch_discover_tests(test_google_returns)

# test_google_flow — the two resources a browser comes back from Google
# through (the callback and the finish step), through the answers they build:
# a code sent on, a cancel only for its own press and browser, two tabs kept
# apart, the finish step's nonce, its second look at the account, its cookies,
# its encoded address and its one-shot notice.
add_executable(test_google_flow test_google_flow.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_google_flow PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_google_flow PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_google_flow)

# test_google_sign_in — the Google service's startup guard, its test-only
# endpoints (only ever on this machine), and the redirect flow, never Wt's popup
add_executable(test_google_sign_in test_google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_google_sign_in PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_google_sign_in PRIVATE NTR_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_google_sign_in PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_google_sign_in)

# test_text — the shared string utilities in src/text.hpp. Header-only, so
# this target compiles nothing but the test itself. Worth its own target
# rather than folding these checks into test_paths: paths.hpp now forwards
# slugify here, and the point of the split is that text.hpp knows nothing
# about URL paths.
add_executable(test_temp_path test_temp_path.cpp)
target_link_libraries(test_temp_path PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_temp_path)

# test_reply_mailto — contact::reply_mailto (src/contact/reply_mailto.cpp), no Wt.
add_executable(test_reply_mailto test_reply_mailto.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/reply_mailto.cpp)
target_include_directories(test_reply_mailto PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_reply_mailto PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_reply_mailto)

add_executable(test_text test_text.cpp)
target_include_directories(test_text PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_text PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_text)

# test_notice_carrier — admin::notice_carrier (src/admin/notice_carrier.hpp),
# what an admin page without JavaScript leaves for its list. Header-only.
add_executable(test_notice_carrier test_notice_carrier.cpp)
target_include_directories(test_notice_carrier PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_notice_carrier PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_notice_carrier)

# test_initials — ui::initials_of (src/widgets/initials.hpp), the letters in a
# person's badge on the board and on My account. Header-only and Wt-free.
add_executable(test_initials test_initials.cpp)
target_include_directories(test_initials PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_initials PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_initials)

# test_live_tick — how often a signed-in tab ticks (ui::live_period_ms, the
# test-only ceiling) and what a tick does (ui::live_tick_step_for), pure:
# northtown_app itself is compiled by no test target.
# ui::route_verdict_for and ui::member_area_shape_of read attendance's own
# gates (attendance_routes.cpp).
add_executable(test_live_tick test_live_tick.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/live_access.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_routes.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp)
target_include_directories(test_live_tick PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_live_tick PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_live_tick)

# test_theme — the theme choice and the return-path guard in src/theme.hpp;
# header-only, no Wt
add_executable(test_theme test_theme.cpp)
target_include_directories(test_theme PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_theme PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_theme)

# test_links — the external-link rule in src/links.hpp; header-only, no Wt
add_executable(test_links test_links.cpp)
target_include_directories(test_links PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_links PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_links)

# test_site_url — NORTHTOWN_SITE_URL's shape check; header-only, no extra libs
add_executable(test_site_url test_site_url.cpp)
target_include_directories(test_site_url PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_site_url PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_site_url)

# test_migrator — schema migration engine
add_executable(test_migrator test_migrator.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_migrator PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_migrator PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_migrator)

# test_upgrade_backup — the backup db::migrator::run takes before it
# upgrades a populated database.
add_executable(test_upgrade_backup test_upgrade_backup.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_upgrade_backup PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_upgrade_backup PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_upgrade_backup)

# test_immediate_transaction — rollback() on db::immediate_transaction and
# db::read_then_write. Header-only under test, no extra sources.
add_executable(test_immediate_transaction test_immediate_transaction.cpp)
target_include_directories(test_immediate_transaction PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_immediate_transaction PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_immediate_transaction)

# test_shared_connection — db::shared_domain, one connection per database,
# domain and thread. Header-only under test.
add_executable(test_shared_connection test_shared_connection.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_shared_connection PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_shared_connection PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_shared_connection)

# test_shared_connection_sessions — the ten stores northtown_app makes per
# session, a thousand times over, open no more connections than one set.
add_executable(test_shared_connection_sessions test_shared_connection_sessions.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_shared_connection_sessions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_shared_connection_sessions PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_shared_connection_sessions)

# test_content_db — tier 1 entities and queries
add_executable(test_content_db test_content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_content_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_db)

# test_content_entities — robots, sponsors, events
add_executable(test_content_entities test_content_entities.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_content_entities PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_content_entities PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_content_entities)

# test_media_scanner — tier 2 store, manifest scanning, unresolved-key detection
add_executable(test_media_scanner test_media_scanner.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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

# test_site_shell — the header's member area: a <nav aria-label="Member">
# landmark after #site-nav and outside it, inside the <header>, hidden while
# empty so a signed-out visitor hears no empty landmark, and opaque to
# site_shell itself (northtown_app::populate_member_area fills it).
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
  ${CMAKE_SOURCE_DIR}/src/widgets/site_shell.cpp
  # The toast area is built with every page.
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  # The leave question is built by ui::add_scripted_question.
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/theme_switch.cpp)
target_include_directories(test_site_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_site_shell PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo)
catch_discover_tests(test_site_shell)

# test_theme_switch — the footer's Dark · Auto · Light switch: three plain
# links to /theme/<choice>?return=<percent-encoded path>, the current one
# aria-current="true", hrefs updated in place on navigation without touching
# the marker theme.js owns, and the site footer holding it.
add_executable(test_theme_switch test_theme_switch.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/theme_switch.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/site_shell.cpp
  # The toast area is built with every page.
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  # The leave question is built by ui::add_scripted_question.
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp)
target_include_directories(test_theme_switch PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_theme_switch PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo)
catch_discover_tests(test_theme_switch)

# test_modal_dialog — ui::modal_dialog: the <dialog> it renders and the one
# open/closed state it keeps with dialog.js. Header-only helpers plus its own
# translation unit.
add_executable(test_modal_dialog test_modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp)
target_include_directories(test_modal_dialog PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_modal_dialog PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_modal_dialog)

# test_form_checkbox — ui::form_checkbox: without JavaScript a box left out of
# a form post is unticked, which Wt's own WCheckBox ignores. Header-only.
add_executable(test_form_checkbox test_form_checkbox.cpp)
target_include_directories(test_form_checkbox PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_form_checkbox PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_form_checkbox)

# test_form_switch — ui::form_switch: a form_checkbox announced as a switch.
add_executable(test_form_switch test_form_switch.cpp ${CMAKE_SOURCE_DIR}/src/widgets/form_switch.cpp)
target_include_directories(test_form_switch PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_form_switch PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_form_switch)

# test_page_link — ui::in_session / in_place mark page links, and
# is_in_session_path refuses anything but one of the site's own paths.
# Header-only.
add_executable(test_page_link test_page_link.cpp)
target_include_directories(test_page_link PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_page_link PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_page_link)

# test_icons — the icon catalogue survives Wt's XHTML filter, and the three
# helpers build named, tooltipped, title-free controls. icons.hpp is
# header-only, so this links nothing of the project's own.
add_executable(test_icons test_icons.cpp)
target_include_directories(test_icons PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_icons PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_icons)

# test_external_links — Markdown and WAnchor links to other sites get
# target/rel and the external-link icon, and survive Wt's XHTML filter.
add_executable(test_external_links test_external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp)
target_include_directories(test_external_links PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_external_links PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test PkgConfig::CMARK)
catch_discover_tests(test_external_links)

# contrast_css — verifies the compiled stylesheet's declared pairs meet WCAG AA.
# Independent of the SCSS-time check: ensure-contrast() returns a best-effort
# color when even black or white cannot reach the target, and this catches that.
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
  add_test(
    NAME    contrast_css
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_contrast.mjs
  )
  # Components take colours only as roles (v.role), never raw — see the test.
  add_test(
    NAME    scss_no_raw_colour
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_no_raw_colour.mjs
  )
  # Every button goes through ui::add_button and lives in _buttons.scss.
  add_test(
    NAME    button_system
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_button_system.mjs
  )
  # In a ui::add_form_actions row the act is last: no primary before a secondary.
  add_test(
    NAME    form_actions
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_form_actions.mjs
  )
  # Every switch goes through ui::form_switch; a checkbox only where kept.
  add_test(
    NAME    switch_system
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_switch_system.mjs
  )
  # dialog.js and form_dirty.js share one rule for what a field holds and
  # when it differs from its baseline (resources/js/field_value.js).
  add_test(
    NAME    js_field_value
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_field_value.mjs
  )
  # working_copy.js's store as the person goes: a change during a store's
  # round trip is sent once it lands (resources/js/working_copy.js).
  add_test(
    NAME    js_working_copy
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_working_copy.mjs
  )
  # confirm.js's must-type match and double-click rule, without a browser.
  add_test(
    NAME    js_confirm_rules
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_confirm_rules.mjs
  )
  # md_editor.js's text transforms (the toolbar's presses and the link
  # popup's address check), without a browser.
  add_test(
    NAME    js_md_editor
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_md_editor.mjs
  )
  # mention_suggest.js's @ word, its matches and the insertion, without a
  # browser.
  add_test(
    NAME    js_mention_suggest
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_mention_suggest.mjs
  )
  # upload_shrink.js's choice of what to shrink and to what size, and what it
  # sends for each kind of file, without a browser.
  add_test(
    NAME    js_upload_shrink
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_upload_shrink.mjs
  )

  # document_form.js's Title from a file name, without a browser.
  add_test(
    NAME    js_document_form
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_document_form.mjs
  )

  # drag_gesture.js, the gesture album_drag.js, people_drag.js and
  # section_drag.js share: its thresholds, scroll step, final place and the
  # wait for a cancelled lift's release, and its listeners over a fake page
  # (the click a lift swallows, nothing held once a gesture is over), without
  # a browser.
  add_test(
    NAME    js_drag_gesture
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_drag_gesture.mjs
  )

  # album_drag.js's drop slot, the index a dropped photo takes and where its
  # bar is drawn, without a browser.
  add_test(
    NAME    js_album_drag
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_album_drag.mjs
  )

  # people_drag.js's final place for a dropped card, without a browser.
  add_test(
    NAME    js_people_drag
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_people_drag.mjs
  )
  # section_drag.js's slot, bar and summary words, without a browser.
  add_test(
    NAME    js_section_drag
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_section_drag.mjs
  )

  # tooltip.js's place for a help button's bubble up and down the viewport,
  # pure.
  add_test(
    NAME    js_tooltip_place
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_tooltip_place.mjs
  )

  # The fragment a "Used in" link lands on: which element it names, pure.
  add_test(
    NAME    js_scroll_to_use
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_scroll_to_use.mjs
  )

  # toast.js's limit and timers: at most three, the older ones shorter, the
  # same words restarting a toast, pure.
  add_test(
    NAME    js_toast
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_toast.mjs
  )

  # A gallery strip's Previous and Next: where the track scrolls to, pure.
  add_test(
    NAME    js_gallery_strip
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_gallery_strip.mjs
  )

  # live_updates.js's tick: when it is sent, skipped and retried, one tick
  # for a tab shown again after an hour, over fake timers and a fake page.
  add_test(
    NAME    js_live_updates
    COMMAND ${NODE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/js/test_live_updates.mjs
  )
else()
  message(STATUS "Node.js not found — skipping the CSS contrast gate")
endif()

# clang_format_check — every C++ file under src/ and tests/ is formatted
# (scripts/format.sh --check). Skipped (exit 77), not failed, when clang-format
# is missing or is not the major version the tree is formatted with, because
# another major formats differently.
find_program(BASH_EXECUTABLE bash)
if(BASH_EXECUTABLE)
  add_test(
    NAME    clang_format_check
    COMMAND ${BASH_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/format.sh --check
  )
  set_tests_properties(clang_format_check PROPERTIES SKIP_RETURN_CODE 77)
endif()

# test_asset_image — asset key resolution and placeholder behavior
add_executable(test_asset_image test_asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_asset_image PRIVATE ${CMAKE_SOURCE_DIR}/src)
# Wt::Test supplies WTestEnvironment, without which a widget cannot be
# constructed outside a running application and the process segfaults.
target_link_libraries(test_asset_image PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_asset_image)

# test_gallery — a gallery's display, its count, each photo's frame, the
# strip's region, Previous and Next, and the srcset (widgets/gallery.hpp).
add_executable(test_gallery test_gallery.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/gallery.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_gallery PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_gallery PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_gallery)

# test_media_resource — path traversal containment
add_executable(test_media_resource test_media_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp)
target_include_directories(test_media_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_resource PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_media_resource)

# test_seed_loader — JSON fixtures into the content database
add_executable(test_seed_loader test_seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/seed_loader.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_seed_loader PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_seed_loader PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_seed_loader)

# test_schedule_section — heading levels in the two event views
add_executable(test_schedule_section test_schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/schedule_section.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_schedule_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_schedule_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_schedule_section)

# test_media_db — identity keys that protect the per-person opt-out
add_executable(test_media_db test_media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_media_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_media_db)

# test_alumni_section — tier 2 alumni roster, published-only filtering
add_executable(test_alumni_section test_alumni_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/alumni_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_alumni_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_alumni_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_alumni_section)

# test_button — the one helper that writes a button's kind classes
add_executable(test_button test_button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp)
target_include_directories(test_button PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_button PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_button)

add_executable(test_section_heading test_section_heading.cpp)
target_include_directories(test_section_heading PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_section_heading PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_section_heading)

# test_staff_section — tier 2 staff roster, published-only filtering, mailto
# links, and the coach's photo (asset_image.cpp, as test_alumni_section has it)
add_executable(test_staff_section test_staff_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/staff_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_staff_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_staff_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_staff_section)

# test_sponsors_section — tier grouping/order, logo/link rendering, empty tiers
add_executable(test_sponsors_section test_sponsors_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/sponsors_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/image_source.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_sponsors_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sponsors_section PRIVATE PkgConfig::CMARK Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_sponsors_section)

# test_robot_routing — legacy slug redirects
add_executable(test_robot_routing test_robot_routing.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/robot_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/gallery.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/image_source.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_robot_routing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_robot_routing PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK)
catch_discover_tests(test_robot_routing)

# test_robot_page — the robot page draws its hero and gallery through an
# image_source, so a draft's preview is the public page's own code.
add_executable(test_robot_page test_robot_page.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/robot_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/gallery.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/image_source.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_robot_page PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_robot_page PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK)
catch_discover_tests(test_robot_page)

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
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_contact_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_contact_db)

# test_attendance_db — numbers, their history, the roster log, and the user_db
# hooks that purge and unassign. Links auth because the hooks only mean
# anything run from inside a real remove_user / change_role.
add_executable(test_attendance_db test_attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_attendance_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attendance_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_attendance_db)

# test_schedule_db — lettering schedules: the attendance domain's v2 migration,
# names and thresholds, meetings refused on overlap or past the limit, a pattern
# planned again under the write lock, and assignments only ever of students.
add_executable(test_schedule_db test_schedule_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_schedule_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_schedule_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_schedule_db)

# test_terminal_resource — the door terminal's endpoint through answer_terminal:
# keys, statuses, refusals, idempotent resends, the batch limit, the roster page,
# and a reassigned number crediting the earlier holder.
add_executable(test_terminal_resource test_terminal_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/terminal_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_terminal_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_terminal_resource PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_terminal_resource)

# test_team_clock — the team's zone (no UTC fallback), local days and their
# bounds across a DST change, and the season.
add_executable(test_team_clock test_team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp)
target_include_directories(test_team_clock PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_team_clock PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_team_clock)

# test_visits — deriving a day from entries: pairing, open versus forgotten,
# double presses, voids, corrections, and real elapsed time across DST.
add_executable(test_visits test_visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp)
target_include_directories(test_visits PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_visits PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_visits)

# test_lettering — a meeting's credit from the day's visits, the figures, the
# standing and its boundaries, and the at-risk order.
add_executable(test_lettering test_lettering.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp)
target_include_directories(test_lettering PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_lettering PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_lettering)

# test_schedule_rules — a schedule's name and threshold, a meeting's times and
# overlap, and the pattern planner with its refusals and sentences.
add_executable(test_schedule_rules test_schedule_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp)
target_include_directories(test_schedule_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_schedule_rules PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_schedule_rules)

# test_form_field — add_password_field: the WPasswordEdit and its Show/Hide
# toggle. form_field.cpp alone, because the helper depends on nothing else.
add_executable(test_form_field test_form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp)
target_include_directories(test_form_field PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_form_field PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_form_field)

# test_status_region — report()/announce() clear each other, and a repeated
# announcement is still a DOM change. Header-only over form_field.cpp.
add_executable(test_status_region test_status_region.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp)
target_include_directories(test_status_region PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_status_region PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_status_region)

# test_toast — the toast area: its live region (the repeat mark), at most
# three toasts, the X without JavaScript, and a navigation taking them.
add_executable(test_toast test_toast.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp)
target_include_directories(test_toast PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_toast PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_toast)

# test_contact_form_section — widget-level accessibility properties
add_executable(test_contact_form_section test_contact_form_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/contact_form_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_contact_form_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_form_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_contact_form_section)

# test_auth_role — the authority model: role/capability mapping, no I/O
add_executable(test_auth_role test_auth_role.cpp)
target_include_directories(test_auth_role PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_role PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_auth_role)

# test_actor — who is acting: the system, or a user by id; never a bare 0.
add_executable(test_actor test_actor.cpp)
target_include_directories(test_actor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_actor PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_actor)

# test_display_name_rules — what a display name is (normalizing, the
# refusals, the key), no database involved
add_executable(test_display_name_rules test_display_name_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/display_name_rules.cpp)
target_include_directories(test_display_name_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_display_name_rules PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_display_name_rules)

# test_password_rules — NIST SP 800-63B policy, no database involved
add_executable(test_password_rules test_password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp)
target_include_directories(test_password_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_rules PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_password_rules)

# test_password_hash — every stored password hash gets its own random salt.
add_executable(test_password_hash test_password_hash.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_hash.cpp)
target_include_directories(test_password_hash PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_hash PRIVATE Catch2::Catch2WithMain Wt::Wt OpenSSL::Crypto)
catch_discover_tests(test_password_hash)

# test_user_db — accounts, credentials, tokens, and the guards on removal.
# OpenSSL::Crypto supplies RAND_bytes and EVP_sha256 for token handling.
# Threads::Threads is needed for the concurrent-demotion regression test,
# which races two real connections against each other with std::thread.
# contact_db.cpp is for the removal-hook test: the contact read-mark purge is
# the second hook production installs.
add_executable(test_user_db test_user_db.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_user_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_user_db)

# test_user_db_google — each account's Google link and the rules for adding
# and removing a way to sign in (spec 2026-12-08-google-sign-in): the proof
# each change needs, "never no way in", the sessions a removal ends, claims
# with Google, and the notice written into the outbox in the change's own
# transaction (hence mail_queue.cpp and the composer).
add_executable(test_user_db_google test_user_db_google.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sign_in_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_user_db_google PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_db_google PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_user_db_google)

# test_members_section — which controls render for which session. A rendering
# bug in this widget is an authorization bug, so it is pinned at unit level
# rather than left to the e2e suite.
add_executable(test_members_section test_members_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_switch.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/members_section.cpp
  # Sign in with Google, above the form.
  ${CMAKE_SOURCE_DIR}/src/auth/google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  # The Signing in card's Change password popup and its form, and the notice
  # the form queues.
  ${CMAKE_SOURCE_DIR}/src/widgets/change_password_form.cpp
  # Its Google and password rows, their popup and their notices.
  ${CMAKE_SOURCE_DIR}/src/widgets/sign_in_methods.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sign_in_changed_mail.cpp
  # Its Change name popup, and /account/name.
  ${CMAKE_SOURCE_DIR}/src/widgets/name_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/change_name_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  # Remove my email asks in a ui::confirm_popup.
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/password_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_routes.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${NTR_QR_SRC}
  # Task 12: members_section.cpp calls into tasks::task_db for the per-account
  # notification and digest preference toggles — an undefined reference at
  # link time without the task store, not a missing screen.
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp
  ${NTR_MAIL_SRC}
  # Part C: build_reset_form() composes its message through
  # mail::compose_password_reset — an undefined reference at link time
  # without this, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/mail/reset_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp)
target_include_directories(test_members_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_members_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_members_section)

# test_account_manage — /admin/accounts' Manage and Create bodies: every rule
# the account list enforced, moved with it. No render_context, so none of the
# admin screens: the auth and attendance stores, the QR encoder, the
# confirmation popup, and the date formatter (in ${NTR_AUTH_SRC}) for "link created <date>".
add_executable(test_account_manage test_account_manage.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/account_manage.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  # New claim link… and Delete account… ask in a ui::confirm_popup.
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  # The record link is attendance::record_path.
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_routes.cpp
  # The number field writes through attendance_db.
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_db.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/visits.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  # The display name's form (stacked over Manage, or in place) and the name
  # history's dates.
  ${CMAKE_SOURCE_DIR}/src/widgets/name_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/date_text.cpp
  # The grant rows' switches.
  ${CMAKE_SOURCE_DIR}/src/widgets/form_switch.cpp
  ${NTR_QR_SRC}
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_account_manage PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_account_manage PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_account_manage)

# test_accounts_view — /admin/accounts itself: the table, search, role chips,
# the popup, and the pages that stand in for it without JavaScript. A real
# render_context, so the admin screen list.
add_executable(test_accounts_view test_accounts_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_accounts_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_accounts_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_accounts_view)

# test_claim_page — the page's three states, each of which must carry exactly
# one <h1>. The e2e axe sweep can only reach a live token, so the states that
# only appear after a rebuild are pinned here.
add_executable(test_claim_page test_claim_page.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/claim_page.cpp
  # "or set up with Google".
  ${CMAKE_SOURCE_DIR}/src/auth/google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/name_form.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_claim_page PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_claim_page PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_claim_page)

# test_session_cookie — the cookie attributes, which are easy to get wrong and
# invisible from outside. Whether it is actually set is an e2e question.
add_executable(test_session_cookie test_session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/random_token.cpp)
target_include_directories(test_session_cookie PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_session_cookie PRIVATE Catch2::Catch2WithMain Wt::Wt OpenSSL::Crypto)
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
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_revision_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_revision_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_revision_db)

# test_history_view — the /admin/history screen and the wiring between its
# Revert button and revert_to. The logic that button reaches is pinned in
# test_revision_db.cpp; this file exists so the button is pinned to it. A
# render-only test here would leave the connection deletable with ctest green.
add_executable(test_history_view test_history_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_history_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_history_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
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
  # The public renderers its preview tests draw come with the group
  # (NTR_PUBLIC_RENDER_SRC): a page is rendered through the same dispatcher
  # the live site uses, not a stub, so the h1/banner ordering check is real.
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_admin_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_admin_shell PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto PkgConfig::CMARK LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_admin_shell)

# test_page_editor — which fields render for which section type, and that
# person-typed text survives WText's format-before-text ordering.
add_executable(test_page_editor test_page_editor.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_page_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_page_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_page_editor)

# test_album_editor — the album grid, the photo popup and its moves.
add_executable(test_album_editor test_album_editor.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_album_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_album_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_album_editor)

# test_draft_publish — Publish's three steps for a page draft (media,
# content, albums), the undo of each, Unpublish, and the confirmation's
# preview.
add_executable(test_draft_publish test_draft_publish.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_draft_publish PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_publish PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_draft_publish)

# test_draft_publish_steps — the publish sequence every kind shares
# (run_publish), its media step and its undo, driven by a kind that is not a
# page.
add_executable(test_draft_publish_steps test_draft_publish_steps.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_draft_publish_steps PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_publish_steps PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_draft_publish_steps)

# test_tray_listing — a tray photo moved into the image list on publish, and
# back out again when the publish's content step fails.
add_executable(test_tray_listing test_tray_listing.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_tray_listing PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tray_listing PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_tray_listing)

# test_entity_editors — the robot, sponsor and event editors. Three screens
# rather than one engine, so the shape each guard protects is different: a
# robot's slug can 500 two pages at once, a sponsor's tier can remove it from
# the site with no error anywhere, and an event's empty end time must survive a
# round trip through a form as an empty end time.
#
# ${NTR_ADMIN_SCREEN_SRC} already carries all four content editors:
# admin_shell.cpp routes into all of them, so linking one without the others
# is an undefined reference rather than a missing screen.
add_executable(test_entity_editors test_entity_editors.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_entity_editors PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_entity_editors PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_entity_editors)

# test_inbox_view — the contact inbox, including its plain-text rendering rule.
add_executable(test_inbox_view test_inbox_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_inbox_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_inbox_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_inbox_view)

# test_image_picker — the two-tab image picker (admin/image_picker.hpp), the
# Choose image… button beside an editor's image-key field, and the dashboard's
# Add image on a missing key. Links the admin screen set because it drives the
# robot and page editors and the dashboard themselves.
add_executable(test_image_picker test_image_picker.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_image_picker PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_image_picker PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_image_picker)

# test_media_editor — the assets and media items screen. Threads::Threads is
# needed for the concurrent-save race test, which races a background
# file-rewriter against manifest_writer::save()'s own reload-then-write
# window — the only way to make that refusal fire deterministically from
# outside.
find_package(Threads REQUIRED)
# test_upload_form — the upload help text's stated limit, and the progress
# shown while a file is sent.
add_executable(test_upload_form test_upload_form.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_upload_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_upload_form PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_upload_form)

add_executable(test_media_editor test_media_editor.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_media_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_media_editor)

# test_media_library_view — /admin/media as a library: the grid, its search,
# chips and paging, the image popup with Delete and Replace file, and the two
# pages without JavaScript.
add_executable(test_media_library_view test_media_library_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_media_library_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_library_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_media_library_view)

# test_media_store — media/pending/, where an upload waits until its entry
# exists, and the routine that finishes an interrupted one. Links the admin
# screen set because the ordering case drives accept_upload itself.
add_executable(test_media_store test_media_store.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_media_store PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_store PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_media_store)

# test_media_worklist — the dashboard's three image worklists as pure
# computations: what counts as an image reference (never a gallery section's
# album name), missing keys, unlisted files under img/ and pending/, and unused
# images — and repoint_references, the one write among them, which takes a
# render_context and records revisions with the editors' own summaries
# (describe_*_change), so it links the admin screen set.
add_executable(test_media_worklist test_media_worklist.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_media_worklist PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_worklist PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_media_worklist)

# test_media_library — the library's chips, search, sort, paths and tile
# line, over a fixture manifest (admin/media_library.hpp, pure). Links the
# admin screen set for find_unused_images, which the Not used chip must agree
# with.
add_executable(test_media_library test_media_library.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_media_library PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_media_library PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_media_library)

# test_people_editor — the staff and alumni screen, and the takedown.
# Threads::Threads is unused here; it is on the link line only for parity with
# the sibling admin targets, and this is now the only thing about this target
# that is a copy of anything.
add_executable(test_people_editor test_people_editor.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_people_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_people_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_people_editor)

# test_attachment_review — /admin/media/tasks: the board-wide list of every
# attached file, and the takedown that unlinks one.
add_executable(test_attachment_review test_attachment_review.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_attachment_review PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_review PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_attachment_review)

# test_admin_routes — the admin tab bar's order and labels, which tab each
# screen marks current (/attendance/terminals and /admin/accounts/* included),
# the tabs a coach is not offered, and the worklist pages' routes.
add_executable(test_admin_routes test_admin_routes.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_admin_routes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_admin_routes PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_admin_routes)

# test_dashboard_view — the /admin overview's tiles (Unhandled messages, Needs
# input, Refused terminal entries in the last 7 days), Recent changes and
# Export, and the Needs input and Image list problems pages. The image lists'
# pages and their review popups are test_admin_shell's.
add_executable(test_dashboard_view test_dashboard_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_dashboard_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dashboard_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_dashboard_view)

# test_needs_input — where each NEEDS-INPUT marker is, and that the places add
# up to the markers an export holds.
add_executable(test_needs_input test_needs_input.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_subject.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/needs_input.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/content_export.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_needs_input PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_needs_input PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_needs_input)

# test_terminals_view — /attendance/terminals: register (the key shown once),
# revoke behind a confirmation, refusals listed, and every press refused once
# the viewer is no longer an admin.
add_executable(test_terminals_view test_terminals_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_terminals_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_terminals_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_terminals_view)

# test_attendance_view — /attendance and /attendance/by-day (the coach table,
# its sort links and range, Team by day), and the routing rules every
# /attendance path goes through (attendance_routes.cpp). The admin screen set
# is linked for render_context's stores, which the fixture builds.
add_executable(test_attendance_view test_attendance_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/day_chart.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_attendance_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attendance_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_attendance_view)

# test_student_record_view — /attendance/student/<id>: days, totals, set-aside
# entries, and corrections refused at the press for anyone not holding
# edit_attendance at that moment (Review Focus 4).
add_executable(test_student_record_view test_student_record_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering_card.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/student_record_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/correct_day.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/year_calendar.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_student_record_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_student_record_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_student_record_view)

# test_schedules_view — the lettering schedules screens: the list, New
# schedule (popup and page), a schedule's page (Edit, Delete schedule, At
# risk), the press re-checks, and the no-zone sentence.
add_executable(test_schedules_view test_schedules_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering_card.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedules_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedules_screen.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/schedule_page.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/student_record_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/correct_day.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/year_calendar.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/day_chart.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_schedules_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_schedules_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_schedules_view)

# test_correct_day — correcting one day: the preview sentence, the record's
# popup ("Correct this day", "Add a missing day"), and the day page a browser
# without JavaScript corrects on; refusals said inside the popup, nothing
# refused written.
add_executable(test_correct_day test_correct_day.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering_card.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/correct_day.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/student_record_view.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/year_calendar.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_correct_day PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_correct_day PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_correct_day)

# test_day_chart — the chart Team by day leads with: which days get a bar,
# the axis, each bar's label and shade, its description, and its markup.
add_executable(test_day_chart test_day_chart.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/day_chart.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_day_chart PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_day_chart PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_day_chart)

# test_lettering_card — the lettering card: its chart model (a bar per
# meeting, the running line, the description), the coach's card and the
# student's, and a window with no meetings.
add_executable(test_lettering_card test_lettering_card.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/lettering_card.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_lettering_card PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_lettering_card PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_lettering_card)

# test_disclosure — ui::add_disclosure: its details/summary markup, and the
# class it writes into that markup refused unless it is a plain class name.
add_executable(test_disclosure test_disclosure.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_disclosure PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_disclosure PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_disclosure)

# test_dirty_form — ui::track_dirty / follow_dirty / mark_saved: the attributes
# form_dirty.js reads, and a form id refused unless it is a plain id.
add_executable(test_dirty_form test_dirty_form.cpp)
target_include_directories(test_dirty_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dirty_form PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test Threads::Threads)
catch_discover_tests(test_dirty_form)

# test_year_calendar — the calendar a student's record leads with: each
# square's state and label, one calendar per school year, and its markup.
add_executable(test_year_calendar test_year_calendar.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/year_calendar.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/attendance_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_year_calendar PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_year_calendar PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_year_calendar)

# test_place — a place an image is shown, and its words. Header-only, no Wt.
add_executable(test_place test_place.cpp)
target_include_directories(test_place PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_place PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_place)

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
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_manifest_writer PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_manifest_writer PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_manifest_writer)

# test_tray_db — the photo tray's table.
add_executable(test_tray_db test_tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_tray_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tray_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_tray_db)

# test_tray_store — next_tray_key, accept_tray_upload and delete_tray_photo.
add_executable(test_tray_store test_tray_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/tray_db.cpp
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_tray_store PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tray_store PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_tray_store)

# test_document_db — the documents domain's rows and the visibility rule.
add_executable(test_document_db test_document_db.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_document_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_document_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_document_db)

# test_document_highlight — a highlight's end, and what a viewer is listed,
# counted and not yet shown (pure).
add_executable(test_document_highlight test_document_highlight.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/highlight.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp)
target_include_directories(test_document_highlight PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_document_highlight PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_document_highlight)

# test_document_store — accept_document, and a document's row and file together.
add_executable(test_document_store test_document_store.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_db.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_document_store PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_document_store PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_document_store)

# test_document_resource — /document/<id>: the id path, the visibility rule read
# fresh on every request, the file, and the download's headers and name. The
# auth chain is there for the reason test_attachment_resource's stanza gives
# (handleRequest opens a read-only user_db per request).
add_executable(test_document_resource test_document_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_db.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/document_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_document_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_document_resource PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_document_resource)

# test_documents_view — /documents: the documents a member's role may open,
# under the headings that have any, the empty sentence, and a coach's
# "Visible to" line. Stands up a render_context, so the admin screen group.
add_executable(test_documents_view test_documents_view.cpp
  ${CMAKE_SOURCE_DIR}/src/documents/documents_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_documents_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_documents_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_documents_view)

# test_documents_admin — /admin/documents: headings and documents in order,
# moved, renamed and deleted, each press re-checked, and the no-JavaScript
# pages. The admin screen group carries the documents sources.
add_executable(test_documents_admin test_documents_admin.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_documents_admin PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_documents_admin PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_documents_admin)

# test_document_highlight_form — highlighting a document on the Documents tab:
# the popup and its page, the refusals on their fields, Stop highlighting.
add_executable(test_document_highlight_form test_document_highlight_form.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_document_highlight_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_document_highlight_form PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_document_highlight_form)

# test_small_copy — the smaller copy's name and size, pure.
add_executable(test_small_copy test_small_copy.cpp)
target_include_directories(test_small_copy PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_small_copy PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_small_copy)

# test_image_shrink — media::shrink_image against libvips-made fixtures.
add_executable(test_image_shrink test_image_shrink.cpp
  ${NTR_IMAGE_GUARD_SRC})
target_include_directories(test_image_shrink PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_image_shrink PRIVATE Catch2::Catch2WithMain Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_image_shrink)

# test_upload_guard — sniffing, the size cap, and metadata stripping. This
# parses untrusted binary; per the spec it is the most important test group in
# the sub-project. Threads::Threads is needed for the concurrent-CRC-table
# regression test — Wt serves sessions from a thread pool, so several coaches
# calling strip_png at once is the ordinary case this guards against, not an
# edge case.
add_executable(test_upload_guard test_upload_guard.cpp
  ${NTR_IMAGE_GUARD_SRC})
target_include_directories(test_upload_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_upload_guard PRIVATE Catch2::Catch2WithMain Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
# Real-encoder WebP files (tests/fixtures/webp/make_fixtures.py), read from the
# source tree so the committed bytes are what is tested.
target_compile_definitions(test_upload_guard PRIVATE
  NTR_WEBP_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/webp")
catch_discover_tests(test_upload_guard)

# test_svg_clean — the SVG allow-list rebuild: every refusal, every kept and
# dropped construct, the CSS tokeniser (through clean_svg), a corpus of known
# SVG XSS payloads, Inkscape- and Illustrator-shaped exports, and idempotence.
# The corpus is read from the source tree (tests/svg_corpus/), hand-written,
# so the committed bytes are what is tested.
add_executable(test_svg_clean test_svg_clean.cpp
  ${NTR_IMAGE_GUARD_SRC})
target_include_directories(test_svg_clean PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_svg_clean PRIVATE Catch2::Catch2WithMain Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
target_compile_definitions(test_svg_clean PRIVATE
  NTR_SVG_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/svg_corpus")
catch_discover_tests(test_svg_clean)

# test_task_db — the tasks schema, reads, and status parsing
add_executable(test_task_db test_task_db.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${NTR_TASK_DB_SRC}
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_attachment_orphans PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_orphans PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_attachment_orphans)

# test_task_comments — the thread, its audit, and the rule that comments
# never touch task_record or bump the task's version.
add_executable(test_task_comments test_task_comments.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_comments PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_comments PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_comments)

# test_task_watch — the three-state watch row (absent / watching /
# explicitly unwatched), auto-watch on create and assignment, and the
# per-member preferences that gate it.
add_executable(test_task_watch test_task_watch.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_watch PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_watch PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_watch)

# test_task_notifications — the derived feed: unread activity computed from
# task_event and task_comment against a per-task read watermark, with no
# notification table of its own.
add_executable(test_task_notifications test_task_notifications.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_notifications PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_notifications PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_notifications)

# test_task_notification_rows — the stored notification: one task_notification
# row per recipient, written in the same transaction as the activity it
# describes (every write path: events, comments, mentions, assignment, the
# purge).
add_executable(test_task_notification_rows test_task_notification_rows.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_notification_rows PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_notification_rows PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_notification_rows)

# test_task_review — a review task locked to its draft (submit, send back,
# close; the board's own writes refused), and the tasks domain's version 2.
add_executable(test_task_review test_task_review.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_review PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_review PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_task_review)

# test_task_blockers — the link store: the join table, its refusals (self,
# duplicate, satisfied, cycle) and the two reads the board and the editor use.
# Not the transitions: those are test_task_blocking_transitions, because a
# refusal and a notification fail for entirely different reasons and a single
# binary covering both says less when it goes red.
add_executable(test_task_blockers test_task_blockers.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_blockers PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_blockers PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_blockers)

# test_task_blocking_transitions — the blocked/unblocked events the four write
# paths emit, and the ones they must NOT emit. Separate from test_task_blockers
# because a refusal and a missing notification fail for different reasons.
add_executable(test_task_blocking_transitions test_task_blocking_transitions.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_blocking_transitions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_blocking_transitions PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_blocking_transitions)

# test_task_digest_source — who a daily task digest is actually built for. The
# only place auth/ and tasks/ meet for mail, and the only place the digest's
# two egress gates (a verified address, a role that still holds use_task_board)
# are reachable by a test: main.cpp is linked into no test binary.
add_executable(test_task_digest_source test_task_digest_source.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/digest_source.cpp
  ${NTR_TASK_DB_SRC}
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_digest_source PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_digest_source PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_task_digest_source)

# test_checklist_rules — a checklist's name and items as typed, a pasted list,
# the card's mark and the refusals' sentences. Pure: no Wt, no database.
add_executable(test_checklist_rules test_checklist_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/checklist_rules.cpp)
target_include_directories(test_checklist_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_checklist_rules PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_checklist_rules)

# test_task_search — the matching rules: words, plurals, weighting, in words.
add_executable(test_task_search test_task_search.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/task_search.cpp)
target_include_directories(test_task_search PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_search PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_task_search)

# test_task_checklists — a task's checklists: the tasks domain's version 3
# migration and the checklist reads and writes.
add_executable(test_task_checklists test_task_checklists.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_checklists PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_checklists PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_task_checklists)

# test_task_copy — task_db::copy_task: a task made from another in one write,
# with a "copied" event naming the source, the source untouched.
add_executable(test_task_copy test_task_copy.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_copy PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_copy PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_task_copy)

# test_task_schema — the tasks tables, columns and indexes a fresh database
# gets from createTables() and task_db's constructor.
add_executable(test_task_schema test_task_schema.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_schema PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_schema PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_task_schema)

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
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${NTR_TASK_DB_SRC}
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_people PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_people PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_task_people)

# test_board_diff — what changed on the board between a drawing and a fresh
# load (moved, added, removed, changed), pure: the live board's diff.
add_executable(test_board_diff test_board_diff.cpp ${CMAKE_SOURCE_DIR}/src/tasks/board_diff.cpp)
target_include_directories(test_board_diff PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_board_diff PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_board_diff)

# test_accounts_diff — what changed in /admin/accounts' table between a
# drawing and a fresh load (added, removed, changed), pure: the live list's diff.
add_executable(test_accounts_diff test_accounts_diff.cpp ${CMAKE_SOURCE_DIR}/src/admin/accounts_diff.cpp)
target_include_directories(test_accounts_diff PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_accounts_diff PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_accounts_diff)

# test_board_view — column semantics, the move menu, the live region, and
# focus restoration after the board re-renders. The focus assertion covers the
# one failure axe cannot see.
#
# The layout overhaul's board: the New task popup (new_task_form.cpp, with
# modal_dialog.cpp), the cards' names (a real auth::user_db, so
# ${NTR_AUTH_SRC} and OpenSSL::Crypto; it carries date_format.cpp too).
# The quick look mounts the whole task editor in that popup, so the board
# links test_task_editor's sources (${NTR_TASK_PAGE_SRC} carries
# assignee_picker.cpp and modal_dialog.cpp) and its libraries.
add_executable(test_board_view test_board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/board_diff.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/quick_look.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/new_task_form.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_board_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_board_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3
  PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_board_view)

# test_quick_look — a task's editor in a popup over a host's page (the board
# today, the timeline next): opening marks it viewed, a vanished task does not
# open, a close redraws the host and returns focus, and an archive from inside
# retires the editor rather than destroying it. The editor's sources and
# libraries as test_board_view links them.
add_executable(test_quick_look test_quick_look.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/quick_look.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_quick_look PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_quick_look PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3
  PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_quick_look)

# test_assignee_picker — the task page's and the New task form's one
# assignee picker: chips and "Add a person…" with JavaScript, a checkbox list
# in a closed disclosure without.
add_executable(test_assignee_picker test_assignee_picker.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/assignee_picker.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp)
target_include_directories(test_assignee_picker PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_assignee_picker PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_assignee_picker)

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
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  # Task 9: task_editor now mounts comment_thread as its own last child.
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # Task 15: comment_thread.cpp now calls tasks::accept_attachment for its
  # own upload form, which media::sniff/strip_metadata (upload_guard.cpp)
  # is what attachment_guard.cpp itself is built on — an undefined
  # reference, not a missing screen, without both.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_task_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_task_editor PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_task_editor)

# test_checklist_panel — a task's checklists on the task page (spec
# 2026-12-17, Part 1): drawn, ticked, added, pasted, edited, deleted and moved,
# each written at once, and the refusals. test_task_editor's sources and
# libraries, because several cases build the panel inside the editor.
add_executable(test_checklist_panel test_checklist_panel.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_checklist_panel PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_checklist_panel PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_checklist_panel)

# test_copy_task_form — copying a task (spec 2026-12-17, Part 2): the form's
# parts and their words, Create copy and its refusals, one copy per form, and
# the /tasks/<id>/copy page without scripts. test_checklist_panel's sources
# and libraries: the form is part of the task page's set.
add_executable(test_copy_task_form test_copy_task_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_copy_task_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_copy_task_form PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_copy_task_form)

# test_blockers_section — the task editor's Blocked-by fieldset: what it lists,
# what the picker offers, and which controls the archive freeze and
# edit_details each take away. Separate from test_task_editor, which is already
# the largest widget test here and covers a different form.
#
# Same source list as test_task_editor, exactly — this is task_editor.cpp's
# OWN fieldset, mounted inside the same widget that comment_thread.cpp mounts
# as its last child, so every source and every library reason test_task_editor
# gives applies unchanged here.
add_executable(test_blockers_section test_blockers_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_blockers_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_blockers_section PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_blockers_section)

# test_comment_thread — Task 9's comment thread: markdown bodies, the
# Mentioned line, soft-delete, and the author/manage_tasks split that gates
# Edit and Delete. Same source list as test_task_editor above, plus
# comment_thread.cpp itself, for the identical reason: auth::user_db& must
# be real so list_users_with_capability and find_user_by_id are actually
# exercised rather than resolving through nothing.
add_executable(test_comment_thread test_comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  # The comment box's and a comment edit's Markdown editor.
  ${CMAKE_SOURCE_DIR}/src/widgets/md_editor.cpp
  # A comment's Delete asks in the screen's confirmation popup.
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # Task 15: the attachment upload form calls tasks::accept_attachment
  # (attachment_guard.cpp), which is built on media::sniff/strip_metadata
  # (media/upload_guard.cpp) — see test_task_editor's identical comment
  # above.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_comment_thread PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_comment_thread PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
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
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/settings_view.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_switch.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_settings_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_settings_view PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_settings_view)

# test_timeline_view — the build-season timeline: a real table with explicit
# roles (caption, scoped headers, a <tbody> per type, bars as colspan'd cells
# carrying their span and real dates), the view drawn from its path (links,
# no Apply), the person select's Show, today marked, the undated note, and the
# quick look over it (so the task page's editor and its sources, as
# test_quick_look links them).
add_executable(test_timeline_view test_timeline_view.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_layout.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/quick_look.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_timeline_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_timeline_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3
  PkgConfig::CMARK OpenSSL::Crypto LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_timeline_view)

# test_timeline_layout — the pure model behind the timeline: grouping by
# type, clamping to the window, the person filter, today's column.
add_executable(test_timeline_layout test_timeline_layout.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_layout.cpp)
target_include_directories(test_timeline_layout PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_timeline_layout PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_timeline_layout)

# test_notifications_view — the /notifications page: newest-first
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
  ${CMAKE_SOURCE_DIR}/src/widgets/form_switch.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/notifications_view.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/date_text.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_notifications_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_notifications_view PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_notifications_view)

# test_header_panel — the header's icon-and-panel control the bell is built on:
# the count as a numeral and the name in words, a press opening the panel the
# host filled, close() / Escape returning focus to the button, a refresh
# closing without moving focus, and a signed-out press opening nothing.
add_executable(test_header_panel test_header_panel.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/header_panel.cpp)
target_include_directories(test_header_panel PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_header_panel PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_header_panel)

# test_contact_in_use — whether contact is set up: a live page with a contact
# form, or any message at all. The mail icon and the inbox both ask it.
add_executable(test_contact_in_use test_contact_in_use.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_in_use.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_contact_in_use PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_in_use PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_contact_in_use)

# test_mail_badge — the mail icon beside the bell (contact::mail_badge, on
# ui::header_panel): its name and count, its panel of the newest new messages
# each linking to the inbox, "View inbox", and the icon going away at a
# refresh once contact is no longer in use.
add_executable(test_mail_badge test_mail_badge.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/mail_badge.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_in_use.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/header_panel.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/date_text.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_mail_badge PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_badge PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3)
catch_discover_tests(test_mail_badge)

# test_member_area_focus — where the focus goes when the member area's
# controls leave the page under it (ui::member_area_focus): the same control
# in the rebuilt header, else the page's heading; the mail icon's to the bell.
add_executable(test_member_area_focus test_member_area_focus.cpp)
target_include_directories(test_member_area_focus PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_member_area_focus PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_member_area_focus)

# test_focus — ui::focus_selector_in_place: the focus moved in the update
# that drew its target, without scrolling, the selector a string literal.
add_executable(test_focus test_focus.cpp)
target_include_directories(test_focus PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_focus PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_focus)

# test_notification_badge — Task 11's header control: the accessible name
# carrying the unread count as words, the disclosure (collapsed until
# pressed, aria-expanded tracking, Escape closing the panel and restoring
# focus to the button — the one failure axe cannot see), the five-item newest
# -first cap, the zero-unread wording, and the session_wants_notification_
# badge guard northtown_app calls before ever constructing this widget.
#
# Same source and link list as test_notifications_view above, its own screen
# aside: ${NTR_AUTH_SRC} (plus OpenSSL::Crypto) so find_user_by_id and the
# "a removed member" fallback are exercised through a REAL user_db.
add_executable(test_notification_badge test_notification_badge.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/notification_badge.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/header_panel.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/date_text.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
# function. Model for the ${NTR_AUTH_SRC} + OpenSSL::Crypto line is
# test_settings_view's own stanza, per the review
# finding recorded there: task_editor now takes an auth::user_db&, and
# without a REAL one behind it, tasks_shell.cpp's own ctx.users wiring
# (the exact dangling-capture site Task 10's Critical came from) is never
# actually exercised.
add_executable(test_tasks_shell test_tasks_shell.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/tasks_shell.cpp
  # The board's New task popup and the /tasks/new page (its picker and
  # popup come with ${NTR_TASK_PAGE_SRC} below); the board reads the team's
  # zone for "today" and a finish date.
  ${CMAKE_SOURCE_DIR}/src/tasks/new_task_form.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  # tasks_shell.cpp routes into all five screens; linking one without the
  # others is an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/tasks/board_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/board_diff.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/quick_look.cpp
  ${NTR_TASK_PAGE_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  # Task 9: task_editor now mounts comment_thread as its own last child.
  ${CMAKE_SOURCE_DIR}/src/tasks/comment_thread.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/upload_send.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/settings_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/timeline_layout.cpp
  # Task 10: the notifications page, /notifications.
  ${CMAKE_SOURCE_DIR}/src/tasks/notifications_view.cpp
  # The fifth screen, /tasks/archive.
  ${CMAKE_SOURCE_DIR}/src/tasks/archive_view.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  # Task 15: comment_thread.cpp's attachment upload form calls
  # tasks::accept_attachment, which is built on media::sniff/strip_metadata
  # — see test_task_editor's identical comment.
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp
  # render_context's remaining stores, so editor_fixture (admin_test_fixture.hpp)
  # can construct a real one: content_db, media_db (plus manifest_writer's own
  # media_scanner.cpp/manifest_document.cpp, i.e. ${NTR_MEDIA_SRC}),
  # contact_db/contact_guard (the rate_limiter type), and
  # admin::revision_db.
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/revision_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_db.cpp
  # revision_db.cpp calls entity_kind_from_string/to_string, which live in
  # entity_snapshot.cpp — an undefined reference, not a missing screen.
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp
  ${NTR_MAIL_SRC})
target_include_directories(test_tasks_shell PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tasks_shell PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto PkgConfig::CMARK LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_tasks_shell)

# test_attachment_guard — Task 13's allow-list: size, then sniff (reusing
# media::sniff/strip_metadata wholesale, per upload_guard.cpp), then the
# named CAD/document extension list. Pure-ish unit like test_upload_guard:
# no database, so no src/db/immediate_sqlite3.cpp (header-only, does not
# exist) and no wtdbo link.
add_executable(test_attachment_guard test_attachment_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/attachment_guard.cpp
  ${NTR_IMAGE_GUARD_SRC})
target_include_directories(test_attachment_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_guard PRIVATE Catch2::Catch2WithMain LibXml2::LibXml2 PkgConfig::VIPS)
# The ceiling's default is wt_config.template.xml's max-request-size, read
# from the source tree so the test fails when the two stop agreeing.
target_compile_definitions(test_attachment_guard PRIVATE NTR_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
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
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_attachment_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_attachment_resource PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_attachment_resource)

# test_unlisted_resource — /unlisted/, the admin-only preview of image files no
# image-list entry names: the administer_site gate, containment, "unlisted now"
# from a fresh read of the manifest, the sniffed-image rule, the headers, and
# admin::unlisted_preview_url's encoding. The auth chain is there for the
# reason test_attachment_resource's stanza gives (handleRequest opens a
# user_db per request); media_worklist.cpp is where the URL builder lives, and
# content_db.cpp is what it calls. resolve_within.cpp holds the containment rule
# (media::resolve_within) the resource shares with the dashboard's delete and
# adopt; media_store.cpp (entry_naming) reaches manifest_writer.cpp and the
# media store in turn.
add_executable(test_unlisted_resource test_unlisted_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/media/unlisted_resource.cpp
  ${CMAKE_SOURCE_DIR}/src/media/media_store.cpp
  ${CMAKE_SOURCE_DIR}/src/media/resolve_within.cpp
  ${CMAKE_SOURCE_DIR}/src/media/manifest_writer.cpp
  ${NTR_MEDIA_SRC}
  ${NTR_IMAGE_GUARD_SRC}
  ${CMAKE_SOURCE_DIR}/src/admin/media_worklist.cpp
  ${CMAKE_SOURCE_DIR}/src/content/content_db.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_unlisted_resource PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_unlisted_resource PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_unlisted_resource)

# test_archive_view — the /tasks/archive screen: the archived rows and only
# those, the empty-state sentence (rather than a <ul> a screen reader
# announces as "list, 0 items"), each row's real <a> anchor to /tasks/<id>
# carrying the task title as its own text, and the assignee names; and its
# search (#archive-search): matches only, best first, where each matched.
#
# auth/user_db.cpp and auth/password_rules.cpp (plus OpenSSL::Crypto) are
# linked for the reason test_notifications_view's stanza gives: archive_view
# takes an auth::user_db& to resolve an assignee id to a display name (and to
# "a removed member" when it does not resolve), and without a REAL user_db
# behind it that branch is never actually exercised.
add_executable(test_archive_view test_archive_view.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/archive_view.cpp
  # The search's no-JavaScript Search button.
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${NTR_TASK_DB_SRC}
  ${CMAKE_SOURCE_DIR}/src/tasks/permissions.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp)
target_include_directories(test_contact_digest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_digest PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_contact_digest)

# test_task_digest — what the task digest says and, more importantly, what it
# does not: a title, an actor's name, what happened and a link, never a
# comment's thread content, which stays behind the members gate.
add_executable(test_task_digest test_task_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp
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
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp
  ${NTR_MAIL_SRC}
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_mail_service PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_service PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_mail_service)

# test_auth_schema — the auth tables, columns and unique indexes a fresh
# database gets from createTables() and user_db's constructor.
add_executable(test_auth_schema test_auth_schema.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_auth_schema PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_schema PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_auth_schema)

# test_auth_migration — the auth domain's version 2 (a parent no longer holds
# the drafting grant) on a database already at version 1, backed up first.
add_executable(test_auth_migration test_auth_migration.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_auth_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_migration PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads)
catch_discover_tests(test_auth_migration)

# test_user_email — the optional account address: stored unverified, proved
# once by a single-use token, un-verified again by any change, and invisible
# to senders until proved. verified_email() is the function every sender
# asks, and "present but unverified reads as absent" is the assertion that
# matters most in this file.
add_executable(test_user_email test_user_email.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_user_email PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_email PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_user_email)

# test_verify_page — the page behind a verification link: it confirms on
# arrival, explains an invalid link rather than 404ing (whoever followed it
# did nothing wrong), and prints neither the token nor the address.
add_executable(test_verify_page test_verify_page.cpp
  ${CMAKE_SOURCE_DIR}/src/pages/verify_page.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_verify_page PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_verify_page PRIVATE
  Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_verify_page)

# test_password_reset — the self-service reset's dangerous half. The
# assertions that matter: an unverified address gets NOTHING (a claim link
# is a complete account takeover), an unknown username mints nothing at all,
# and asking twice leaves ONE live link rather than two.
add_executable(test_password_reset test_password_reset.cpp
  ${NTR_AUTH_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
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

# test_change_password_form — My account's change-password form: each refusal
# names its field and changes nothing; a success keeps this browser's sign-in,
# ends the others, and queues the notice only for a confirmed address.
add_executable(test_change_password_form test_change_password_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/change_password_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/password_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${NTR_AUTH_SRC}
  ${NTR_MAIL_SRC}
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_change_password_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_change_password_form PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_change_password_form)

# test_sign_in_methods — My account's ways in (spec 2026-12-08-google-sign-in):
# the Signing in card's rows, linking, unlinking and removing a password, each
# proved by the current password, the question before a removal, and the
# notice mail.
add_executable(test_sign_in_methods test_sign_in_methods.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/sign_in_methods.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/change_password_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_sign_in.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/google_returns.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/password_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sign_in_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/attendance/team_clock.cpp
  ${NTR_AUTH_SRC}
  ${NTR_MAIL_SRC}
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_sign_in_methods PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sign_in_methods PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_sign_in_methods)

# test_name_form — the one display-name form (My account, Manage, the claim
# page): a refusal keeps the typing and says why, a save shows the stored name
# and says so last, and Cancel is what its host asks for.
add_executable(test_name_form test_name_form.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/display_name_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/name_form.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp)
target_include_directories(test_name_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_name_form PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_name_form)

# test_password_changed_mail — the notice after a password change: when, what
# to do if it was not them, and no secret in it.
add_executable(test_password_changed_mail test_password_changed_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/password_changed_mail.cpp)
target_include_directories(test_password_changed_mail PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_changed_mail PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_password_changed_mail)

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
  ${NTR_QR_SRC})
target_include_directories(test_qr_svg PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_qr_svg PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_qr_svg)

# ---------------------------------------------------------------------------
# No target may list a source twice — including once through a group variable
# and once literally.
#
# This runs at configure time and is a FATAL_ERROR, not a warning, because the
# failure it catches is otherwise silent in every direction: CMake de-dupes
# sources before generating, so a duplicate never reaches a build file, never
# changes a link line, and never turns a test red. `attachment_orphans.cpp`
# and `attachment_resource.cpp` sat listed twice in test_revision_db and were
# found only by reading the file. Grouping removed the old shape of that bug
# and introduced a new one — ${NTR_AUTH_SRC} plus a literal user_db.cpp — so
# the guard is checked here rather than trusted to review.
#
# The SOURCES target property preserves what add_executable was given, before
# de-duplication, which is what makes this checkable at all.
#
# Two things it does NOT cover, stated here because a guard that looks
# thorough is worse than one whose limits are written down:
#
#   * BUILDSYSTEM_TARGETS is per-directory, so this sees the executables
#     declared in THIS file and nothing else. A duplicate in the top-level
#     CMakeLists.txt would pass unnoticed.
#   * It catches a source listed twice, never a source listed once and not
#     needed — a target that pulls in a whole group for one file still links
#     the rest, and only a reader notices. That remains a review question.
get_property(ntr_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(ntr_target IN LISTS ntr_test_targets)
  get_target_property(ntr_type ${ntr_target} TYPE)
  if(NOT ntr_type STREQUAL "EXECUTABLE")
    continue()
  endif()
  get_target_property(ntr_sources ${ntr_target} SOURCES)
  if(NOT ntr_sources)
    continue()
  endif()
  set(ntr_seen "")
  set(ntr_dupes "")
  foreach(ntr_source IN LISTS ntr_sources)
    if(ntr_source IN_LIST ntr_seen)
      list(APPEND ntr_dupes ${ntr_source})
    else()
      list(APPEND ntr_seen ${ntr_source})
    endif()
  endforeach()

  if(ntr_dupes)
    list(REMOVE_DUPLICATES ntr_dupes)
    string(REPLACE ";" "\n    " ntr_dupes_text "${ntr_dupes}")
    message(FATAL_ERROR
      "${ntr_target} lists the same source more than once:\n    ${ntr_dupes_text}\n"
      "Usually this is a module group plus one of its own members — write the "
      "group alone. CMake would de-dupe these silently, which is why this is "
      "an error here instead of something to notice later.")
  endif()
endforeach()
# ---------------------------------------------------------------------------

# test_key_chooser — the select of missing keys plus "Another key...", used by
# the unlisted-file review (and the picker's adopt step).
add_executable(test_key_chooser test_key_chooser.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_key_chooser PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_key_chooser PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_key_chooser)

# test_photo_tray_view — /admin/photos: the tray's grid, uploads and deletes.
add_executable(test_photo_tray_view test_photo_tray_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_photo_tray_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_photo_tray_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_photo_tray_view)

# test_placement_form — the step after choosing an image for a place (drafts
# spec section 4): alt text as used here, credit, a caption for an album
# photo, and where else a listed image is shown.
add_executable(test_placement_form test_placement_form.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_placement_form PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_placement_form PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_placement_form)

# test_image_source — live_images and the draft overlay (draft_images): tray
# photos, per-placement alt text, album changes.
add_executable(test_image_source test_image_source.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/asset_image.cpp
  ${NTR_MEDIA_SRC}
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_image_source PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_image_source PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_image_source)

# test_draft_editor_frame — the draft banner, bottom bar, "This …" block and
# confirmations every draft editor shares (draft_editor_frame.hpp).
add_executable(test_draft_editor_frame test_draft_editor_frame.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_draft_editor_frame PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_editor_frame PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_draft_editor_frame)

# test_draft_preview — /admin/pages/<slug>/preview.
add_executable(test_draft_preview test_draft_preview.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_draft_preview PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_preview PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_draft_preview)

# test_live_payload — admin::live_payload (src/admin/live_payload.cpp): an
# item's payload as it is live, which the editors take as their base.
add_executable(test_live_payload test_live_payload.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_live_payload PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_live_payload PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_live_payload)

# test_review_flow — the review workflow in the editors (src/admin/review_flow.cpp):
# Submit for review's submission and review task, Send back, and the task
# archived by Publish, Discard draft and Delete.
add_executable(test_review_flow test_review_flow.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_review_flow PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_review_flow PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_review_flow)

# test_draft_changes_view — /admin/<item>/changes (src/admin/draft_changes_view.cpp):
# the changes view's text, its folding, its routes and its 404s.
add_executable(test_draft_changes_view test_draft_changes_view.cpp
  ${NTR_ADMIN_SCREEN_SRC})
target_include_directories(test_draft_changes_view PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_changes_view PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto Threads::Threads LibXml2::LibXml2 PkgConfig::VIPS)
catch_discover_tests(test_draft_changes_view)

# Every test target that compiles auth::hash_password links libxcrypt. Done by
# looking at each target's sources rather than per target, because two dozen
# targets pull it in through NTR_AUTH_SRC and the next one will too.
get_property(ntr_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(ntr_target IN LISTS ntr_test_targets)
  get_target_property(ntr_sources ${ntr_target} SOURCES)
  if(ntr_sources AND "${ntr_sources}" MATCHES "src/auth/password_hash\\.cpp")
    target_link_libraries(${ntr_target} PRIVATE ${CRYPT_LIBRARY})
  endif()
endforeach()

# Every target whose sources include the Markdown wrapper links cmark: the
# admin screen group carries it (NTR_PUBLIC_RENDER_SRC), so two dozen targets
# need it at once.
foreach(ntr_target IN LISTS ntr_test_targets)
  get_target_property(ntr_sources ${ntr_target} SOURCES)
  if(ntr_sources AND "${ntr_sources}" MATCHES "src/content/markdown\\.cpp")
    target_link_libraries(${ntr_target} PRIVATE PkgConfig::CMARK)
  endif()
endforeach()

# test_date_text — a stored UTC WDateTime as the reader reads it, in a zone
add_executable(test_date_text test_date_text.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/date_text.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp)
target_include_directories(test_date_text PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_date_text PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_date_text)

# test_date_format — the one formatter for dates and times, in the reader's order
# (Wt::Wt for event_when.hpp, the adapter from an event_entry to the pure
# formatter; date_format.cpp itself stays without Wt)
add_executable(test_date_format test_date_format.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp)
target_include_directories(test_date_format PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_date_format PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_date_format)

# test_activity_feed — the task page's Activity: the merge of events,
# comments and attachments into one time order, and each event in words.
add_executable(test_activity_feed test_activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/tasks/activity_feed.cpp
  ${CMAKE_SOURCE_DIR}/src/display/date_format.cpp)
target_include_directories(test_activity_feed PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_activity_feed PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_activity_feed)

# test_scroll_region — ui::add_scroll_region / add_scrolling_table
# (src/widgets/scroll_region.hpp): wide content scrolls in a named, focusable
# region of its own, a table's named by its caption.
add_executable(test_scroll_region test_scroll_region.cpp)
target_include_directories(test_scroll_region PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_scroll_region PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_scroll_region)

# test_draft_payload — placements and album changes <-> JSON. No database.
add_executable(test_draft_payload test_draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp)
target_include_directories(test_draft_payload PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_payload PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_draft_payload)

# test_album_state — an album's intended state: its JSON, the old array form,
# the Publish merge, moves and the position sentence. No database.
add_executable(test_album_state test_album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp)
target_include_directories(test_album_state PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_album_state PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_album_state)

# test_draft_db — the drafts table: versioned saves, discard, keys in use.
add_executable(test_draft_db test_draft_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_draft_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_draft_db)

# test_draft_migration — the draft domain's version 2 (draft_submission and
# draft_sent_back) on a database already at version 1, backed up first.
add_executable(test_draft_migration test_draft_migration.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_db.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp ${CMAKE_SOURCE_DIR}/src/db/upgrade_backup.cpp)
target_include_directories(test_draft_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_migration PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_draft_migration)

# test_confirm_popup — ui::confirm_popup and ui::add_inline_confirmation: one
# confirmation (question, explanation, safe button first and focused, the
# action, an optional must-type field the server re-checks) as a popup that
# stacks over another, and the same ids in place without JavaScript.
add_executable(test_confirm_popup test_confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/modal_dialog.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/confirm_popup.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp)
target_include_directories(test_confirm_popup PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_confirm_popup PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test)
catch_discover_tests(test_confirm_popup)

# test_md_editor — ui::md_editor (src/widgets/md_editor.hpp): a Markdown
# field's toolbar, its Write / Preview pair, and the server's preview (the
# public pages' own rendering, an empty field's "Nothing to preview.", and a
# Preview button below the field without JavaScript).
add_executable(test_md_editor test_md_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/md_editor.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/button.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/toast.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/external_links.cpp
  ${CMAKE_SOURCE_DIR}/src/content/markdown.cpp)
target_include_directories(test_md_editor PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_md_editor PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test PkgConfig::CMARK)
catch_discover_tests(test_md_editor)

# test_request_limit — media::request_limit_text / server_refused_sentence
# (header-only, no Wt) and the restore guard tests hold.
add_executable(test_request_limit test_request_limit.cpp)
target_include_directories(test_request_limit PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_request_limit PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_request_limit)

# test_file_types — the one file-type list shared by task attachments and
# the team documents page. Header-only, no Wt.
add_executable(test_file_types test_file_types.cpp)
target_include_directories(test_file_types PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_file_types PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_file_types)

# test_people_order — the people screen's order: staff by ordinal, alumni
# grouped by year, moves and the position sentences. No database, no Wt.
add_executable(test_people_order test_people_order.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/people_order.cpp)
target_include_directories(test_people_order PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_people_order PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo)
catch_discover_tests(test_people_order)

# test_sponsor_order — the Sponsors list's tables, stamps, a move's place
# (list_order.hpp, shared with the Pages list) and its sentences. Header-only,
# no Wt.
add_executable(test_sponsor_order test_sponsor_order.cpp)
target_include_directories(test_sponsor_order PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sponsor_order PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_sponsor_order)

# test_photo_choices — which photos a person's Save offers to delete: the
# previous one and every one replaced before saving. Header-only, no Wt.
add_executable(test_photo_choices test_photo_choices.cpp)
target_include_directories(test_photo_choices PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_photo_choices PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_photo_choices)

# test_word_diff — diff::tokens / word_diff / whitespace_only
# (src/diff/word_diff.cpp), pure, no Wt.
add_executable(test_word_diff test_word_diff.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/word_diff.cpp)
target_include_directories(test_word_diff PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_word_diff PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_word_diff)

# test_md_runs — diff::md_words / md_diff (src/diff/md_runs.cpp), cmark, no Wt.
add_executable(test_md_runs test_md_runs.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/md_runs.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/word_diff.cpp)
target_include_directories(test_md_runs PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_md_runs PRIVATE Catch2::Catch2WithMain PkgConfig::CMARK)
catch_discover_tests(test_md_runs)

# test_draft_changes — admin::compare (src/admin/draft_changes.cpp): what a
# draft changes against live, field by field, section by section and photo by
# photo, over payloads built in the test. No database.
add_executable(test_draft_changes test_draft_changes.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes_fields.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_changes_albums.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/album_state.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/draft_payload.cpp
  ${CMAKE_SOURCE_DIR}/src/admin/entity_snapshot.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/md_runs.cpp
  ${CMAKE_SOURCE_DIR}/src/diff/word_diff.cpp)
target_include_directories(test_draft_changes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_draft_changes PRIVATE Catch2::Catch2WithMain Wt::Wt PkgConfig::CMARK)
catch_discover_tests(test_draft_changes)


# test_document_link_address — a team-document link's address rule; header-only, no Wt
add_executable(test_document_link_address test_document_link_address.cpp)
target_include_directories(test_document_link_address PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_document_link_address PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_document_link_address)
