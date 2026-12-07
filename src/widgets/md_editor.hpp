#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>
#include <Wt/WTextArea.h>

#include <string>

#include "widgets/external_links.hpp"

// A Markdown field's editor: a formatting toolbar, a Write / Preview pair and
// the server's preview, around a text area that stays a plain <textarea>
// (the comment box's @mention suggestions attach to the same one).
//
// THE BROWSER EDITS, THE SERVER RENDERS. The toolbar's eight buttons (Bold,
// Italic, Link, Heading, Bulleted list, Numbered list, Quote, Code) and the
// shortcuts Ctrl+B, Ctrl+I and Ctrl+K are resources/js/md_editor.js's alone,
// delegated from the document by the data-md-* attributes set here: a press
// is text the script inserts through the browser's own editing
// (execCommand('insertText'), else setRangeText with an input event), so
// Ctrl+Z undoes it and form_dirty.js sees it as typing. Link opens
// #link-dialog, which site_shell builds on every page. The preview is never
// the browser's: Preview hands the field's text to the server through one
// JSignal (preview_requested) and the server draws it with ui::render_markdown,
// the public pages' own rendering, or "Nothing to preview." for a blank field.
//
// WITHOUT JAVASCRIPT the toolbar and the tabs are hidden by CSS (shown under
// `html[data-scripted]`), and a "Preview" button under the field, built only
// then, posts the form and draws the preview below it.
//
// Ids, from `id_prefix`: `<p>-editor` (the wrapper), `<p>-toolbar` and its
// buttons `<p>-bold`, `-italic`, `-link`, `-heading`, `-bullets`, `-numbers`,
// `-quote`, `-code`; `<p>-tabs`, `<p>-write-tab`, `<p>-preview-tab`;
// `<p>-write` (the field's panel) and `<p>-preview` (the preview's);
// `<p>-preview-button` (without JavaScript).
//
// Built in an Ajax update as well as on a full render: it holds no <dialog>
// or <details>, and the script needs nothing of its own per editor.
namespace ui
{
	class md_editor: public Wt::WContainerWidget
	{
	public:
		md_editor(Wt::WTextArea* field, const std::string& id_prefix, std::string site_url, std::string field_name);

		// How links to the site's own pages render in the preview: in a new
		// tab inside a popup (ui::own_links::new_tab), as they will when the
		// text is shown there.
		void set_own_links(own_links own) { m_own_links = own; }

		// Draws `markdown` in the preview: the public rendering, or "Nothing to
		// preview." when it is blank.
		void show_preview(const std::string& markdown);

		// The Preview tab's request, carrying the field's text as the browser
		// has it. Public so a test can deliver it; only md_editor.js emits it.
		Wt::JSignal<std::string>& preview_requested() { return m_preview_requested; }

		Wt::WTextArea* field() const { return m_field; }

	protected:
		void enableAjax() override;

	private:
		void define_preview_function();

		Wt::WTextArea*           m_field{nullptr};
		Wt::WContainerWidget*    m_preview{nullptr};
		std::string              m_site_url;
		std::string              m_field_name;
		own_links                m_own_links{own_links::same_tab};
		Wt::JSignal<std::string> m_preview_requested;
	};

	// Wraps `field`, which must be a child of `parent`: the editor takes the
	// field's place there and holds it. The field's label (a WLabel in
	// `parent` whose buddy it is) names the tabs, the toolbar and the
	// no-JavaScript Preview button. Throws std::invalid_argument when `field`
	// is not `parent`'s.
	md_editor* add_md_editor(Wt::WContainerWidget* parent, Wt::WTextArea* field, std::string id_prefix,
	                         std::string site_url);

	// The same, in the container `field` already sits in. Throws
	// std::invalid_argument when `field` is null or its parent is not a
	// WContainerWidget.
	md_editor* add_md_editor(Wt::WTextArea* field, std::string id_prefix, std::string site_url);
} // namespace ui
