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
					out.push_back(q + " link changed to " + now.link);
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

		words_builder            b;
		style                    st;
		std::vector<std::string> links;
		cmark_iter* const        iter = cmark_iter_new(root);
		for(auto event = cmark_iter_next(iter); event != CMARK_EVENT_DONE; event = cmark_iter_next(iter))
		{
			cmark_node* const node  = cmark_iter_get_node(iter);
			const auto        type  = cmark_node_get_type(node);
			const bool        enter = event == CMARK_EVENT_ENTER;
			switch(type)
			{
			case CMARK_NODE_STRONG:
				st.bold = enter;
				break;
			case CMARK_NODE_EMPH:
				st.italic = enter;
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
			{
				const char* const t = cmark_node_get_literal(node);
				b.add(t != nullptr ? t : "", st);
				break;
			}
			case CMARK_NODE_CODE:
			{
				style code          = st;
				code.code           = true;
				const char* const t = cmark_node_get_literal(node);
				b.add(t != nullptr ? t : "", code);
				break;
			}
			case CMARK_NODE_CODE_BLOCK:
			{
				style code          = st;
				code.code           = true;
				const char* const t = cmark_node_get_literal(node);
				b.add(t != nullptr ? t : "", code);
				break;
			}
			case CMARK_NODE_SOFTBREAK:
				b.add(" ", st);
				break;
			case CMARK_NODE_LINEBREAK:
				b.add("\n", st);
				break;
			default:
				break;
			}
			if(!enter || type == CMARK_NODE_CODE_BLOCK || type == CMARK_NODE_THEMATIC_BREAK)
			{
				if(is_block_end(type))
				{
					b.pending_break = true;
				}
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

		std::string before_text;
		std::string after_text;
		for(const auto& w: before_words)
		{
			before_text += w.text;
		}
		for(const auto& w: after_words)
		{
			after_text += w.text;
		}

		md_change out;
		out.runs = word_diff(before_text, after_text);

		// Tokens of the plain text may merge two adjacent styled words; map each token to the style
		// of the styled word holding its first byte.
		const auto token_styles = [](const std::vector<styled_word>& words, const std::string& text) {
			std::vector<const style*> result;
			std::vector<std::size_t>  starts;
			std::size_t               at = 0;
			for(const auto& w: words)
			{
				starts.push_back(at);
				at += w.text.size();
			}
			std::size_t word = 0;
			std::size_t pos  = 0;
			for(const auto& token: tokens(text))
			{
				while(word + 1 < words.size() && starts[word + 1] <= pos)
				{
					++word;
				}
				result.push_back(&words[word].st);
				pos += token.size();
			}
			return result;
		};
		const auto bs = token_styles(before_words, before_text);
		const auto as = token_styles(after_words, after_text);

		std::size_t i = 0;
		std::size_t j = 0;

		std::string group;
		style       group_was;
		style       group_now;
		bool        open  = false;
		const auto  flush = [&] {
      if(open)
      {
        notes_for(group, group_was, group_now, out.format_notes);
      }
      open = false;
      group.clear();
		};

		for(const auto& r: out.runs)
		{
			const auto toks = tokens(r.text);
			for(const auto& token: toks)
			{
				if(r.kind == op::removed)
				{
					++i;
					flush();
					continue;
				}
				if(r.kind == op::added)
				{
					++j;
					flush();
					continue;
				}
				const style& was = *bs[i++];
				const style& now = *as[j++];
				if(is_space(token))
				{
					continue; // whitespace joins a group but never starts or breaks one
				}
				if(was == now)
				{
					flush();
					continue;
				}
				if(open && group_was == was && group_now == now)
				{
					group += ' ';
					group += token;
				}
				else
				{
					flush();
					open      = true;
					group     = token;
					group_was = was;
					group_now = now;
				}
			}
		}
		flush();
		return out;
	}

} // namespace diff
