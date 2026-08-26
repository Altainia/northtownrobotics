# Claim-link QR code — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A coach minting a claim link sees a QR code beside it, so the student standing there can scan it with their phone instead of copying a 100-character URL.

**Architecture:** A self-contained encoder in `src/qr/`, built bottom-up in four testable layers — Galois-field arithmetic, data encoding with version selection, matrix placement, mask selection — then an SVG renderer, then the one UI call site. Nothing depends on Wt below the renderer, so every layer is unit-testable in isolation.

**Tech Stack:** C++23, Wt 4.13.1 (UI layer only), Catch2 3, CTest, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-08-25-claim-link-qr-design.md`

## Global Constraints

- **Byte mode, error-correction level M, versions 1–10 only.** Not all 40 versions, not all four EC levels.
- **An input that does not fit returns an error — never a truncation, never a silent upgrade** to a version no test covered. A truncated URL still scans, into a broken link, and that failure lands on a student.
- **The QR renders only where the plain token already renders**, as inline `<svg>` in the page body. No image route, no `data:` URI, no file, no download affordance. A route would put a full account-takeover token in a URL, and the reverse proxy logs every path.
- **Nothing QR-related may touch `mail::`.** No call, ever.
- **The link text stays, and comes first in the DOM.** The QR is an addition, never the only way to get the token.
- **Derive, do not transcribe.** Log/antilog tables, generator polynomials and format-information bits are all *computed* in code, not typed in as constants. Only the capacity and alignment tables are literal, and Task 2 has you check them against a reference.
- Project rule (CLAUDE.md): a test is not trusted until the code it covers has been broken and the test observed to fail. After restoring a mutated file, **`touch` it before rebuilding**.

---

## File Structure

| File | Responsibility |
|---|---|
| `src/qr/galois.{hpp,cpp}` | GF(256) arithmetic and Reed–Solomon EC codeword generation. No QR concepts. |
| `src/qr/encoder.{hpp,cpp}` | Byte-mode bit stream, version selection, capacity refusal, block interleaving. Produces the final codeword sequence. |
| `src/qr/matrix.{hpp,cpp}` | The module grid: function patterns, data placement, format info, masking and mask selection. |
| `src/qr/svg.{hpp,cpp}` | Module grid → inline SVG string. |
| `src/qr/qr.hpp` | The one public entry point the UI calls. |
| `src/widgets/user_admin_widget.{hpp,cpp}` | Takes `site_url`; renders the QR beside the existing link. |
| `src/widgets/members_section.cpp:555` | Passes `m_site_url` through. |
| `e2e/specs/admin.spec.ts` | Decoder round-trip and axe. |

---

### Task 1: GF(256) arithmetic and Reed–Solomon codewords

**Files:**
- Create: `src/qr/galois.hpp`, `src/qr/galois.cpp`
- Create: `tests/test_qr_galois.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  ```cpp
  namespace qr {
      // Reed-Solomon error-correction codewords for one block.
      std::vector<std::uint8_t> ec_codewords(const std::vector<std::uint8_t>& data,
                                              std::size_t                     ec_count);
  }
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/test_qr_galois.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "qr/galois.hpp"

TEST_CASE("the field's multiplicative identity behaves")
{
	// GF(256) under the QR generator 0x11D. These four hold in any correct
	// implementation and fail loudly in a table built with the wrong
	// primitive polynomial — which is the classic way to get an encoder that
	// produces plausible-looking, unscannable output.
	CHECK(qr::gf_multiply(0, 5) == 0);
	CHECK(qr::gf_multiply(1, 5) == 5);
	CHECK(qr::gf_multiply(5, 1) == 5);
}

TEST_CASE("multiplication is commutative across the whole field")
{
	for(int a = 0; a < 256; ++a)
	{
		for(int b = 0; b < 256; ++b)
		{
			REQUIRE(qr::gf_multiply(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b))
			        == qr::gf_multiply(static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(a)));
		}
	}
}

TEST_CASE("every non-zero element has a multiplicative inverse")
{
	// True only if the log/antilog tables really do span the field. A table
	// built with an off-by-one in the antilog loop passes simpler tests and
	// fails this one.
	for(int a = 1; a < 256; ++a)
	{
		bool found = false;
		for(int b = 1; b < 256 && !found; ++b)
		{
			found = qr::gf_multiply(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)) == 1;
		}
		REQUIRE(found);
	}
}

TEST_CASE("the known-answer vector from the QR specification")
{
	// The specification's own worked example: the 16 data codewords of a
	// version 1-M "HELLO WORLD" symbol, and the 10 error-correction
	// codewords they produce. This is the vector to trust — it exercises the
	// generator polynomial, the polynomial division, and the byte order all
	// at once.
	const std::vector<std::uint8_t> data{0x10, 0x20, 0x0C, 0x56, 0x61, 0x80, 0xEC, 0x11,
	                                      0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11};
	const std::vector<std::uint8_t> expected{0xA5, 0x24, 0xD4, 0xC1, 0xED,
	                                          0x36, 0xC7, 0x87, 0x2C, 0x55};
	CHECK(qr::ec_codewords(data, 10) == expected);
}

TEST_CASE("the number of codewords asked for is the number returned")
{
	const std::vector<std::uint8_t> data(16, 0x42);
	for(const std::size_t count: {7U, 10U, 13U, 15U, 16U, 17U, 18U, 20U, 22U, 24U, 26U, 28U, 30U})
	{
		REQUIRE(qr::ec_codewords(data, count).size() == count);
	}
}

TEST_CASE("all-zero data still produces the right number of codewords")
{
	// Degenerate but reachable: a block of padding. The remainder is zero,
	// and an implementation that returns early on a zero remainder returns
	// too few codewords — which corrupts the interleave downstream, far from
	// the cause.
	CHECK(qr::ec_codewords(std::vector<std::uint8_t>(16, 0), 10).size() == 10);
}
```

