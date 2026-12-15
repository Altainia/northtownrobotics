#include "diff/md_runs.hpp"

#include <cmark.h>

#include <cstddef>
#include <cstdlib>

namespace diff
{
	namespace
	{
		bool is_space(const std::string& token)
		{
			return !token.empty() && (token[0] == ' ' || token[0] == '\t' || token[0] == '\n' || token[0] == '\r' ||
			                          token[0] == '\f' || token[0] == '\v');
		}

		bool is_block_end(cmark_node_type type)
		{
			return type == CMARK_NODE_PARAGRAPH || type == CMARK_NODE_HEADING || type == CMARK_NODE_CODE_BLOCK ||
			       type == CMARK_NODE_ITEM || type == CMARK_NODE_HTML_BLOCK || type == CMARK_NODE_THEMATIC_BREAK;
		}

		// The block and image context a node sits in, from its ancestors.
		void add_context(cmark_node* node, style& st)
		{
			for(cmark_node* p = node; p != nullptr; p = cmark_node_parent(p))
			{
				switch(cmark_node_get_type(p))
				{
				case CMARK_NODE_ITEM:
					if(st.list == 0)
					{
						cmark_node* const list = cmark_node_parent(p);
						st.list = list != nullptr && cmark_node_get_list_type(list) == CMARK_ORDERED_LIST ? 2 : 1;
					}
					break;
				case CMARK_NODE_BLOCK_QUOTE:
					st.quote = true;
					break;
				case CMARK_NODE_CODE_BLOCK:
					st.codeblock = true;
					break;
				case CMARK_NODE_IMAGE:
					if(st.image.empty())
					{
						const char* const url = cmark_node_get_url(p);
						st.image              = url != nullptr && *url != '\0' ? url : "(no address)";
					}
					break;
				default:
					break;
				}
			}
		}

		struct words_builder
		{
			std::vector<styled_word> words;
			bool                     pending_break{};

			void add(std::string_view text, const style& st)
			{
				if(text.empty())
				{
					return;
				}
				if(pending_break)
				{
					if(!words.empty())
					{
						words.push_back({"\n\n", style{}});
					}
					pending_break = false;
				}
				for(auto& token: tokens(text))
				{
					words.push_back({std::move(token), st});
				}
			}
		};

		std::string quoted(const std::string& words)
		{
			return "“" + words + "”";
		}

		void notes_for(const std::string& words, const style& was, const style& now, std::vector<std::string>& out)
		{
			const auto q = quoted(words);
			if(was.bold != now.bold)
			{
				out.push_back(q + (now.bold ? " made bold" : " no longer bold"));
			}
			if(was.italic != now.italic)
			{
				out.push_back(q + (now.italic ? " made italic" : " no longer italic"));
			}
			if(was.code != now.code)
			{
				out.push_back(q + (now.code ? " made code" : " no longer code"));
			}
			if(was.link != now.link)
			{
				if(now.link.empty())
				{
					out.push_back(q + " no longer a link");
				}
				else if(was.link.empty())
				{
					out.push_back(q + " made a link to " + now.link);
				}
				else
				{
					out.push_back(q + " link changed from " + was.link + " to " + now.link);
				}
			}
			if(was.heading != now.heading)
			{
				if(now.heading == 0)
				{
					out.push_back(q + " no longer a heading");
				}
				else if(was.heading == 0)
				{
					out.push_back(q + " made a heading");
				}
				else
				{
					out.push_back(q + " heading changed to level " + std::to_string(now.heading));
				}
			}
			if(was.list != now.list)
			{
				out.push_back(q + (now.list == 0   ? " no longer a list"
				                   : now.list == 1 ? " made a bullet list"
				                                   : " made a numbered list"));
			}
			if(was.quote != now.quote)
			{
				out.push_back(q + (now.quote ? " made a quote" : " no longer a quote"));
			}
			if(was.codeblock != now.codeblock)
			{
				out.push_back(q + (now.codeblock ? " made a code block" : " no longer a code block"));
			}
			if(was.image != now.image)
			{
				if(now.image.empty())
				{
					out.push_back(q + " no longer an image");
				}
				else if(was.image.empty())
				{
					out.push_back(q + " made an image (" + now.image + ")");
				}
				else
				{
					out.push_back(q + " image address changed from " + was.image + " to " + now.image);
				}
			}
		}

		// The style of every byte of the plain text.
		std::vector<const style*> byte_styles(const std::vector<styled_word>& words)
		{
			std::vector<const style*> out;
			for(const auto& w: words)
			{
				out.insert(out.end(), w.text.size(), &w.st);
			}
			return out;
		}

