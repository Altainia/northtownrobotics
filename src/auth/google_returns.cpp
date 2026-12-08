#include "auth/google_returns.hpp"

#include <openssl/evp.h>

#include <array>
#include <stdexcept>
#include <utility>

#include "auth/random_token.hpp"

namespace auth
{
	namespace
	{
		// The map's key: the nonce's SHA-256, so the registry never holds the
		// cookie's value itself.
		std::string key_of(std::string_view nonce)
		{
			std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
			unsigned int                               length = 0;
			if(EVP_Digest(nonce.data(), nonce.size(), hash.data(), &length, EVP_sha256(), nullptr) != 1)
			{
				throw std::runtime_error{"auth: EVP_Digest failed for a Google nonce"};
			}
			return to_hex(hash.data(), length);
		}
	} // namespace

	google_returns& google_returns::shared()
	{
		static google_returns returns;
		return returns;
	}

	void google_returns::sweep_locked(clock::time_point now)
	{
		std::erase_if(m_entries, [now](const auto& item) { return now - item.second.started > lifetime; });
	}

	const google_returns::entry* google_returns::find_locked(std::string_view nonce, clock::time_point now) const
	{
		if(nonce.empty())
		{
			return nullptr;
		}
		const auto found = m_entries.find(key_of(nonce));
		if(found == m_entries.end() || now - found->second.started > lifetime)
		{
			return nullptr;
		}
		return &found->second;
	}

	google_returns::entry* google_returns::find_locked(std::string_view nonce, clock::time_point now)
	{
		return const_cast<entry*>(std::as_const(*this).find_locked(nonce, now));
	}

	std::string google_returns::begin(std::string return_url, clock::time_point now)
	{
		auto nonce = random_token_hex();
		const std::scoped_lock held{m_mutex};
		sweep_locked(now);
		m_entries[key_of(nonce)] = entry{now, std::move(return_url), outcome::waiting, std::nullopt};
		return nonce;
	}

	std::optional<std::string> google_returns::come_back(std::string_view nonce, outcome how, clock::time_point now)
	{
		const std::scoped_lock held{m_mutex};
		auto* const            found = find_locked(nonce, now);
		if(found == nullptr)
		{
			return std::nullopt;
		}
		found->how = how;
		return found->return_url;
	}

	google_returns::outcome google_returns::outcome_of(std::string_view nonce, clock::time_point now) const
	{
		const std::scoped_lock held{m_mutex};
		const auto* const      found = find_locked(nonce, now);
		return found == nullptr ? outcome::failed : found->how;
	}

	void google_returns::ready(std::string_view nonce, sign_in what, clock::time_point now)
	{
		const std::scoped_lock held{m_mutex};
		if(auto* const found = find_locked(nonce, now))
		{
			found->waiting_sign_in = std::move(what);
		}
	}

	bool google_returns::is_ready(std::string_view nonce, clock::time_point now) const
	{
		const std::scoped_lock held{m_mutex};
		const auto* const      found = find_locked(nonce, now);
		return found != nullptr && found->waiting_sign_in.has_value();
	}

	std::optional<google_returns::sign_in> google_returns::take(std::string_view nonce, clock::time_point now)
	{
		const std::scoped_lock held{m_mutex};
		if(nonce.empty())
		{
			return std::nullopt;
		}
		const auto found = m_entries.find(key_of(nonce));
		if(found == m_entries.end() || now - found->second.started > lifetime ||
		   !found->second.waiting_sign_in.has_value())
		{
			return std::nullopt;
		}
		auto taken = std::move(*found->second.waiting_sign_in);
		m_entries.erase(found);
		return taken;
	}

	void google_returns::forget(std::string_view nonce)
	{
		if(nonce.empty())
		{
			return;
		}
		const std::scoped_lock held{m_mutex};
		m_entries.erase(key_of(nonce));
	}
} // namespace auth
