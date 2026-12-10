#include "auth/google_returns.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

#include "auth/random_token.hpp"
#include "paths.hpp"

namespace auth
{
	namespace
	{
		// What the maps hold in place of a secret: its SHA-256.
		std::string hash_of(std::string_view secret)
		{
			std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
			unsigned int                               length = 0;
			if(EVP_Digest(secret.data(), secret.size(), hash.data(), &length, EVP_sha256(), nullptr) != 1)
			{
				throw std::runtime_error{"auth: EVP_Digest failed for a Google nonce"};
			}
			return to_hex(hash.data(), length);
		}

		// Notices live a minute: long enough for the redirect to land.
		constexpr std::chrono::minutes notice_lifetime{1};
	} // namespace

	std::string landing_for(const tab_return& kept, long long user_id)
	{
		if(kept.user_id != 0 && kept.user_id == user_id && paths::is_return_path(kept.path))
		{
			return kept.path;
		}
		return std::string{paths::members_path};
	}

	bool is_press_handle(std::string_view handle)
	{
		return handle.size() == 16 &&
		       std::ranges::all_of(handle, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
	}

	std::string google_nonce_cookie_name(std::string_view handle, bool secure)
	{
		return std::string{secure ? "__Host-northtown_google_" : "northtown_google_"} + std::string{handle};
	}

	google_returns& google_returns::shared()
	{
		static google_returns returns;
		return returns;
	}

	void google_returns::sweep_locked(clock::time_point now)
	{
		std::erase_if(m_entries, [now](const auto& item) { return now - item.second.started > lifetime; });
		std::erase_if(m_notices, [now](const auto& item) { return now - item.second.started > notice_lifetime; });
	}

	const google_returns::entry* google_returns::find_locked(std::string_view handle, clock::time_point now) const
	{
		if(handle.empty())
		{
			return nullptr;
		}
		const auto found = m_entries.find(handle);
		if(found == m_entries.end() || now - found->second.started > lifetime)
		{
			return nullptr;
		}
		return &found->second;
	}

	google_returns::entry* google_returns::find_locked(std::string_view handle, clock::time_point now)
	{
		return const_cast<entry*>(std::as_const(*this).find_locked(handle, now));
	}

	google_returns::press google_returns::begin(std::string return_url, std::string state_url, std::string browser,
	                                            clock::time_point now)
	{
		press                  made{random_token_hex().substr(0, 16), random_token_hex()};
		const std::scoped_lock held{m_mutex};
		sweep_locked(now);
		m_entries[made.handle] = entry{now,
		                               hash_of(made.nonce),
		                               std::move(return_url),
		                               std::move(state_url),
		                               std::move(browser),
		                               outcome::waiting,
		                               std::nullopt};
		return made;
	}

	google_returns::held_by google_returns::holds_from(std::string_view handle, std::string_view nonce,
	                                                   const std::string* browser, clock::time_point now) const
	{
		if(nonce.empty())
		{
			return held_by::not_held;
		}
		const std::scoped_lock held{m_mutex};
		const auto* const      found = find_locked(handle, now);
		if(found == nullptr || found->nonce_hash != hash_of(nonce))
		{
			return held_by::not_held;
		}
		return found->browser.empty() || (browser != nullptr && *browser == found->browser) ? held_by::ok
		                                                                                    : held_by::other_browser;
	}

	std::optional<std::string> google_returns::handle_for_state(std::string_view  state_url,
	                                                            clock::time_point now) const
	{
		if(state_url.empty())
		{
			return std::nullopt;
		}
		const std::scoped_lock held{m_mutex};
		for(const auto& [handle, item]: m_entries)
		{
			if(item.state_url == state_url && now - item.started <= lifetime)
			{
				return handle;
			}
		}
		return std::nullopt;
	}

	std::optional<std::string> google_returns::come_back(std::string_view handle, std::string_view nonce,
	                                                     outcome how, clock::time_point now)
	{
		if(nonce.empty())
		{
			return std::nullopt;
		}
		const std::scoped_lock held{m_mutex};
		auto* const            found = find_locked(handle, now);
		if(found == nullptr || found->nonce_hash != hash_of(nonce))
		{
			return std::nullopt;
		}
		found->how = how;
		return found->return_url;
	}

	bool google_returns::holds(std::string_view handle, std::string_view nonce, clock::time_point now) const
	{
		if(nonce.empty())
		{
			return false;
		}
		const std::scoped_lock held{m_mutex};
		const auto* const      found = find_locked(handle, now);
		return found != nullptr && found->nonce_hash == hash_of(nonce);
	}

	google_returns::outcome google_returns::outcome_of(std::string_view handle, clock::time_point now) const
	{
		const std::scoped_lock held{m_mutex};
		const auto* const      found = find_locked(handle, now);
		return found == nullptr ? outcome::failed : found->how;
	}

	void google_returns::ready(std::string_view handle, sign_in what, clock::time_point now)
	{
		const std::scoped_lock held{m_mutex};
		if(auto* const found = find_locked(handle, now))
		{
			found->waiting_sign_in = std::move(what);
		}
	}

	std::optional<google_returns::sign_in> google_returns::take(std::string_view handle, std::string_view nonce,
	                                                            clock::time_point now)
	{
		if(nonce.empty())
		{
			return std::nullopt;
		}
		const std::scoped_lock held{m_mutex};
		const auto             found = m_entries.find(handle);
		if(found == m_entries.end() || now - found->second.started > lifetime ||
		   found->second.nonce_hash != hash_of(nonce) || !found->second.waiting_sign_in.has_value())
		{
			return std::nullopt;
		}
		auto taken = std::move(*found->second.waiting_sign_in);
		m_entries.erase(found);
		return taken;
	}

	std::optional<google_returns::sign_in> google_returns::waiting_for(std::string_view  handle,
	                                                                   clock::time_point now) const
	{
		const std::scoped_lock held{m_mutex};
		const auto* const      found = find_locked(handle, now);
		return found == nullptr ? std::nullopt : found->waiting_sign_in;
	}

	void google_returns::forget(std::string_view handle)
	{
		const std::scoped_lock held{m_mutex};
		if(const auto found = m_entries.find(handle); found != m_entries.end())
		{
			m_entries.erase(found);
		}
	}

	std::string google_returns::tell(notice what, tab_return back, clock::time_point now)
	{
		auto                   token = random_token_hex();
		const std::scoped_lock held{m_mutex};
		sweep_locked(now);
		m_notices[hash_of(token)] = told_entry{now, heard{what, std::move(back)}};
		return token;
	}

	std::optional<google_returns::heard> google_returns::told(std::string_view token, clock::time_point now)
	{
		if(token.empty())
		{
			return std::nullopt;
		}
		const std::scoped_lock held{m_mutex};
		const auto             found = m_notices.find(hash_of(token));
		if(found == m_notices.end() || now - found->second.started > notice_lifetime)
		{
			return std::nullopt;
		}
		auto what = std::move(found->second.what);
		m_notices.erase(found);
		return what;
	}
} // namespace auth
