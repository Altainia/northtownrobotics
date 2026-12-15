#include "diff/word_diff.hpp"

#include <algorithm>
#include <cstdint>
#include <cstddef>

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

		// A text's length in code points: a name in another script is not made longer by its encoding.
		std::size_t length_of(const std::string& text)
		{
			return static_cast<std::size_t>(
			  std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
		}

		// Whitespace and ASCII punctuation only: nothing a reader would call a shared word.
		bool is_filler(const std::string& text)
		{
			return std::ranges::all_of(text, [](char c) {
				// ASCII punctuation by range, not std::ispunct, which asks the locale.
				return is_space(c) || (c >= '!' && c <= '/') || (c >= ':' && c <= '@') || (c >= '[' && c <= '`') ||
				       (c >= '{' && c <= '~');
			});
		}

		// A token's weight in the common subsequence: a shared word counts for more than a shared space.
		std::uint32_t weight_of(const std::string& token)
		{
			return is_space(token.front()) ? 1 : 2;
		}

		// One stretch of the diff: shared text, or a change (what it removed, what it added).
		struct stretch
		{
			bool        same = false;
			std::string text;
			std::string removed;
			std::string added;
		};

		std::size_t weight(const stretch& change)
		{
			return std::max(length_of(change.removed), length_of(change.added));
		}

		// The semantic cleanup, in the spirit of diff-match-patch's cleanupSemantic. A shared stretch between
		// two changes is folded into them, so the whole is one change that removes everything before adding
		// anything, when it is
		//   - whitespace or ASCII punctuation only (always), or
		//   - short beside both: twice its length (in code points, its spaces included) is at most the longer
		//     side (removed or added) of the change before it, and of the change after it.
		// So " is " (4) folds only between changes of 8 code points or more on their longer side, while a one-
		// or two-word edit with a shared word or a long shared middle between stays as precise as before.
		// A shared stretch at either end never folds. Repeated until nothing more folds, since a fold makes the
		// change it joins longer.
		std::vector<run> cleaned(const std::vector<run>& runs)
		{
			std::vector<stretch> parts;
			for(const auto& r: runs)
			{
				if(r.kind == op::same)
				{
					parts.push_back({true, r.text, {}, {}});
					continue;
				}
				if(parts.empty() || parts.back().same)
				{
					parts.push_back({});
				}
				(r.kind == op::removed ? parts.back().removed : parts.back().added) += r.text;
			}

			for(bool folded = true; folded;)
			{
				folded = false;
				for(std::size_t k = 1; k + 1 < parts.size(); ++k)
				{
					auto&       before = parts[k - 1];
					const auto& shared = parts[k];
					const auto& after  = parts[k + 1];
					if(!shared.same || before.same || after.same)
					{
						continue;
					}
					const std::size_t twice = 2 * length_of(shared.text);
					if(!is_filler(shared.text) && (twice > weight(before) || twice > weight(after)))
					{
						continue;
					}
					before.removed += shared.text + after.removed;
					before.added += shared.text + after.added;
					parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(k),
					            parts.begin() + static_cast<std::ptrdiff_t>(k + 2));
					folded = true;
					// The merged change is at k - 1 and longer now, so the shared stretch before it (k - 2) may
					// fold too: step back to it, so one pass settles a cascade leftwards (the outer loop stays a
					// guard). After the ++k below, k is k - 2.
					k = k >= 3 ? k - 3 : 0;
				}
			}

			std::vector<run> out;
			for(const auto& part: parts)
			{
				if(part.same)
				{
					append(out, op::same, part.text);
				}
				else
				{
					append(out, op::removed, part.removed);
					append(out, op::added, part.added);
				}
			}
			return out;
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

	std::vector<run> raw_word_diff(std::string_view before, std::string_view after)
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

		// lcs[i][j]: the weight of the heaviest common subsequence of a-middle[i..] and b-middle[j..], a word
		// weighing 2 and a whitespace run 1 (weight_of). Counted alike, a run of shared spaces could outweigh the
		// one shared word between them ("Read the rules before…" and "Please read our new rules carefully
		// before…" tie), and a word the two share would not be shared at all: md_diff names a format change only
		// on a shared word.
		const std::size_t          width = m + 1;
		std::vector<std::uint32_t> lcs((n + 1) * width, 0);
		for(std::size_t i = n; i-- > 0;)
		{
			for(std::size_t j = m; j-- > 0;)
			{
				lcs[i * width + j] = a[head + i] == b[head + j]
				                       ? lcs[(i + 1) * width + j + 1] + weight_of(a[head + i])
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

	std::vector<run> word_diff(std::string_view before, std::string_view after)
	{
		return cleaned(raw_word_diff(before, after));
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