		// A list as the word styles cannot see it.
		struct list_shape
		{
			bool ordered{};
			int  start{};
			bool tight{};
		};

		// A block as its kind (with a heading's level and a list's type) and the blocks inside it. A list whose
		// items hold nothing but other lists has no words of its own (`bare_list`), and `words` are the words
		// inside it, which name it when its kind changes.
		struct block_shape
		{
			std::string              kind;
			std::vector<block_shape> children;
			bool                     bare_list{};
			std::string              words;
		};

		// The words of the text inside a node, one space between pieces.
		std::string words_inside(cmark_node* node)
		{
			std::string       out;
			cmark_iter* const iter = cmark_iter_new(node);
			for(auto event = cmark_iter_next(iter); event != CMARK_EVENT_DONE; event = cmark_iter_next(iter))
			{
				cmark_node* const n    = cmark_iter_get_node(iter);
				const auto        type = cmark_node_get_type(n);
				if(event != CMARK_EVENT_ENTER || (type != CMARK_NODE_TEXT && type != CMARK_NODE_CODE))
				{
					continue;
				}
				if(const char* const t = cmark_node_get_literal(n); t != nullptr && *t != '\0')
				{
					out += out.empty() ? "" : " ";
					out += t;
				}
			}
			cmark_iter_free(iter);
			return out;
		}

		// Every item of the list holds only lists (or nothing), so no word sits directly in this list.
		bool is_bare_list(cmark_node* list)
		{
			for(cmark_node* item = cmark_node_first_child(list); item != nullptr; item = cmark_node_next(item))
			{
				for(cmark_node* c = cmark_node_first_child(item); c != nullptr; c = cmark_node_next(c))
				{
					if(cmark_node_get_type(c) != CMARK_NODE_LIST)
					{
						return false;
					}
				}
			}
			return true;
		}

		// Blocks nested deeper than this are not read: a field of a thousand ">" nests a thousand quotes, and
		// this recursion must not be what a typed field can exhaust the stack with.
		constexpr int max_block_depth = 32;

		std::vector<block_shape> blocks_in(cmark_node* parent, int depth = 0)
		{
			std::vector<block_shape> out;
			if(depth >= max_block_depth)
			{
				return out;
			}
			for(cmark_node* child = cmark_node_first_child(parent); child != nullptr; child = cmark_node_next(child))
			{
				const auto type = cmark_node_get_type(child);
				if(type < CMARK_NODE_FIRST_BLOCK || type > CMARK_NODE_LAST_BLOCK)
				{
					continue;
				}
				block_shape b{.kind = std::to_string(static_cast<int>(type))};
				if(type == CMARK_NODE_HEADING)
				{
					b.kind += "h" + std::to_string(cmark_node_get_heading_level(child));
				}
				else if(type == CMARK_NODE_LIST)
				{
					b.kind += cmark_node_get_list_type(child) == CMARK_ORDERED_LIST ? "o" : "b";
					b.bare_list = is_bare_list(child);
					if(b.bare_list)
					{
						b.words = words_inside(child);
					}
				}
				b.children = blocks_in(child, depth + 1);
				out.push_back(std::move(b));
			}
			return out;
		}

		// A block that changed kind where nothing was added or removed: compared only between sibling lists of
		// the same length, pairwise, and inside each pair. A block added or removed changes the length, which
		// the words explain (a paragraph or an item added is its words added), so it is never a difference.
		bool kinds_differ(const std::vector<block_shape>& was, const std::vector<block_shape>& now)
		{
			if(was.size() != now.size())
			{
				return false;
			}
			for(std::size_t k = 0; k < was.size(); ++k)
			{
				if(was[k].kind != now[k].kind || kinds_differ(was[k].children, now[k].children))
				{
					return true;
				}
			}
			return false;
		}

		// A list with no words of its own that changed kind, where nothing was added or removed beside it
		// (compared as `kinds_differ` compares): its words cannot carry the change, so it is named by the words
		// inside it, as a list whose words changed kind is named by them.
		void bare_list_notes(const std::vector<block_shape>& was, const std::vector<block_shape>& now,
		                     std::vector<std::string>& out)
		{
			if(was.size() != now.size())
			{
				return;
			}
			for(std::size_t k = 0; k < was.size(); ++k)
			{
				const auto& w = was[k];
				const auto& n = now[k];
				if(w.bare_list && n.bare_list && w.kind != n.kind && !n.words.empty())
				{
					out.push_back("the list around " + quoted(n.words) +
					              (n.kind.back() == 'o' ? " made a numbered list" : " made a bullet list"));
				}
				bare_list_notes(w.children, n.children, out);
			}
		}

