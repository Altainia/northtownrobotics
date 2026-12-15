#include "diff/word_diff.hpp"

#include <algorithm>
#include <cstdint>

namespace diff
{

	namespace
	{

		bool is_space(char c)
		{
			return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
		}

		void append(std::vector<run>& out, op kind, const std::string& text)
		{
			if(text.empty())
			{
				return;
			}
			if(!out.empty() && out.back().kind == kind)
			{
				out.back().text += text;
			}
			else
			{
				out.push_back({kind, text});
			}
		}

	} // namespace

	std::vector<std::string> tokens(std::string_view text)
	{
		std::vector<std::string> out;
		std::size_t              i = 0;
		while(i < text.size())
		{
			const bool  space = is_space(text[i]);
			std::size_t j     = i + 1;
			while(j < text.size() && is_space(text[j]) == space)
			{
				++j;
			}
			out.emplace_back(text.substr(i, j - i));
			i = j;
		}
		return out;
	}

	std::vector<run> word_diff(std::string_view before, std::string_view after)
	{
		const auto a = tokens(before);
		const auto b = tokens(after);

		// Common head and tail are the usual case (one edit in a long text); only the middle needs the table.
		std::size_t head = 0;
		while(head < a.size() && head < b.size() && a[head] == b[head])
		{
			++head;
		}
		std::size_t tail = 0;
		while(tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail])
		{
			++tail;
		}
		const std::size_t n = a.size() - head - tail;
		const std::size_t m = b.size() - head - tail;

		std::vector<run> out;
		for(std::size_t i = 0; i < head; ++i)
		{
			append(out, op::same, a[i]);
		}

		// The table is n * m cells, and a student can type a field of any size. Past the cap the middle is
		// given as one removed run and one added run: coarse, but both texts still rebuild exactly. The cap is
		// compared by division, so (n + 1) * (m + 1) is never computed and cannot overflow.
		constexpr std::size_t max_cells = 4'000'000;
		if(n != 0 && m != 0 && (n + 1) > max_cells / (m + 1))
		{
			std::string removed;
			std::string added;
			for(std::size_t i = 0; i < n; ++i)
			{
				removed += a[head + i];
			}
			for(std::size_t j = 0; j < m; ++j)
			{
				added += b[head + j];
			}
			append(out, op::removed, removed);
			append(out, op::added, added);
			for(std::size_t k = a.size() - tail; k < a.size(); ++k)
			{
				append(out, op::same, a[k]);
			}
			return out;
		}

		// lcs[i][j]: length of the longest common subsequence of a-middle[i..] and b-middle[j..].
		const std::size_t          width = m + 1;
		std::vector<std::uint32_t> lcs((n + 1) * width, 0);
		for(std::size_t i = n; i-- > 0;)
		{
			for(std::size_t j = m; j-- > 0;)
			{
				lcs[i * width + j] = a[head + i] == b[head + j]
				                       ? lcs[(i + 1) * width + j + 1] + 1
				                       : std::max(lcs[(i + 1) * width + j], lcs[i * width + j + 1]);
			}
		}

		// Walk the table; collect each changed stretch so its removals are emitted before its additions.
		std::string removed;
		std::string added;
		const auto  flush = [&] {
      append(out, op::removed, removed);
      append(out, op::added, added);
      removed.clear();
      added.clear();
		};
		std::size_t i = 0;
		std::size_t j = 0;
		while(i < n || j < m)
		{
			if(i < n && j < m && a[head + i] == b[head + j])
			{
				flush();
				append(out, op::same, a[head + i]);
				++i;
				++j;
			}
			else if(j == m || (i < n && lcs[(i + 1) * width + j] >= lcs[i * width + j + 1]))
			{
				removed += a[head + i];
				++i;
			}
			else
			{
				added += b[head + j];
				++j;
			}
		}
		flush();

		for(std::size_t k = a.size() - tail; k < a.size(); ++k)
		{
			append(out, op::same, a[k]);
		}
		return out;
	}

	bool whitespace_only(std::string_view before, std::string_view after)
	{
		const auto words = [](std::string_view text) {
			auto all = tokens(text);
			std::erase_if(all, [](const std::string& t) { return is_space(t.front()); });
			return all;
		};
		return words(before) == words(after);
	}

} // namespace diff
