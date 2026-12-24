#pragma once

// The bundled mysql++11 wrapper passes size_t lengths to the C API's unsigned long parameters.
#pragma warning(push)
#pragma warning(disable: 4267)
#include <mysql++11.h>
#pragma warning(pop)

#include <limits>
#include <mutex>

#include "IDatabase.h"
#include "MysqlOutage.h"

class MySql : public IDatabase
{
public:
	explicit MySql(std::string server, std::string username, std::string password, std::string db_name, std::string table_players, const int port)
		: table_players_(move(table_players))
	{
		options_.server = move(server);
		options_.username = move(username);
		options_.password = move(password);
		options_.dbname = move(db_name);
		options_.autoreconnect = true;
		options_.port = port;
		ArkShop::MysqlOutage::UseShortTimeouts(options_);
		outage_.Configure(options_, Target());

		std::string error;
		if (!Open(setup_seconds_at_start, error))
			outage_.Begin(error + ". Check the Mysql settings in config.json if this doesn't pass");
	}

	bool IsAvailable() const override
	{
		return !outage_.Active();
	}

	bool Poll() override
	{
		if (!outage_.Answered())
			return false;

		std::string error;
		if (!Open(ArkShop::MysqlOutage::timeout_seconds, error))
		{
			outage_.Again(error);
			return false;
		}
		outage_.End();
		return true;
	}

