#!/usr/bin/env bash
# Format the C++ tree with clang-format, or check that it is formatted.
#
#   scripts/format.sh            format every C++ file in place
#   scripts/format.sh --check    change nothing; list each unformatted file and exit 1
#   scripts/format.sh [--check] FILE...
#                                the same, for the files named; a name that is not a C++
#                                source under src/ or tests/ is skipped
#   scripts/format.sh --staged   check the staged (index) copy of each staged C++ file, which is
#                                what a commit records (.githooks/pre-commit)
#
# The file list is every *.cpp and *.hpp under src/ and tests/: all the C++ the build compiles.
# Nothing else is formatted (media/, build*/, node_modules/ hold no tracked C++).
#
# clang-format's output changes between major versions, so the tree is formatted with one major,
# NTR_CLANG_FORMAT_MAJOR below. Under another major the check would fail on code nobody touched,
# so --check and --staged exit 77 ("skipped", which ctest's SKIP_RETURN_CODE reads) when
# clang-format is missing or its major differs. Formatting in place under another major is refused
# (exit 1) for the same reason. CLANG_FORMAT names another binary (e.g. clang-format-21).
set -euo pipefail

NTR_CLANG_FORMAT_MAJOR=21
SKIP=77

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

check=0
staged=0
if [[ "${1:-}" == "--check" ]]; then
	check=1
	shift
elif [[ "${1:-}" == "--staged" ]]; then
	check=1
	staged=1
	shift
fi

clang_format="${CLANG_FORMAT:-clang-format}"
if ! command -v "$clang_format" > /dev/null 2>&1; then
	echo "format.sh: $clang_format is not installed." >&2
	if [[ $check -eq 0 ]]; then
		exit 1
	fi
	echo "format.sh: check skipped." >&2
	exit "$SKIP"
fi
major="$("$clang_format" --version | sed -nE 's/.*version ([0-9]+)\..*/\1/p' | head -n 1)"
if [[ "$major" != "$NTR_CLANG_FORMAT_MAJOR" ]]; then
	echo "format.sh: the tree is formatted with clang-format $NTR_CLANG_FORMAT_MAJOR;" \
	     "$clang_format is version ${major:-unknown}." >&2
	if [[ $check -eq 0 ]]; then
		echo "format.sh: not formatting with it (set CLANG_FORMAT to a clang-format $NTR_CLANG_FORMAT_MAJOR)." >&2
		exit 1
	fi
	echo "format.sh: check skipped." >&2
	exit "$SKIP"
fi

is_cxx_source()
{
	[[ "$1" =~ ^(src|tests)/.*\.(cpp|hpp)$ ]]
}

files=()
if [[ $staged -eq 1 ]]; then
	while IFS= read -r -d '' f; do
		if is_cxx_source "$f"; then
			files+=("$f")
		fi
	done < <(git diff --cached --name-only --diff-filter=ACMR -z)
elif [[ $# -gt 0 ]]; then
	for f in "$@"; do
		if is_cxx_source "$f" && [[ -f "$f" ]]; then
			files+=("$f")
		fi
	done
elif git rev-parse --is-inside-work-tree > /dev/null 2>&1; then
	while IFS= read -r -d '' f; do
		files+=("$f")
	done < <(git ls-files -z -- 'src/*.cpp' 'src/*.hpp' 'tests/*.cpp' 'tests/*.hpp')
else
	while IFS= read -r -d '' f; do
		files+=("${f#./}")
	done < <(find ./src ./tests -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0 | sort -z)
fi

if [[ ${#files[@]} -eq 0 ]]; then
	exit 0
fi

if [[ $check -eq 0 ]]; then
	printf '%s\0' "${files[@]}" | xargs -0 -n 50 -P 8 "$clang_format" -i
	exit 0
fi

unformatted=()
if [[ $staged -eq 1 ]]; then
	for f in "${files[@]}"; do
		if ! git show ":$f" | "$clang_format" --dry-run --Werror --assume-filename="$f" > /dev/null 2>&1; then
			unformatted+=("$f")
		fi
	done
else
	# One clang-format per file, eight at a time; each prints its name only when it would change.
	while IFS= read -r f; do
		unformatted+=("$f")
	done < <(printf '%s\0' "${files[@]}" |
	         xargs -0 -n 1 -P 8 sh -c '"$0" --dry-run --Werror "$1" > /dev/null 2>&1 || printf "%s\n" "$1"' \
	               "$clang_format" |
	         sort)
fi

if [[ ${#unformatted[@]} -gt 0 ]]; then
	if [[ $staged -eq 1 ]]; then
		echo "These staged files are not formatted (run scripts/format.sh FILE..., then stage them again):" >&2
	else
		echo "These files are not formatted (run scripts/format.sh):" >&2
	fi
	printf '  %s\n' "${unformatted[@]}" >&2
	exit 1
fi