- [ ] **Step 2: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R qr_galois
```
Expected: compile failure, `qr/galois.hpp` does not exist.

**On the known-answer vector in Step 1:** it is transcribed from the specification's worked example. If your implementation disagrees with it, do NOT adjust the expected values to match your output — that defeats the whole point of a known-answer test. Check your generator polynomial first. If after real investigation you conclude the vector itself is wrong, say so in your report with your reasoning; do not silently change it.

- [ ] **Step 3: Write the header**

```cpp
#pragma once

#include <cstdint>
#include <vector>

namespace qr
{
	// GF(256) with the QR standard's primitive polynomial x^8+x^4+x^3+x^2+1
	// (0x11D). Everything here is derived at first use, not transcribed:
	// a typed-in 256-entry table is 256 chances to make a silent error, and
	// the loop that generates it is four lines.
	std::uint8_t gf_multiply(std::uint8_t a, std::uint8_t b);

	// Reed-Solomon error-correction codewords for one block of data.
	//
	// `ec_count` comes from the version/EC-level tables in encoder.hpp — it
	// is not derivable from the data length. The generator polynomial for
	// that degree is computed here rather than stored.
	std::vector<std::uint8_t> ec_codewords(const std::vector<std::uint8_t>& data, std::size_t ec_count);
} // namespace qr
```

- [ ] **Step 4: Write the implementation**

```cpp
#include "qr/galois.hpp"

#include <array>

namespace qr
{
	namespace
	{
		struct tables
		{
			std::array<std::uint8_t, 256> exp{};
			std::array<std::uint8_t, 256> log{};

			tables()
			{
				int x = 1;
				for(int i = 0; i < 255; ++i)
				{
					exp[static_cast<std::size_t>(i)]                       = static_cast<std::uint8_t>(x);
					log[static_cast<std::size_t>(x)]                       = static_cast<std::uint8_t>(i);
					x <<= 1;
					if(x & 0x100)
					{
						x ^= 0x11D;
					}
				}
				// exp is indexed by a sum of two logs, each at most 254, so
				// the caller can reach 508 — reduced mod 255 before lookup.
				exp[255] = exp[0];
			}
		};

		const tables& field()
		{
			static const tables t;
			return t;
		}

		// The generator polynomial for `degree` EC codewords, as coefficients
		// highest-power-first. Built by multiplying (x - a^i) for i in
		// [0, degree), which is why no polynomial is stored anywhere.
		std::vector<std::uint8_t> generator(std::size_t degree)
		{
			std::vector<std::uint8_t> g{1};
			for(std::size_t i = 0; i < degree; ++i)
			{
				const auto root = field().exp[i % 255];
				std::vector<std::uint8_t> next(g.size() + 1, 0);
				for(std::size_t j = 0; j < g.size(); ++j)
				{
					next[j] = static_cast<std::uint8_t>(next[j] ^ g[j]);
					next[j + 1] = static_cast<std::uint8_t>(next[j + 1] ^ gf_multiply(g[j], root));
				}
				g = std::move(next);
			}
			return g;
		}
	} // namespace

	std::uint8_t gf_multiply(std::uint8_t a, std::uint8_t b)
	{
		if(a == 0 || b == 0)
		{
			return 0;
		}
		const auto sum = static_cast<std::size_t>(field().log[a]) + static_cast<std::size_t>(field().log[b]);
		return field().exp[sum % 255];
	}

	std::vector<std::uint8_t> ec_codewords(const std::vector<std::uint8_t>& data, std::size_t ec_count)
	{
		const auto g = generator(ec_count);

		// Polynomial division: the remainder IS the error-correction block.
		// The working buffer is the data followed by ec_count zeroes, which
		// is what shifts the message up by the generator's degree.
		std::vector<std::uint8_t> work = data;
		work.resize(data.size() + ec_count, 0);

		for(std::size_t i = 0; i < data.size(); ++i)
		{
			const auto lead = work[i];
			if(lead == 0)
			{
				continue;
			}
			for(std::size_t j = 0; j < g.size(); ++j)
			{
				work[i + j] = static_cast<std::uint8_t>(work[i + j] ^ gf_multiply(g[j], lead));
			}
		}

		return std::vector<std::uint8_t>(work.begin() + static_cast<std::ptrdiff_t>(data.size()), work.end());
	}
} // namespace qr
```

- [ ] **Step 5: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build -R qr_galois
```

- [ ] **Step 6: Register the test target**

In `tests/CMakeLists.txt`, copy the `test_reset_mail` block's shape (a comment saying what the target proves, `add_executable`, `target_include_directories`, `target_link_libraries`, `catch_discover_tests`). This target does NOT need `Wt::Wt` — `galois.cpp` includes nothing from Wt. Link only `Catch2::Catch2WithMain` and confirm it builds that way; if the file's convention makes that awkward, follow the convention and say so in your report.

- [ ] **Step 7: Break the code**

Change the reduction constant `0x11D` to `0x11B` (the AES field polynomial — a real and easy mistake). Rebuild.
Expected: the known-answer vector test FAILS. The commutativity and inverse tests still pass, which is the point: they check field *structure*, and only the known-answer vector checks the *right* field.

Restore, **`touch src/qr/galois.cpp`**, rebuild, confirm green.

- [ ] **Step 8: Commit**

```bash
git add src/qr/galois.hpp src/qr/galois.cpp tests/test_qr_galois.cpp tests/CMakeLists.txt
git commit -m "feat(qr): GF(256) arithmetic and Reed-Solomon codewords"
```

---

### Task 2: Byte-mode encoding, version selection, and refusal

**Files:**
- Create: `src/qr/encoder.hpp`, `src/qr/encoder.cpp`
- Create: `tests/test_qr_encoder.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `qr::ec_codewords(data, ec_count)` from Task 1.
- Produces:
  ```cpp
  namespace qr {
      enum class encode_error { too_long };

      struct symbol_data {
          int                       version{0};   // 1..10
          std::vector<std::uint8_t> codewords;    // interleaved data + EC
      };

      std::expected<symbol_data, encode_error> encode(const std::string& text);
  }
  ```

- [ ] **Step 1: Read how this project reports refusals**

Read `src/tasks/task_db.hpp`'s use of `std::expected<T, task_error>` and `src/auth/user_db.hpp`'s `std::expected<std::string, admin_error>`. Match that idiom — this project uses `std::expected` with a small enum, not exceptions and not sentinel values.

- [ ] **Step 2: Write the failing tests**

Create `tests/test_qr_encoder.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "qr/encoder.hpp"

