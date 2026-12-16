#pragma once

#include <cstddef>
#include <string>

// The bell's document notice (document highlights spec, "The bell"): how many
// documents highlighted now, with the viewer's own role ticked, reached them
// since they last opened /documents (documents::highlights_for's `unseen`).
// One row in the panel, a page link to /documents (paths::documents_path),
// cleared only by opening that page. Carried to the bell as a count so
// src/tasks/notification_badge takes a source of it without depending on
// src/documents, as attendance_notice does for src/attendance.
struct document_notice
{
	std::size_t count{0};
};

// The row's words: "Documents: N highlighted since your last visit", the same
// for one as for several.
inline std::string document_notice_sentence(std::size_t count)
{
	return "Documents: " + std::to_string(count) + " highlighted since your last visit";
}
