#include "draft_db.hpp"

#include <Wt/Dbo/Transaction.h>

#include <iostream>
#include <memory>

#include "db/immediate_transaction.hpp"
#include "content/section_types.hpp"
#include "db/open.hpp"

namespace admin
{
	namespace
	{
		std::optional<draft_entry> to_entry(const Wt::Dbo::ptr<draft_record>& row)
		{
			const auto kind = entity_kind_from_string(row->entity_kind_name);
			if(!kind)
			{
				std::cerr << "draft_db: skipping draft " << row.id() << " with unrecognized entity_kind '"
				          << row->entity_kind_name << "'\n";
				return std::nullopt;
			}

			draft_entry e;
			e.id                         = row.id();
			e.kind                       = *kind;
			e.entity_id                  = row->entity_id;
			e.payload.snapshot_json      = row->snapshot_json;
			e.payload.placements         = placements_from_json(row->placements_json);
			e.payload.album_changes      = album_changes_from_json(row->album_changes_json);
			e.based_on_revision          = row->based_on_revision;
			e.created_by                 = row->created_by;
			e.created_at                 = row->created_at;
			e.saved_by                   = row->saved_by;
			e.saved_at                   = row->saved_at;
			e.version                    = row->version;
			return e;
		}
	} // namespace

	draft_db::draft_db(const std::string& db_path)
	{
		auto conn = std::make_unique<db::immediate_sqlite3>(db_path);
		m_conn    = conn.get();
		db::open_domain(m_dbo, std::move(conn), "draft", [](Wt::Dbo::Session& session) {
			session.mapClass<draft_record>("content_draft");
		});
	}

	std::optional<draft_entry> draft_db::find(entity_kind kind, long long entity_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           row = m_dbo.find<draft_record>()
		                     .where("entity_kind = ?")
		                     .bind(std::string{to_string(kind)})
		                     .where("entity_id = ?")
		                     .bind(entity_id)
		                     .resultValue();
		if(!row)
		{
			return std::nullopt;
		}
		return to_entry(row);
	}

	draft_save draft_db::save(entity_kind kind, long long entity_id, const draft_payload& payload,
	                          std::optional<int> expected_version, long long actor, long long based_on_revision)
	{
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return draft_save::failed;
		}

		try
		{
			const std::string kind_name{to_string(kind)};
			auto              row = m_dbo.find<draft_record>()
			             .where("entity_kind = ?")
			             .bind(kind_name)
			             .where("entity_id = ?")
			             .bind(entity_id)
			             .resultValue();
			const auto now = Wt::WDateTime::currentDateTime();

			if(!expected_version)
			{
				if(row)
				{
					return draft_save::stale;
				}
				auto fresh                = std::make_unique<draft_record>();
				fresh->entity_kind_name   = kind_name;
				fresh->entity_id          = entity_id;
				fresh->snapshot_json      = payload.snapshot_json;
				fresh->placements_json    = placements_to_json(payload.placements);
				fresh->album_changes_json = album_changes_to_json(payload.album_changes);
				fresh->based_on_revision  = based_on_revision;
				fresh->created_by         = actor;
				fresh->created_at         = now;
				fresh->saved_by           = actor;
				fresh->saved_at           = now;
				fresh->version            = 1;
				m_dbo.add(std::move(fresh));
				m_dbo.flush();
			}
			else
			{
				if(!row || row->version != *expected_version)
				{
					return draft_save::stale;
				}
				auto m                 = row.modify();
				m->snapshot_json       = payload.snapshot_json;
				m->placements_json     = placements_to_json(payload.placements);
				m->album_changes_json  = album_changes_to_json(payload.album_changes);
				m->based_on_revision   = based_on_revision;
				m->saved_by            = actor;
				m->saved_at            = now;
				m->version             = *expected_version + 1;
				m_dbo.flush();
			}
			guard->commit();
			return draft_save::saved;
		}
		catch(const std::exception& e)
		{
			std::cerr << "draft_db: save failed: " << e.what() << "\n";
			return draft_save::failed;
		}
	}

	bool draft_db::discard(entity_kind kind, long long entity_id, std::optional<int> only_version)
	{
		auto guard = db::begin_immediate(*m_conn, m_dbo);
		if(!guard)
		{
			return false;
		}
		auto row = m_dbo.find<draft_record>()
		             .where("entity_kind = ?")
		             .bind(std::string{to_string(kind)})
		             .where("entity_id = ?")
		             .bind(entity_id)
		             .resultValue();
		if(!row || (only_version.has_value() && row->version != *only_version))
		{
			return false;
		}
		row.remove();
		m_dbo.flush();
		guard->commit();
		return true;
	}

	std::vector<draft_entry> draft_db::all()
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           rows = m_dbo.find<draft_record>().orderBy("saved_at desc, id desc").resultList();

		std::vector<draft_entry> out;
		for(const auto& row: rows)
		{
			if(auto entry = to_entry(row))
			{
				out.push_back(std::move(*entry));
			}
		}
		return out;
	}

	std::set<std::string> draft_db::tray_keys_in_use()
	{
		std::set<std::string> keys;
		for(const auto& d: all())
		{
			for(const auto& p: d.payload.placements)
			{
				if(p.from_tray)
				{
					keys.insert(p.key);
				}
			}
		}
		return keys;
	}

	std::set<std::string> draft_db::keys_in_use()
	{
		std::set<std::string> keys;
		for(const auto& d: all())
		{
			keys.merge(image_keys_of(d));
		}
		return keys;
	}

	std::set<std::string> image_keys_of(const draft_entry& draft)
	{
		std::set<std::string> keys;
		if(draft.kind == entity_kind::page)
		{
			if(const auto snap = page_from_json(draft.payload.snapshot_json); snap.has_value())
			{
				for(const auto& section: snap->sections)
				{
					if(!section.asset_key.empty() && content::section_asset_key_is_image(section.type))
					{
						keys.insert(section.asset_key);
					}
				}
			}
		}
		// A robot's hero and a sponsor's logo are keys the snapshot names as
		// it is, with or without a placement (one a coach typed has none).
		else if(draft.kind == entity_kind::robot)
		{
			if(const auto robot = robot_from_json(draft.payload.snapshot_json); robot.has_value() && !robot->hero_asset_key.empty())
			{
				keys.insert(robot->hero_asset_key);
			}
		}
		else if(draft.kind == entity_kind::sponsor)
		{
			if(const auto sponsor = sponsor_from_json(draft.payload.snapshot_json);
			   sponsor.has_value() && !sponsor->logo_asset_key.empty())
			{
				keys.insert(sponsor->logo_asset_key);
			}
		}
		for(const auto& p: draft.payload.placements)
		{
			if(!p.key.empty())
			{
				keys.insert(p.key);
			}
		}
		for(const auto& c: draft.payload.album_changes)
		{
			if(c.add && !c.key.empty())
			{
				keys.insert(c.key);
			}
		}
		return keys;
	}
} // namespace admin