TEST_CASE("the real claim URL picks version 6")
{
	// 100 characters: "https://" + host + "/claim/" + a 64-character hex
	// token. Version 5-M holds 84 bytes and version 6-M holds 106, so this
	// is the one that fits. If this ever changes, the QR gets bigger and
	// still works — but the test says out loud what the live input is.
	const std::string url = "https://northtownrobotics.com/claim/" + std::string(64, 'a');
	REQUIRE(url.size() == 100);

	const auto encoded = qr::encode(url);
	REQUIRE(encoded.has_value());
	CHECK(encoded->version == 6);
}

TEST_CASE("a short string picks the smallest version that fits")
{
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	CHECK(encoded->version == 1);
}

TEST_CASE("the codeword count matches the version's total")
{
	// Data plus error correction must exactly fill the symbol. A short
	// count means the padding or the interleave is wrong, and the failure
	// would otherwise surface as an unscannable code with no clue why.
	struct expectation { std::string text; int version; std::size_t total; };
	const expectation cases[]{
	  {std::string(10, 'x'), 1, 26},   {std::string(20, 'x'), 2, 44},
	  {std::string(40, 'x'), 3, 70},   {std::string(60, 'x'), 4, 100},
	  {std::string(80, 'x'), 5, 134},  {std::string(100, 'x'), 6, 172},
	  {std::string(120, 'x'), 7, 196}, {std::string(150, 'x'), 8, 242},
	  {std::string(175, 'x'), 9, 292}, {std::string(210, 'x'), 10, 346},
	};
	for(const auto& c: cases)
	{
		const auto encoded = qr::encode(c.text);
		REQUIRE(encoded.has_value());
		CHECK(encoded->version == c.version);
		CHECK(encoded->codewords.size() == c.total);
	}
}

TEST_CASE("exactly at version 10's capacity still encodes")
{
	// 213 bytes is the last input that fits. The boundary matters: an
	// off-by-one here refuses a legitimate URL.
	const auto encoded = qr::encode(std::string(213, 'x'));
	REQUIRE(encoded.has_value());
	CHECK(encoded->version == 10);
}

TEST_CASE("one byte past capacity is REFUSED, not silently grown")
{
	// The property the whole design rests on. A truncated URL still scans —
	// into a broken link — and that failure lands on a student holding a
	// phone, far from anyone who could diagnose it.
	const auto encoded = qr::encode(std::string(214, 'x'));
	REQUIRE_FALSE(encoded.has_value());
	CHECK(encoded.error() == qr::encode_error::too_long);
}

TEST_CASE("an empty string encodes rather than refusing")
{
	// Degenerate but not an error: byte mode with a length of zero is a
	// valid symbol. Refusing it would be a surprise for a caller that has
	// not checked, and there is no caller-visible reason to.
	CHECK(qr::encode("").has_value());
}

TEST_CASE("the first codewords carry the mode indicator and length")
{
	// Byte mode is 0100, and for versions 1-9 the character count is 8 bits.
	// So "hi" begins 0100 0000 0010 0110 1000 ... — 0x40, 0x26, 0x86...
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	REQUIRE(encoded->codewords.size() >= 3);
	CHECK(encoded->codewords[0] == 0x40);
	CHECK(encoded->codewords[1] == 0x26);
	CHECK(encoded->codewords[2] == 0x86);
}

TEST_CASE("padding alternates the two specified pad bytes")
{
	// After the terminator, the remaining data codewords are 0xEC and 0x11
	// alternating. A single repeated pad byte produces a symbol that still
	// decodes, so only a direct assertion catches it.
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	// Version 1-M: 16 data codewords, of which "hi" uses 4 (mode+len+2 chars,
	// spilling into a 4th). The rest alternate starting at 0xEC.
	CHECK(encoded->codewords[4] == 0xEC);
	CHECK(encoded->codewords[5] == 0x11);
	CHECK(encoded->codewords[6] == 0xEC);
}
```

- [ ] **Step 3: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R qr_encoder
```
Expected: compile failure.

- [ ] **Step 4: Write the header, with the tables**

```cpp
#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace qr
{
	// Versions 1-10 at error-correction level M, byte mode. Deliberately not
	// all 40 versions and not all four EC levels: this encoder has one
	// caller, and every extra row is table data with no test behind it.
	inline constexpr int min_version = 1;
	inline constexpr int max_version = 10;

	enum class encode_error
	{
		// The only way to fail. Never truncate and never grow past
		// max_version instead: a truncated URL still scans, into a broken
		// link, and the person holding the phone cannot tell.
		too_long,
	};

	struct symbol_data
	{
		int                       version{0};
		std::vector<std::uint8_t> codewords; // data and EC, interleaved
	};

	// Modules per side for a version: 17 + 4v.
	constexpr int modules_for(int version) { return 17 + 4 * version; }

	std::expected<symbol_data, encode_error> encode(const std::string& text);
} // namespace qr
```

And in `encoder.cpp`, the tables. **Verify each row against a published QR reference before trusting it** — these are transcribed, and a wrong row produces a symbol that fails only at the decoder:

```cpp
	namespace
	{
		struct version_spec
		{
			int         total_codewords;   // data + EC
			int         ec_per_block;
			int         group1_blocks;
			int         group1_data_cw;
			int         group2_blocks;     // 0 when there is no second group
			int         group2_data_cw;
		};

		// Index 0 is version 1. Error-correction level M throughout.
		constexpr version_spec specs[]{
		  {26, 10, 1, 16, 0, 0},    // v1   data capacity 16 bytes -> 14 usable
		  {44, 16, 1, 28, 0, 0},    // v2                          -> 26
		  {70, 26, 1, 44, 0, 0},    // v3                          -> 42
		  {100, 18, 2, 32, 0, 0},   // v4                          -> 62
		  {134, 24, 2, 43, 0, 0},   // v5                          -> 84
		  {172, 16, 4, 27, 0, 0},   // v6                          -> 106
		  {196, 18, 4, 31, 0, 0},   // v7                          -> 122
		  {242, 22, 2, 38, 2, 39},  // v8                          -> 152
		  {292, 22, 3, 36, 2, 37},  // v9                          -> 180
		  {346, 26, 4, 43, 1, 44},  // v10                         -> 213
		};
	}
```

