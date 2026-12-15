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

		for(const auto& r: out.runs)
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

		// Nothing may be silent: Markdown that differs with identical words and no note is still a change.
		bool all_same = true;
		for(const auto& r: out.runs)
		{
			all_same = all_same && r.kind == op::same;
		}
		if(all_same && out.format_notes.empty() && before != after && !whitespace_only(before, after))
		{
			out.format_notes.push_back("formatting changed");
		}
		return out;
	}

} // namespace diff
