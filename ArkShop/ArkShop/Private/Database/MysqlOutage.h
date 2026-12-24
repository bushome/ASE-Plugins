#pragma once

// Keeps an unreachable MySQL/MariaDB server from stopping the game.
//
// The shop's queries run on the game thread, so a query must never wait long, and an outage must not cost every
// query a new wait:
//   - every connection has short timeouts (UseShortTimeouts);
//   - the first query that loses the connection starts an outage (Begin). From then on queries fail at once;
//   - a thread of its own tries to connect until the server answers. The game thread then opens its connection
//     again (MySql::Poll, once a second) and the shop carries on.
//
// Include after mysql++11.h. The same file is used by ArkShop for ASA and ASE.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>

namespace ArkShop
{
	// Thrown for a query that isn't sent because of an outage. The outage itself is already in the log.
	struct DatabaseUnavailable : std::runtime_error
	{
		DatabaseUnavailable() : std::runtime_error("the shop database can't be reached") {}
	};

	class MysqlOutage
	{
	public:
		static constexpr unsigned int timeout_seconds = 5;
		static constexpr int probe_interval_seconds = 10;
		static constexpr int reminder_minutes = 10;

		static void UseShortTimeouts(daotk::mysql::connect_options& options)
		{
			options.timeout = timeout_seconds;
			options.read_timeout = timeout_seconds;
			options.write_timeout = timeout_seconds;
			// A row or table locked by someone else is reported by the server before the read timeout ends the
			// connection, so it is known that nothing was changed.
			options.init_command = "SET SESSION innodb_lock_wait_timeout = 3, lock_wait_timeout = 3";
		}

		// True for errors that mean the connection or the server is gone, not that the query was wrong.
		static bool IsConnectionError(unsigned int code)
		{
			switch (code)
			{
			case 2000: case 2001: case 2002: case 2003: case 2004: case 2005: case 2006:
			case 2012: case 2013: case 2014: case 2026: case 2027: case 2055: // client library
			case 1040: case 1053: case 1129: case 1130: case 1927:            // too many connections, shutting down, blocked, killed
			case 1152: case 1153: case 1154: case 1155: case 1156: case 1157: case 1158: case 1159: case 1160: case 1161:
				return true;
			default:
				return false;
			}
		}

		// options: how to connect. target: names the database in the log.
		void Configure(daotk::mysql::connect_options options, std::string target)
		{
			UseShortTimeouts(options);
			options.autoreconnect = false;
			options_ = std::move(options);
			target_ = std::move(target);
		}

		bool Active() const noexcept { return state_.load() != State::None; }

		// The connection is lost or couldn't be opened. Does nothing during an outage that is already known.
		void Begin(const std::string& reason)
		{
			State expected = State::None;
			if (!state_.compare_exchange_strong(expected, State::Waiting))
				return;

			since_ = std::chrono::steady_clock::now();
			next_reminder_ = since_ + std::chrono::minutes(reminder_minutes);
			Log::GetLog()->error("Can't reach {}: {}. The shop is paused and carries on by itself once the database answers.", target_, reason);
			Probe(reason, 0);
		}

		// The server answered the probe, but the shop couldn't use it: wait and probe again.
		void Again(const std::string& reason)
		{
			state_.store(State::Waiting);
			Probe(reason, probe_interval_seconds);
		}

		// Game thread, once a second. True when the server answers again; then call End() or Again().
		bool Answered()
		{
			const State state = state_.load();
			if (state == State::Waiting && std::chrono::steady_clock::now() >= next_reminder_)
			{
				next_reminder_ += std::chrono::minutes(reminder_minutes);
				Log::GetLog()->error("Still can't reach {} after {} minutes: {}", target_, Seconds() / 60, LastError());
			}
			return state == State::Answered;
		}

		void End()
		{
			if (state_.exchange(State::None) != State::None)
				Log::GetLog()->info("{} answers again after {} seconds; the shop carries on", target_, Seconds());
		}

	private:
		enum class State { None, Waiting, Answered };

		long long Seconds() const
		{
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - since_).count();
		}

		std::string LastError()
		{
			std::lock_guard lock(mutex_);
			return last_error_;
		}

		void Probe(const std::string& reason, int delay_seconds)
		{
			{
				std::lock_guard lock(mutex_);
				last_error_ = reason;
			}
			try
			{
				// Replacing a thread joins it. The old one has nothing left to do once it has reported an answer.
				thread_ = std::jthread([this, delay_seconds](std::stop_token stop) { Run(stop, delay_seconds); });
			}
			catch (const std::exception&)
			{
				state_.store(State::Answered); // no thread: let the game thread try, with its short timeouts
			}
		}

		void Run(std::stop_token stop, int delay_seconds) noexcept
		{
			mysql_thread_init();
			while (!Pause(stop, delay_seconds))
			{
				delay_seconds = probe_interval_seconds;
				try
				{
					daotk::mysql::connection connection;
					if (connection.open(options_))
					{
						state_.store(State::Answered);
						break;
					}
					std::lock_guard lock(mutex_);
					last_error_ = connection.open_error();
				}
				catch (...)
				{
					// Tried again after the pause.
				}
			}
			mysql_thread_end();
		}

		// True when the thread has to stop.
		bool Pause(std::stop_token stop, int seconds)
		{
			std::unique_lock lock(mutex_);
			wake_.wait_for(lock, stop, std::chrono::seconds(seconds), [] { return false; });
			return stop.stop_requested();
		}

		daotk::mysql::connect_options options_;
		std::string target_;
		std::atomic<State> state_{ State::None };
		std::chrono::steady_clock::time_point since_{};         // game thread
		std::chrono::steady_clock::time_point next_reminder_{}; // game thread
		std::mutex mutex_;
		std::condition_variable_any wake_;
		std::string last_error_; // guarded by mutex_
		std::jthread thread_;    // last member: joined before the rest is destroyed
	};
}