The "usable bytes" in each comment is the data capacity minus the 2 bytes the mode indicator and 8-bit character count consume — that is what the capacity check compares against. **Derive it in code from the spec rather than typing it separately**, so the two can never disagree.

- [ ] **Step 5: Write the implementation**

The stages, in order:

1. **Pick the version.** The smallest `v` in 1–10 whose data capacity (sum of group data codewords) is at least `2 + text.size()`. None → `std::unexpected{encode_error::too_long}`.
2. **Build the bit stream.** Mode indicator `0100` (4 bits), character count (8 bits for versions 1–9, **16 bits for version 10 and above** — this is a real discontinuity in the standard and the easiest thing here to get wrong), then each byte, 8 bits.
3. **Terminate and pad.** Up to four `0` bits, then zero-pad to a byte boundary, then alternate `0xEC`, `0x11` until the data capacity is full.
4. **Split into blocks** per the version's group structure, compute `ec_codewords(block, ec_per_block)` for each.
5. **Interleave.** Data codewords first — take index 0 of every block, then index 1 of every block, and so on, skipping blocks that are shorter — then EC codewords the same way. The result is `total_codewords` long.

Assert (with a real check, not a comment) that the final vector's size equals `spec.total_codewords`, and return `too_long` is NOT the right answer if it does not — that would be a bug in this function, so let it fail loudly in tests rather than reporting a caller error.

- [ ] **Step 6: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 7: Break the code**

Change the capacity check from `>= 2 + text.size()` to `>= text.size()`. Rebuild.
Expected: "one byte past capacity is REFUSED" FAILS — a 214-byte input is accepted and produces a symbol that cannot hold it.

Restore, **`touch src/qr/encoder.cpp`**, rebuild, confirm green.

- [ ] **Step 8: Commit**

```bash
git add src/qr/encoder.hpp src/qr/encoder.cpp tests/test_qr_encoder.cpp tests/CMakeLists.txt
git commit -m "feat(qr): byte-mode encoding, version selection, and refusal"
```

---

### Task 3: The module matrix — function patterns and data placement

**Files:**
- Create: `src/qr/matrix.hpp`, `src/qr/matrix.cpp`
- Create: `tests/test_qr_matrix.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `qr::symbol_data`, `qr::modules_for(version)` from Task 2.
- Produces:
  ```cpp
  namespace qr {
      class matrix {
      public:
          explicit matrix(int version);
          int  size() const;
          bool dark(int row, int col) const;
          bool reserved(int row, int col) const;   // a function-pattern module
          void set(int row, int col, bool value);
      };
      matrix place(const symbol_data& data);  // patterns + data, UNMASKED
  }
  ```

- [ ] **Step 1: Write the failing tests**

Create `tests/test_qr_matrix.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include "qr/encoder.hpp"
#include "qr/matrix.hpp"

namespace
{
	qr::matrix placed(const std::string& text)
	{
		const auto encoded = qr::encode(text);
		REQUIRE(encoded.has_value());
		return qr::place(*encoded);
	}
} // namespace

TEST_CASE("the matrix is the right size for its version")
{
	CHECK(placed("hi").size() == 21);                        // version 1
	CHECK(placed(std::string(100, 'x')).size() == 41);       // version 6
}

TEST_CASE("the three finder patterns are where they must be")
{
	// A 7x7 concentric square in three corners — dark ring, light ring, dark
	// 3x3 core. Every decoder locates the symbol by these first, so an error
	// here means nothing scans at all.
	const auto m = placed("hi");
	const int  n = m.size();
	for(const auto& origin: {std::pair{0, 0}, std::pair{0, n - 7}, std::pair{n - 7, 0}})
	{
		const auto [r0, c0] = origin;
		CHECK(m.dark(r0 + 0, c0 + 0));
		CHECK(m.dark(r0 + 6, c0 + 6));
		CHECK_FALSE(m.dark(r0 + 1, c0 + 1)); // the light ring
		CHECK(m.dark(r0 + 3, c0 + 3));       // the dark core
	}
}

TEST_CASE("the fourth corner has no finder pattern")
{
	// The absence is what tells a decoder the symbol's orientation.
	const auto m = placed("hi");
	const int  n = m.size();
	CHECK_FALSE(m.dark(n - 1, n - 1));
}

TEST_CASE("the timing patterns alternate")
{
	// Row 6 and column 6, between the finders: dark at even coordinates.
	const auto m = placed("hi");
	for(int i = 8; i < m.size() - 8; ++i)
	{
		CHECK(m.dark(6, i) == (i % 2 == 0));
		CHECK(m.dark(i, 6) == (i % 2 == 0));
	}
}

TEST_CASE("the dark module is set")
{
	// One module, always dark, at (4v+9, 8). Easy to forget entirely; the
	// symbol still looks right to a human and fails at the decoder.
	const auto m = placed("hi");
	CHECK(m.dark(4 * 1 + 9, 8));
}

TEST_CASE("version 1 has no alignment pattern and version 2 has one")
{
	// Version 1 is the only one without. An implementation that places one
	// anyway overwrites data.
	CHECK(placed("hi").size() == 21);
	const auto m2 = placed(std::string(20, 'x'));
	REQUIRE(m2.size() == 25);
	// Version 2's single alignment pattern is centred at (18, 18): a 5x5
	// concentric square.
	CHECK(m2.dark(18, 18));
	CHECK_FALSE(m2.dark(17, 18));
	CHECK(m2.dark(16, 18));
}

TEST_CASE("every function-pattern module is marked reserved")
{
	// The data placement walk skips reserved modules. If a module is drawn
	// but not reserved, data overwrites it; if reserved but not drawn, a
	// data bit goes missing. Both fail only at the decoder.
	const auto m = placed("hi");
	CHECK(m.reserved(0, 0));       // finder
	CHECK(m.reserved(6, 10));      // timing
	CHECK(m.reserved(8, 0));       // format information
	CHECK_FALSE(m.reserved(10, 10));
}