		// What the word styles cannot carry. `unmodelled` is the blocks no note names (thematic breaks, HTML
		// blocks) and the images with no alt text; `lists` each list's start and spacing, in order; `blocks`
		// the document's block tree, by kind; `bare_images` the addresses of the images with no alt text.
		struct structure
		{
			std::string              unmodelled;
			std::vector<list_shape>  lists;
			std::vector<block_shape> blocks;
			std::vector<std::string> bare_images;
		};

		// A list's start number or spacing changed. Only lists in the same place on both sides are compared;
		// a list made or unmade is a note of its own, or the blocks differ.
		bool lists_differ(const std::vector<list_shape>& was, const std::vector<list_shape>& now)
		{
			if(was.size() != now.size())
			{
				return false;
			}
			for(std::size_t k = 0; k < was.size(); ++k)
			{
				if(was[k].tight != now[k].tight || (was[k].ordered && now[k].ordered && was[k].start != now[k].start))
				{
					return true;
				}
			}
			return false;
		}

		structure structure_of(std::string_view markdown)
		{
			structure out;
			if(markdown.empty())
			{
				return out;
			}
			cmark_node* const root =
			  cmark_parse_document(markdown.data(), markdown.size(), CMARK_OPT_DEFAULT | CMARK_OPT_SAFE);
			if(root == nullptr)
			{
				return out;
			}
			cmark_iter* const iter = cmark_iter_new(root);
			for(auto event = cmark_iter_next(iter); event != CMARK_EVENT_DONE; event = cmark_iter_next(iter))
			{
				cmark_node* const node = cmark_iter_get_node(iter);
				const auto        type = cmark_node_get_type(node);
				if(event != CMARK_EVENT_ENTER)
				{
					continue;
				}
				switch(type)
				{
				case CMARK_NODE_THEMATIC_BREAK:
					out.unmodelled += "hr;";
					break;
				case CMARK_NODE_HTML_BLOCK:
					out.unmodelled += "html;";
					break;
				case CMARK_NODE_LIST:
					out.lists.push_back({cmark_node_get_list_type(node) == CMARK_ORDERED_LIST,
					                     cmark_node_get_list_start(node), cmark_node_get_list_tight(node) != 0});
					break;
				case CMARK_NODE_IMAGE:
					if(cmark_node_first_child(node) == nullptr)
					{
						const char* const url = cmark_node_get_url(node);
						out.bare_images.emplace_back(url != nullptr && *url != '\0' ? url : "(no address)");
						out.unmodelled += "img;";
					}
					break;
				default:
					break;
				}
			}
			cmark_iter_free(iter);
			out.blocks = blocks_in(root);
			cmark_node_free(root);
			return out;
		}

		std::string plain_text(const std::vector<styled_word>& words)
		{
			std::string out;
			for(const auto& w: words)
			{
				out += w.text;
			}
			return out;
		}
	} // namespace

	std::vector<styled_word> md_words(std::string_view markdown)
	{
		if(markdown.empty())
		{
			return {};
		}
		cmark_node* const root =
		  cmark_parse_document(markdown.data(), markdown.size(), CMARK_OPT_DEFAULT | CMARK_OPT_SAFE);
		if(root == nullptr)
		{
			return {};
		}

		words_builder     b;
		int               bold   = 0;
		int               italic = 0;
		style             st;
		cmark_iter* const iter = cmark_iter_new(root);
		for(auto event = cmark_iter_next(iter); event != CMARK_EVENT_DONE; event = cmark_iter_next(iter))
		{
			cmark_node* const node  = cmark_iter_get_node(iter);
			const auto        type  = cmark_node_get_type(node);
			const bool        enter = event == CMARK_EVENT_ENTER;
			switch(type)
			{
			case CMARK_NODE_STRONG:
				bold += enter ? 1 : -1;
				break;
			case CMARK_NODE_EMPH:
				italic += enter ? 1 : -1;
				break;
			case CMARK_NODE_HEADING:
				st.heading = enter ? cmark_node_get_heading_level(node) : 0;
				break;
			case CMARK_NODE_LINK:
				if(enter)
				{
					const char* const url = cmark_node_get_url(node);
					st.link               = url != nullptr ? url : "";
				}
				else
				{
					st.link.clear();
				}
				break;
			case CMARK_NODE_TEXT:
			case CMARK_NODE_CODE:
			case CMARK_NODE_CODE_BLOCK:
			case CMARK_NODE_SOFTBREAK:
			case CMARK_NODE_LINEBREAK:
			{
				style here  = st;
				here.bold   = bold > 0;
				here.italic = italic > 0;
				here.code   = type == CMARK_NODE_CODE;
				add_context(node, here);
				std::string_view text;
				if(type == CMARK_NODE_SOFTBREAK)
				{
					text = " ";
				}
				else if(type == CMARK_NODE_LINEBREAK)
				{
					text = "\n";
				}
				else if(const char* const t = cmark_node_get_literal(node))
				{
					text = t;
				}
				b.add(text, here);
				break;
			}
			default:
				break;
			}
			if((!enter || type == CMARK_NODE_CODE_BLOCK || type == CMARK_NODE_THEMATIC_BREAK) && is_block_end(type))
			{
				b.pending_break = true;
			}
		}
		cmark_iter_free(iter);
		cmark_node_free(root);
		return std::move(b.words);
	}