	bool TryAddNewPlayer(uint64 steam_id) override
	{
		try
		{
			// IGNORE: the spawn hook calls this for players who already exist, which would log a duplicate key
			// error on every spawn now that failed queries are logged
			return Query(fmt::format("INSERT IGNORE INTO {} (SteamId, Kits) VALUES ({}, '{}')", table_players_, steam_id, "{}"));
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	bool IsPlayerExists(uint64 steam_id) override
	{
		try
		{
			// The bool get_value leaves the value alone and returns false when there is no row; the
			// get_value<int>() form returned an uninitialised int then (also when the query failed)
			int count = 0;
			auto result = Query(fmt::format("SELECT count(1) FROM {} WHERE SteamId = {};", table_players_, steam_id));
			return result && result.get_value(count) && count > 0;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	std::string GetPlayerKits(uint64 steam_id) override
	{
		std::string kits_config;
		return TryGetPlayerKits(steam_id, kits_config) ? kits_config : "{}";
	}

	bool TryGetPlayerKits(uint64 steam_id, std::string& kits_config) override
	{
		try
		{
			auto result = Query(fmt::format("SELECT Kits FROM {} WHERE SteamId = {};", table_players_, steam_id));
			if (!result || result.is_empty())
				return false;

			// NULL or empty is a player with no kit data yet
			if (!result.get_value(kits_config) || kits_config.empty())
				kits_config = "{}";

			return true;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	bool UpdatePlayerKits(uint64 steam_id, const std::string& kits_data) override
	{
		try
		{
			// Escaped: a kit name with an apostrophe (Bob's) used to break the statement, so the kit was never saved
			if (!IsAvailable())
				return false;

			return Query(fmt::format("UPDATE {} SET Kits = '{}' WHERE SteamId = {};", table_players_, Escape(kits_data), steam_id));
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	bool DeleteAllKits() override
	{
		try
		{
			return Query(fmt::format("UPDATE {} SET Kits = '{{}}';", table_players_));
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	int GetPoints(uint64 steam_id) override
	{
		int points = 0;

		try
		{
			auto result = Query(fmt::format("SELECT Points FROM {} WHERE SteamId = {};", table_players_, steam_id));
			if (!result || !result.get_value(points))
				points = 0;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
		}

		return points;
	}

	bool SetPoints(uint64 steam_id, int amount) override
	{
		try
		{
			return Query(fmt::format("UPDATE {} SET Points = {} WHERE SteamId = {};", table_players_, amount, steam_id));
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	bool AddPoints(uint64 steam_id, int amount) override
	{
		if (amount < 0)
			return false;

		try
		{
			const auto result = Query(fmt::format("UPDATE {} SET Points = Points + {} WHERE SteamId = {} AND Points <= {};",
				table_players_, amount, steam_id, (std::numeric_limits<int>::max)() - amount));
			return result && mysql_affected_rows(db_) == 1;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	bool SpendPoints(uint64 steam_id, int amount) override
	{
		if (amount < 0)
			return false;

		try
		{
			// Only if the balance covers it, in one statement: a purchase or trade on another server using the
			// same database can't spend the same points in between, and the balance can't go negative
			const auto result = Query(fmt::format("UPDATE {} SET Points = Points - {} WHERE SteamId = {} AND Points >= {};",
				table_players_, amount, steam_id, amount));
			if (!result || mysql_affected_rows(db_) != 1)
				return false;

			// Counted only once the points were actually taken
			AddTotalSpent(steam_id, amount);
			return true;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	TransferResult TransferPoints(uint64 sender, uint64 recipient, int amount) override
	{
		if (amount <= 0 || sender == recipient)
			return TransferResult::Failed;

		std::lock_guard<std::mutex> lock(trade_mutex_);
		try
		{
			if (!IsAvailable())
				throw ArkShop::DatabaseUnavailable();
			if (static_cast<MYSQL*>(trade_db_) == nullptr)
			{
				auto options = options_;
				options.autoreconnect = false;
				if (!trade_db_.open(options))
				{
					outage_.Begin(trade_db_.open_error());
					throw ArkShop::DatabaseUnavailable();
				}
			}

			TradeQuery("START TRANSACTION");
			// Touch the table first to hold its metadata lock while checking the storage engine.
			int points = 0;
			if (!TradeQuery(fmt::format("SELECT Points FROM {} WHERE SteamId = {} FOR UPDATE;", table_players_, sender)).get_value(points)
				|| points < amount)
			{
				TradeQuery("ROLLBACK");
				return TransferResult::InsufficientPoints;
			}

			std::string table(table_players_.size() * 2 + 1, '\0');
			const auto size = mysql_real_escape_string(trade_db_, table.data(), table_players_.c_str(),
				static_cast<unsigned long>(table_players_.size()));
			table.resize(size);
			int transactional = 0;
			if (!TradeQuery(fmt::format(
				"SELECT COUNT(*) FROM information_schema.TABLES t JOIN information_schema.ENGINES e ON e.ENGINE = t.ENGINE "
				"WHERE t.TABLE_SCHEMA = DATABASE() AND t.TABLE_NAME = '{}' AND e.TRANSACTIONS = 'YES';", table))
				.get_value(transactional) || transactional != 1)
			{
				throw std::runtime_error("ArkShop trades require a transactional players table");
			}

			TradeQuery(fmt::format(
				"UPDATE {} SET Points = Points - {}, TotalSpent = LEAST(GREATEST(CAST(COALESCE(TotalSpent, 0) AS SIGNED), 0) + {}, {}) "
				"WHERE SteamId = {} AND Points >= {};",
				table_players_, amount, amount, (std::numeric_limits<int>::max)(), sender, amount));
			if (mysql_affected_rows(trade_db_) != 1)
			{
				TradeQuery("ROLLBACK");
				return TransferResult::Failed;
			}

			TradeQuery(fmt::format("UPDATE {} SET Points = Points + {} WHERE SteamId = {} AND Points <= {};",
				table_players_, amount, recipient, (std::numeric_limits<int>::max)() - amount));
			if (mysql_affected_rows(trade_db_) != 1)
			{
				TradeQuery("ROLLBACK");
				return TransferResult::Failed;
			}
			TradeQuery("COMMIT");
			return TransferResult::Success;
		}
		catch (const std::exception& error)
		{
			const unsigned int code = static_cast<MYSQL*>(trade_db_) != nullptr ? trade_db_.error_code() : 0;
			trade_db_.close(); // The DB rolls back any incomplete transaction on disconnect.
			Log::GetLog()->error("ArkShop trade of {} points from {} to {} failed: {}", amount, sender, recipient, error.what());
			if (ArkShop::MysqlOutage::IsConnectionError(code))
				outage_.Begin(error.what());
			return TransferResult::Failed;
		}
	}

	bool AddTotalSpent(uint64 steam_id, int amount) override
	{
		// Negative for a refund; never below 0
		if (amount == 0)
			return true;

		try
		{
			// 64-bit arithmetic, kept within [0, INT_MAX] so a large total never makes the update fail
			return Query(fmt::format("UPDATE {} SET TotalSpent = LEAST(GREATEST(CAST(COALESCE(TotalSpent, 0) AS SIGNED) + {}, 0), {}) WHERE SteamId = {};",
				table_players_, amount, (std::numeric_limits<int>::max)(), steam_id));
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

	int GetTotalSpent(uint64 steam_id) override
	{
		int points = 0;

		try
		{
			auto result = Query(fmt::format("SELECT LEAST(GREATEST(CAST(COALESCE(TotalSpent, 0) AS SIGNED), 0), {}) FROM {} WHERE SteamId = {};",
				(std::numeric_limits<int>::max)(), table_players_, steam_id));
			if (!result || !result.get_value(points))
				points = 0;
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
		}

		return points;
	}

	bool DeleteAllPoints() override
	{
		try
		{
			return Query(fmt::format("UPDATE {} SET Points = 0;", table_players_));
		}
		catch (const std::exception& exception)
		{
			Log::GetLog()->error("({} {}) Unexpected DB error {}", __FILE__, __FUNCTION__, exception.what());
			return false;
		}
	}

private:
	daotk::mysql::results TradeQuery(const std::string& sql)
	{
		auto result = trade_db_.query(sql);
		if (!result)
			throw std::runtime_error(trade_db_.error_message());
		return result;
	}

	std::mutex trade_mutex_;
	daotk::mysql::connection trade_db_;
	daotk::mysql::connection db_;
	std::string table_players_;

	// How long updating the table may take when the server starts; nobody is playing yet.
	static constexpr unsigned int setup_seconds_at_start = 60;

	/**
	 * \brief Creates or updates the table, then opens the connection the queries use. False, with the reason, if
	 * the server can't be reached.
	 */
	bool Open(unsigned int setup_seconds, std::string& error)
	{
		db_.close(); // before open(), which would wait for an answer on the old connection first
		{
			daotk::mysql::connection setup;
			auto options = options_;
			options.autoreconnect = false;
			options.read_timeout = setup_seconds;
			options.init_command.clear();
			if (!setup.open(options))
			{
				error = setup.open_error();
				return false;
			}

			SetupTables(setup);
			if (ArkShop::MysqlOutage::IsConnectionError(setup.error_code()))
			{
				error = setup.error_message();
				return false;
			}
		}

		if (!db_.open(options_))
		{
			error = db_.open_error();
			return false;
		}
		return true;
	}

	/**
	 * \brief Runs a query. The bundled wrapper returns empty results on any error without saying why; this logs
	 * the reason. During an outage it returns empty results at once (see MysqlOutage.h).
	 */
	daotk::mysql::results Query(const std::string& sql)
	{
		if (!IsAvailable())
			return {};

		auto result = db_.query(sql);
		if (!result)
		{
			const unsigned int code = db_.error_code();
			const std::string message = db_.error_message();
			if (ArkShop::MysqlOutage::IsConnectionError(code))
			{
				if (sql.compare(0, 6, "SELECT") != 0)
					Log::GetLog()->error("The connection was lost during a change; it may or may not have been saved: {}", sql.substr(0, 300));
				outage_.Begin(message);
			}
			else
				Log::GetLog()->error("({} {}) Query failed ({}): {}", __FILE__, __FUNCTION__, code, message);
		}

		return result;
	}

	// Call only with an open connection (IsAvailable)
	std::string Escape(const std::string& value)
	{
		std::string escaped(value.size() * 2 + 1, '\0');
		const unsigned long length = mysql_real_escape_string(db_, escaped.data(), value.c_str(),
			static_cast<unsigned long>(value.size()));
		escaped.resize(length);
		return escaped;
	}

	// For the log. Never add the password
	std::string Target() const
	{
		return fmt::format("MySQL/MariaDB database '{}' on {}:{}", options_.dbname, options_.server, options_.port);
	}

	daotk::mysql::connect_options options_;
	ArkShop::MysqlOutage outage_; // last member: its thread ends before the rest is destroyed

	void SetupTables(daotk::mysql::connection& db)
	{
		const bool result = db.query(fmt::format("CREATE TABLE IF NOT EXISTS {} ("
			"Id INT NOT NULL AUTO_INCREMENT,"
			"SteamId BIGINT(20) UNSIGNED NOT NULL DEFAULT 0,"
			"Kits LONGTEXT NOT NULL,"
			"Points INT DEFAULT 0,"
			"TotalSpent INT DEFAULT 0,"
			"PRIMARY KEY(Id),"
			"UNIQUE INDEX SteamId_UNIQUE (SteamId ASC)) ENGINE=InnoDB;", table_players_));

		if (!result)
		{
			Log::GetLog()->critical("Failed to create table '{}' in {}: ({}) {}", table_players_, Target(), db.error_code(), db.error_message());
		}

		// Without the right to create tables, a table that already exists still works
		if (!db.query(fmt::format("SELECT SteamId FROM {} LIMIT 0;", table_players_)))
		{
			if (result)
			{
				Log::GetLog()->critical("Table '{}' in {} can't be used by ArkShop for ASE: ({}) {}. ArkShop for ASA uses the same table "
					"name: give each game its own database, or set another MysqlPlayersTable in config.json.",
					table_players_, Target(), db.error_code(), db.error_message());
			}
			return;
		}

		Log::GetLog()->info("Using {}, table '{}'", Target(), table_players_);
		upgradeDatabase(db);
	}

	void upgradeDatabase(daotk::mysql::connection& db)
	{
		if (!db.query(fmt::format("ALTER TABLE `{}` CHANGE COLUMN `Kits` `Kits` LONGTEXT NOT NULL AFTER `SteamId`;", table_players_)))
			Log::GetLog()->critical("Failed to update the Kits column: ({}) {}", db.error_code(), db.error_message());

		if (!db.query(fmt::format("ALTER TABLE `{}` CHANGE COLUMN `SteamId` `SteamId` BIGINT(20) UNSIGNED NOT NULL DEFAULT '0' AFTER `Id`;", table_players_)))
			Log::GetLog()->critical("Failed to update the SteamId column: ({}) {}", db.error_code(), db.error_message());
	}
};