TEST_CASE("every non-reserved module has been written")
{
	// The zigzag walk must consume exactly the available modules. This
	// catches a walk that terminates early — which leaves a block of the
	// symbol at its initialised value and decodes to garbage.
	const auto m = placed(std::string(100, 'x'));
	int unwritten = 0;
	for(int r = 0; r < m.size(); ++r)
	{
		for(int c = 0; c < m.size(); ++c)
		{
			if(!m.reserved(r, c) && !m.written(r, c))
			{
				++unwritten;
			}
		}
	}
	CHECK(unwritten == 0);
}
```

Note the last test needs a `written(row, col)` accessor. Add it to the class — it exists for exactly this assertion, and a walk that silently stops early is otherwise invisible until a decoder rejects the whole symbol.

- [ ] **Step 2: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R qr_matrix
```

- [ ] **Step 3: Implement, in this order**

1. **Finder patterns** at (0,0), (0,n-7), (n-7,0), plus their one-module light separators.
2. **Alignment patterns.** Centres come from this table, indexed by version; the pattern is skipped wherever it would overlap a finder:
   ```cpp
   // Version 1 has none. Every other row lists the row/column centres, and
   // an alignment pattern is placed at every pairwise combination EXCEPT
   // the three that collide with the finder patterns.
   constexpr int alignment_centres[][3]{
     {},              // v1 - none
     {6, 18},         // v2
     {6, 22},         // v3
     {6, 26},         // v4
     {6, 30},         // v5
     {6, 34},         // v6
     {6, 22, 38},     // v7
     {6, 24, 42},     // v8
     {6, 26, 46},     // v9
     {6, 28, 50},     // v10
   };
   ```
   **Verify this table against a published reference before trusting it.**
3. **Timing patterns** on row 6 and column 6, alternating, dark at even coordinates.
4. **The dark module** at (4·version + 9, 8).
5. **Reserve the format-information areas** — around the top-left finder and split between the other two. Reserve them now; Task 4 writes the bits, because their value depends on the mask.
6. **Data placement.** Two-module-wide columns, right to left, skipping column 6 entirely (it is the timing pattern). Within each column pair, upward then downward alternately, right module before left, skipping every reserved module.

- [ ] **Step 4: Run and watch them pass**

- [ ] **Step 5: Break the code**

Remove the `if(col == 6) --col;` skip from the data-placement walk (or whatever form it takes in your implementation). Rebuild.
Expected: "every non-reserved module has been written" FAILS — the walk runs out of alignment and leaves modules untouched.

Restore, **`touch src/qr/matrix.cpp`**, rebuild, confirm green.

- [ ] **Step 6: Commit**

```bash
git add src/qr/matrix.hpp src/qr/matrix.cpp tests/test_qr_matrix.cpp tests/CMakeLists.txt
git commit -m "feat(qr): function patterns and the data placement walk"
```

---

### Task 4: Masking, penalty scoring, and format information

**This is the task most likely to produce a wrong result that still looks right.** A bad mask choice still scans in good conditions; a bad format-information calculation fails everywhere. Test each penalty rule in isolation.

**Files:**
- Modify: `src/qr/matrix.hpp`, `src/qr/matrix.cpp`
- Modify: `tests/test_qr_matrix.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace qr {
      // The eight masks, by their standard numbering.
      bool mask_applies(int mask, int row, int col);
      // The four penalty rules, separately testable.
      int penalty_adjacent(const matrix& m);   // rule 1, N1 = 3
      int penalty_blocks(const matrix& m);     // rule 2, N2 = 3
      int penalty_finderlike(const matrix& m); // rule 3, N3 = 40
      int penalty_balance(const matrix& m);    // rule 4, N4 = 10
      // Applies each mask, scores it, keeps the best; writes format info.
      matrix finalize(const symbol_data& data);
  }
  ```

- [ ] **Step 1: Write the failing tests, one per rule**