	md_change md_diff(std::string_view before, std::string_view after)
	{
		const auto before_words = md_words(before);
		const auto after_words  = md_words(after);
		const auto before_text  = plain_text(before_words);
		const auto after_text   = plain_text(after_words);
		const auto bs           = byte_styles(before_words);
		const auto as           = byte_styles(after_words);

		md_change out;
		out.runs = word_diff(before_text, after_text);
		// The notes walk the unfolded runs: a short shared word folded into the changes either side for
		// display keeps its format change (nothing may be silent).
		const auto shared = raw_word_diff(before_text, after_text);

		// Compared byte by byte, so a style boundary inside a token is a boundary of its own.
		std::size_t i = 0; // byte offset in before_text
		std::size_t j = 0; // byte offset in after_text

		std::string group;
		style       group_was;
		style       group_now;
		bool        open  = false;
		bool        gap   = false; // whitespace seen since the group's last piece
		const auto  flush = [&] {
      if(open)
      {
        notes_for(group, group_was, group_now, out.format_notes);
      }
      open = false;
      gap  = false;
      group.clear();
		};

		for(const auto& r: shared)
		{
			for(const auto& token: tokens(r.text))
			{
				if(r.kind == op::removed)
				{
					i += token.size();
					flush();
					continue;
				}
				if(r.kind == op::added)
				{
					j += token.size();
					flush();
					continue;
				}
				if(is_space(token))
				{
					i += token.size();
					j += token.size();
					gap = open;
					continue;
				}
				std::size_t k = 0;
				while(k < token.size())
				{
					const style& was = *bs[i + k];
					const style& now = *as[j + k];
					std::size_t  end = k + 1;
					while(end < token.size() && *bs[i + end] == was && *as[j + end] == now)
					{
						++end;
					}
					const auto piece = token.substr(k, end - k);
					if(was == now)
					{
						flush();
					}
					else if(open && group_was == was && group_now == now)
					{
						if(gap)
						{
							group += ' ';
						}
						group += piece;
						gap = false;
					}
					else
					{
						flush();
						open      = true;
						group     = piece;
						group_was = was;
						group_now = now;
					}
					k = end;
				}
				i += token.size();
				j += token.size();
			}
		}
		flush();

		// An image with no alt text has no words to carry its address: name an address change outright, as a
		// link's is named, when both sides hold the same number of such images.
		const auto was_shape = structure_of(before);
		const auto now_shape = structure_of(after);
		if(was_shape.bare_images.size() == now_shape.bare_images.size())
		{
			for(std::size_t k = 0; k < was_shape.bare_images.size(); ++k)
			{
				if(was_shape.bare_images[k] != now_shape.bare_images[k])
				{
					out.format_notes.push_back("image changed from " + was_shape.bare_images[k] + " to " +
					                           now_shape.bare_images[k]);
				}
			}
		}

		bare_list_notes(was_shape.blocks, now_shape.blocks, out.format_notes);

		// Nothing may be silent. Markdown that differs with identical words and no note is still a change; so
		// is a change no note can name (a thematic break, an HTML block, a list's start or spacing, an image
		// with no alt text added or removed), whatever happened to the words; and a block that changed kind
		// where no block was added or removed beside it, while its words changed too, when no note names
		// anything.
		bool all_same = true;
		for(const auto& r: out.runs)
		{
			all_same = all_same && r.kind == op::same;
		}
		const bool silent = out.format_notes.empty();
		if((silent && all_same && before != after && !whitespace_only(before, after)) ||
		   was_shape.unmodelled != now_shape.unmodelled || lists_differ(was_shape.lists, now_shape.lists) ||
		   (silent && kinds_differ(was_shape.blocks, now_shape.blocks)))
		{
			out.format_notes.push_back("formatting changed");
		}
		return out;
	}

} // namespace diff