```cpp
TEST_CASE("mask 0 is the checkerboard")
{
	CHECK(qr::mask_applies(0, 0, 0));
	CHECK_FALSE(qr::mask_applies(0, 0, 1));
	CHECK(qr::mask_applies(0, 1, 1));
}

TEST_CASE("each mask formula matches the standard")
{
	// (row + col) % 2, row % 2, col % 3, (row + col) % 3,
	// (row/2 + col/3) % 2, (r*c)%2 + (r*c)%3, ((r*c)%2 + (r*c)%3) % 2,
	// ((r+c)%2 + (r*c)%3) % 2 — all "== 0" means the module flips.
	for(int r = 0; r < 20; ++r)
	{
		for(int c = 0; c < 20; ++c)
		{
			CHECK(qr::mask_applies(0, r, c) == ((r + c) % 2 == 0));
			CHECK(qr::mask_applies(1, r, c) == (r % 2 == 0));
			CHECK(qr::mask_applies(2, r, c) == (c % 3 == 0));
			CHECK(qr::mask_applies(3, r, c) == ((r + c) % 3 == 0));
			CHECK(qr::mask_applies(4, r, c) == ((r / 2 + c / 3) % 2 == 0));
			CHECK(qr::mask_applies(5, r, c) == ((r * c) % 2 + (r * c) % 3 == 0));
			CHECK(qr::mask_applies(6, r, c) == (((r * c) % 2 + (r * c) % 3) % 2 == 0));
			CHECK(qr::mask_applies(7, r, c) == (((r + c) % 2 + (r * c) % 3) % 2 == 0));
		}
	}
}

TEST_CASE("penalty rule 1 scores runs of five or more")
{
	// Five in a row scores 3; each module beyond that adds 1. A blank
	// matrix is all-light, so every row and column is one long run.
	qr::matrix m{1};
	const int  n = m.size(); // 21
	// 21 rows + 21 columns, each a run of 21: 3 + (21 - 5) = 19 each.
	CHECK(qr::penalty_adjacent(m) == 2 * n * (3 + (n - 5)));
}

TEST_CASE("penalty rule 2 scores every 2x2 block of one colour")
{
	// An all-light 21x21 has 20*20 such blocks, at 3 apiece.
	qr::matrix m{1};
	CHECK(qr::penalty_blocks(m) == 20 * 20 * 3);
}

TEST_CASE("penalty rule 3 scores the finder-like pattern")
{
	// 1011101 preceded or followed by four light modules, in a row or a
	// column, scores 40 — it is the sequence a decoder mistakes for a
	// finder. Build one row containing exactly one occurrence.
	qr::matrix m{1};
	const bool pattern[]{true, false, true, true, true, false, true,
	                      false, false, false, false};
	for(int i = 0; i < 11; ++i)
	{
		m.set(10, i, pattern[i]);
	}
	CHECK(qr::penalty_finderlike(m) == 40);
}

TEST_CASE("penalty rule 4 scores the dark/light imbalance")
{
	// All light is 0% dark, 50 percentage points off, which is ten steps of
	// five: 10 * 10 = 100.
	qr::matrix m{1};
	CHECK(qr::penalty_balance(m) == 100);
}

TEST_CASE("rule 4 scores a balanced matrix at zero")
{
	// Exactly half dark scores nothing. Without this, a rule that always
	// returns 100 passes the test above.
	qr::matrix m{1};
	int set_dark = (m.size() * m.size()) / 2;
	for(int r = 0; r < m.size() && set_dark > 0; ++r)
	{
		for(int c = 0; c < m.size() && set_dark > 0; ++c)
		{
			m.set(r, c, true);
			--set_dark;
		}
	}
	CHECK(qr::penalty_balance(m) == 0);
}

TEST_CASE("finalize picks a mask and records which one in the format bits")
{
	// The format information encodes the EC level and the mask, twice, with
	// a BCH code. A symbol whose format bits name a different mask than the
	// one applied decodes to noise everywhere — this is the single most
	// damaging thing that can go wrong in this task.
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	const auto m = qr::finalize(*encoded);
	// The two copies of the format information must agree.
	for(int i = 0; i < 15; ++i)
	{
		INFO("format bit " << i);
		CHECK(qr::format_bit_primary(m, i) == qr::format_bit_secondary(m, i));
	}
}
```

The last test needs `format_bit_primary` / `format_bit_secondary` accessors that read the two placements. Add them — the whole point is that the two copies are written from one computed value, and an assertion that they agree catches a placement error in either.

- [ ] **Step 2: Run and watch them fail**

- [ ] **Step 3: Implement**

- The eight mask formulas, exactly as the test above spells them out.
- The four penalty rules with weights N1=3, N2=3, N3=40, N4=10.
- `finalize`: for each of the eight masks, copy the placed matrix, apply the mask to every **non-reserved** module, write that mask's format information, score it, and keep the lowest score. Ties go to the lower mask number.
- **Format information: compute it, do not transcribe it.** 5 data bits (2 for EC level M = `00`, 3 for the mask), extended by a BCH(15,5) code with generator `0b10100110111`, then XOR'd with `0b101010000010010`. Write the 15 bits into both reserved areas.

- [ ] **Step 4: Run and watch them pass**

- [ ] **Step 5: Break the code, four times — one per rule**

The point of separate rules is separate mutations. For each, rebuild, confirm the named test fails, then restore and **`touch`** before the next:

1. Change rule 1's threshold from 5 to 6 → "penalty rule 1" fails.
2. Change rule 2's weight from 3 to 2 → "penalty rule 2" fails.
3. Change rule 3's weight from 40 to 4 → "penalty rule 3" fails.
4. Change rule 4's step from 5 to 10 → "penalty rule 4" fails.

Then one more: make `finalize` write the format bits for mask 0 regardless of which mask it applied.
Expected: this is the dangerous one. If **no test fails**, the format-agreement test is not doing its job — say so in your report, and add an assertion that the format bits decode back to the mask actually used.

- [ ] **Step 6: Commit**

```bash
git add src/qr/matrix.hpp src/qr/matrix.cpp tests/test_qr_matrix.cpp
git commit -m "feat(qr): masking, penalty scoring, and format information"
```

---

### Task 5: SVG rendering and the public entry point

**Files:**
- Create: `src/qr/svg.hpp`, `src/qr/svg.cpp`, `src/qr/qr.hpp`
- Create: `tests/test_qr_svg.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  ```cpp
  namespace qr {
      // The one call the UI makes.
      std::expected<std::string, encode_error> svg_for(const std::string& text,
                                                        const std::string& aria_label);
  }
  ```

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("the SVG carries an accessible name")
{
	const auto svg = qr::svg_for("https://example.org/claim/abc", "QR code for this claim link");
	REQUIRE(svg.has_value());
	CHECK(svg->find("role=\"img\"") != std::string::npos);
	CHECK(svg->find("aria-label=\"QR code for this claim link\"") != std::string::npos);
}

TEST_CASE("a refused input does not produce an SVG")
{
	// The refusal propagates. Rendering an empty or partial SVG here would
	// put an unscannable code on screen with nothing saying so.
	const auto svg = qr::svg_for(std::string(214, 'x'), "irrelevant");
	REQUIRE_FALSE(svg.has_value());
	CHECK(svg.error() == qr::encode_error::too_long);
}

TEST_CASE("the viewBox includes the quiet zone")
{
	// Four modules of margin on every side. Without it many scanners simply
	// will not lock on, and the failure looks like a bad camera rather than
	// a bad SVG.
	const auto svg = qr::svg_for("hi", "x");
	REQUIRE(svg.has_value());
	// Version 1 is 21 modules, plus 4 each side = 29.
	CHECK(svg->find("viewBox=\"0 0 29 29\"") != std::string::npos);
}

TEST_CASE("an aria label with a quote cannot break out of the attribute")
{
	// The label is passed by the caller. Today's caller passes a constant,
	// but an attribute built by string concatenation is exactly where the
	// next one introduces an injection.
	const auto svg = qr::svg_for("hi", "a \" onload=\"alert(1)");
	REQUIRE(svg.has_value());
	CHECK(svg->find("onload=") == std::string::npos);
}

TEST_CASE("the rendered module count matches the matrix")
{
	// Count <rect> elements against the matrix's dark modules, so a
	// renderer that drops the last row is caught here rather than by a
	// scanner.
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	const auto m = qr::finalize(*encoded);
	int dark = 0;
	for(int r = 0; r < m.size(); ++r)
	{
		for(int c = 0; c < m.size(); ++c)
		{
			dark += m.dark(r, c) ? 1 : 0;
		}
	}
	const auto svg = qr::svg_for("hi", "x");
	REQUIRE(svg.has_value());
	std::size_t rects = 0;
	for(std::size_t at = svg->find("<rect"); at != std::string::npos; at = svg->find("<rect", at + 1))
	{
		++rects;
	}
	// One background rect plus one per dark module.
	CHECK(rects == static_cast<std::size_t>(dark) + 1);
}
```

- [ ] **Step 2: Run and watch them fail**

- [ ] **Step 3: Implement**

Render at a `viewBox` in module units (so CSS controls the on-screen size), a white background rect covering the quiet zone, and one black `<rect width="1" height="1">` per dark module. Escape the aria label: `&`, `<`, `>`, `"` at minimum.

**Colours are literal black on white, not theme tokens.** A QR code depends on contrast between the modules and the background; inheriting a dark-mode palette would produce an inverted code that many scanners reject.

- [ ] **Step 4: Run and watch them pass**

- [ ] **Step 5: Break the code**

Remove the quiet-zone margin from the `viewBox` (make it `0 0 21 21`). Rebuild.
Expected: "the viewBox includes the quiet zone" FAILS.

Restore, **`touch src/qr/svg.cpp`**, rebuild, confirm green.

- [ ] **Step 6: Commit**

```bash
git add src/qr/svg.hpp src/qr/svg.cpp src/qr/qr.hpp tests/test_qr_svg.cpp tests/CMakeLists.txt
git commit -m "feat(qr): render a symbol as inline SVG"
```

---

### Task 6: The mint result shows the QR

**Files:**
- Modify: `src/widgets/user_admin_widget.hpp`, `src/widgets/user_admin_widget.cpp`
- Modify: `src/widgets/members_section.cpp:555`
- Test: `tests/test_user_admin_widget.cpp` (find the existing file for this widget)

**Interfaces:**
- Consumes: `qr::svg_for(text, aria_label)` from Task 5.
- Produces: `make_user_admin_widget(users, session, site_url)`.

- [ ] **Step 1: Read the existing mint result**

Read `src/widgets/user_admin_widget.cpp` around lines 100–140 — `m_last_claim_path`, the `report()` call, and the `claim-link` text block. Note that `m_last_claim_path` is a **path**, not a URL, and that the existing text asks the coach to give it out.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("the claim link is shown as an absolute URL", "[user_admin]")
{
	// It used to be a bare path, which expected the coach to know the host.
	// The QR needs an absolute URL anyway, and the text should say the same
	// thing the QR encodes.
	mint_a_claim_link(widget);
	CHECK(claim_link_text(widget).find("https://northtownrobotics.com/claim/") != std::string::npos);
}

TEST_CASE("a QR code is rendered beside the claim link", "[user_admin]")
{
	mint_a_claim_link(widget);
	REQUIRE(find_by_id(widget, "claim-qr") != nullptr);
}

TEST_CASE("the QR encodes exactly the URL the link text shows", "[user_admin]")
{
	// The property that matters: a coach reads one thing and a phone opens
	// another only if these disagree.
	mint_a_claim_link(widget);
	const auto shown = claim_url_from_link_text(widget);
	const auto expected_svg = qr::svg_for(shown, "QR code for this claim link");
	REQUIRE(expected_svg.has_value());
	CHECK(qr_svg_markup(widget) == *expected_svg);
}

TEST_CASE("no QR is shown when there is no claim link", "[user_admin]")
{
	// The panel renders on every visit to /admin; the QR only after a mint.
	CHECK(find_by_id(widget, "claim-qr") == nullptr);
}

TEST_CASE("the QR disappears once the panel rebuilds", "[user_admin]")
{
	// Same lifetime as the link text it sits beside — the "shown once"
	// promise has to cover both or it is not true.
	mint_a_claim_link(widget);
	REQUIRE(find_by_id(widget, "claim-qr") != nullptr);
	rebuild(widget);
	CHECK(find_by_id(widget, "claim-qr") == nullptr);
}

TEST_CASE("the link text comes before the QR in the DOM", "[user_admin]")
{
	// The accessible path is first. A QR that precedes it makes a screen
	// reader announce an image before the thing it duplicates.
	mint_a_claim_link(widget);
	CHECK(index_of(widget, "claim-link") < index_of(widget, "claim-qr"));
}
```

Helper names are indicative — **use the existing test file's own helpers**, and extend the fixture rather than weakening an assertion if one is missing.

- [ ] **Step 3: Run and watch them fail**

- [ ] **Step 4: Implement**

1. `user_admin_widget` takes `const std::string& site_url`, stores it, and `make_user_admin_widget` gains the parameter. Update the single call site, `src/widgets/members_section.cpp:555`, to pass `m_site_url` — it already has it.
2. Build the absolute URL once: `m_site_url + m_last_claim_path`. Use it for both the link text and the QR, from one variable, so they cannot drift.
3. After the existing link text, add a container with id `claim-qr` holding the SVG via a `Wt::WText` with `Wt::TextFormat::UnsafeXHTML` (the SVG is ours and its only variable part is escaped in Task 5 — say so in a comment), plus a visible caption saying what it is.
4. **If `svg_for` returns an error**, render no QR and leave the link text alone. Do not report an error to the coach: the link works, and a message about a QR failing would be noise about a feature they may not have wanted.

- [ ] **Step 5: Run and watch them pass**

- [ ] **Step 6: Run the accessibility suite**

```
cd e2e && npm test
```
`/admin` is in the axe sweep with zero exclusions.

- [ ] **Step 7: Break the code**

Change the QR's input from the absolute URL to `m_last_claim_path`. Rebuild.
Expected: "the QR encodes exactly the URL the link text shows" FAILS.

Restore, **`touch src/widgets/user_admin_widget.cpp`**, rebuild, confirm green.

- [ ] **Step 8: Commit**

```bash
git add src/widgets/user_admin_widget.hpp src/widgets/user_admin_widget.cpp \
        src/widgets/members_section.cpp tests/test_user_admin_widget.cpp
git commit -m "feat(admin): a QR code beside the claim link"
```

---

### Task 7: A real decoder, and the documentation

**Files:**
- Modify: `e2e/specs/admin.spec.ts`
- Modify: `README.md`, `docs/known-issues.md`, `CLAUDE.md`

**Interfaces:** none.

- [ ] **Step 1: Add the decoder round-trip**

This is the gate that matters. Every test so far checks our encoder against our own understanding of the standard; this checks it against something that did not read our code.

In `e2e/specs/admin.spec.ts`, after minting a claim link as a coach: read the rendered SVG, rasterise it to a canvas in the browser, decode it, and assert the decoded text equals the claim URL shown in the link text.

Use `jsQR` (or an equivalent pure-JS decoder) as an **e2e dev dependency only** — it never ships to the site, and the CSP that governs the app does not apply to Playwright's own evaluation context. Add it to `e2e/package.json` under `devDependencies`.

If the decode fails, the failure message must include the decoded text (or "no code found"), because "expected X, got null" is not enough to debug an encoder.

- [ ] **Step 2: Run it**

```
cd e2e && npm install && npm test
```
Expected: all pass, including the new round-trip.

- [ ] **Step 3: Prove the round-trip has teeth**

Change one module in the SVG output — e.g. in `src/qr/svg.cpp`, skip the first dark module. Rebuild the binary, re-run the e2e suite.
Expected: the decode test FAILS. Error correction means one module may not be enough to break it; if the test still passes, corrupt a whole row instead and say in your report how much damage was needed. That number is worth knowing — it is the margin the code has.

Restore, **`touch`**, rebuild, confirm green.

- [ ] **Step 4: Update `README.md`**

In the accounts section, next to the claim-link description: a coach minting a link also gets a QR code the member can scan; the link still works and is still shown; both are shown once. Mention that the link is now an absolute URL.

- [ ] **Step 5: Update `docs/known-issues.md`**

In that file's voice:

- **No QR in email, deliberately.** Part C mails a reset link to the member's own verified address — they are already holding the device. A scannable takeover token in an inbox survives screenshotting and forwarding in a form people scan without reading.
- **No image route, deliberately.** An `/admin/claim-qr/<token>` endpoint would put a full account-takeover token into a URL, and the Caddy layer logs every request path. Inline SVG keeps it on the one screen it was already on.
- **The encoder stops at version 10.** Byte mode, EC level M. A longer input is refused rather than grown; the live claim URL is 100 characters and version 6 holds 106. If the site's host name grows past roughly 113 characters of URL, this refuses — loudly, which is the intent.
- **The QR is rendered black on white regardless of theme**, because a scanner needs the contrast in that polarity.
- What the tests do and do not cover: the unit tests check our encoder against the specification as we read it; only the e2e decoder round-trip checks it against something that did not.

- [ ] **Step 6: Update `CLAUDE.md`**

Add `src/qr/` to the module description, with one line on its scope (byte mode, EC-M, versions 1–10) and the refusal rule.

- [ ] **Step 7: Grep for stale claims**

```bash
grep -rn "claim link" README.md docs/known-issues.md CLAUDE.md
```
Anything describing the claim link as a bare path is now wrong. Verify each claim against the code before rewriting it.

- [ ] **Step 8: Commit**

```bash
git add e2e/ README.md docs/known-issues.md CLAUDE.md
git commit -m "test(qr): decode our own output with somebody else's decoder"
```

---

## Self-Review

**1. Spec coverage.**

| Spec requirement | Task |
|---|---|
| Encoder in `src/qr/`, byte mode, EC-M, versions 1–10 | 1, 2 |
| Refuse rather than truncate or grow | 2 |
| Inline SVG, no route, no file, no `data:` URI | 5, 6 |
| Renders only where the token already renders | 6 |
| Shown once, gone on rebuild | 6 |
| Nothing touches `mail::` | Enforced by absence; recorded in 7 |
| Widget gains `site_url`; link becomes absolute | 6 |
| `role="img"` + `aria-label` + visible caption; link first in DOM | 5, 6 |
| Known-answer vectors at each stage | 1, 2, 3, 4 |
| Mask selection mutation-tested rule by rule | 4 |
| Real decoder round-trip in e2e | 7 |
| Refusal tested, not just capacity | 2 |
| axe on `/admin` | 6 |
| Documentation deliverables | 7 |

No gaps.

**2. Placeholder scan.** No "TBD" or "handle edge cases". Four places deliberately instruct *verify against a reference rather than trusting this plan*: the version-spec table (Task 2), the alignment-centre table (Task 3), the known-answer EC vector (Task 1), and the fixture helper names (Task 6). Each says what to check and what to do if it differs. These are real instructions — transcribed QR tables are exactly where a silent error hides, and I would rather the implementer verify than inherit my transcription.

**3. Type consistency.** `encode_error` is the single error enum across Tasks 2 and 5. `symbol_data{version, codewords}` matches between Tasks 2, 3 and 4. `matrix`'s accessors (`size`, `dark`, `reserved`, `written`, `set`) are consistent across Tasks 3, 4 and 5. `svg_for(text, aria_label)` has the same signature in Tasks 5 and 6.

**Two risks worth stating plainly.**

The known-answer EC vector in Task 1 is transcribed from memory of the specification's worked example. Task 1 tells the implementer not to "fix" the expectation to match their output, and to report if they conclude the vector is wrong. If it is wrong, that task fails loudly and early, which is the right place for it to fail — but it may cost a round.

The format-information mutation in Task 4 Step 5 may reveal that the format-agreement test cannot catch a mask/format mismatch, because both copies are written from the same wrong value. The step says so and asks for a stronger assertion. Treat a "no test failed" result there as a finding, not a pass.
