#pragma once

// The structures each tribe has, kept up to date while the server runs.
//
// Placed and destroyed structures are added and removed as it happens. A check from time to time finds what those
// events miss (parts of the map loaded later, structures that changed hands). That check can be spread over many
// ticks because it only corrects the entries and never replaces the whole count: the counts stay usable meanwhile.
//
// No game dependencies. Weak is a weak reference to a structure; the caller says whether it is still alive.

#include <cstddef>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

struct Counts
{
	int total = 0;
	std::vector<int> by_rule;
};

template <class Weak>
class StructureIndex
{
public:
	explicit StructureIndex(std::size_t rules = 0) : rules_(rules) {}

	// Adds a structure, or corrects its tribe or rule. make_weak is only called for a new one.
	template <class MakeWeak>
	void Set(const void* structure, int team, std::optional<std::size_t> rule, MakeWeak&& make_weak)
	{
		if (team == 0)
		{
			Forget(structure);
			return;
		}

		const auto found = entries_.find(structure);
		if (found == entries_.end())
		{
			entries_.emplace(structure, Entry{ team, rule, make_weak() });
			Add(team, rule, 1);
		}
		else if (found->second.team != team || found->second.rule != rule)
		{
			Add(found->second.team, found->second.rule, -1);
			Add(team, rule, 1);
			found->second.team = team;
			found->second.rule = rule;
		}
	}

	void Forget(const void* structure)
	{
		const auto found = entries_.find(structure);
		if (found == entries_.end())
			return;
		Add(found->second.team, found->second.rule, -1);
		entries_.erase(found);
	}

	const Counts& Team(int team) const
	{
		static const Counts none;
		const auto found = teams_.find(team);
		return found == teams_.end() ? none : found->second;
	}

	std::size_t Size() const { return entries_.size(); }

	void StartSweep()
	{
		bucket_ = 0;
		buckets_ = entries_.bucket_count();
	}

	// Drops structures that are gone without having been reported, a few buckets at a time. True when all are looked at.
	template <class Alive>
	bool Sweep(std::size_t buckets, Alive&& alive)
	{
		if (buckets_ != entries_.bucket_count())
			StartSweep(); // the table grew and the entries moved

		for (; buckets != 0 && bucket_ != buckets_; --buckets, ++bucket_)
		{
			gone_.clear();
			for (auto it = entries_.begin(bucket_); it != entries_.end(bucket_); ++it)
				if (!alive(it->second.weak))
					gone_.push_back(it->first);
			for (const void* structure : gone_)
				Forget(structure);
		}
		return bucket_ == buckets_;
	}

private:
	struct Entry
	{
		int team;
		std::optional<std::size_t> rule;
		Weak weak;
	};

	void Add(int team, std::optional<std::size_t> rule, int amount)
	{
		Counts& counts = teams_[team];
		counts.by_rule.resize(rules_);
		counts.total += amount;
		if (rule)
			counts.by_rule[*rule] += amount;
		if (counts.total == 0)
			teams_.erase(team);
	}

	std::size_t rules_;
	std::unordered_map<int, Counts> teams_;
	std::unordered_map<const void*, Entry> entries_; // the address is only an identity
	std::size_t bucket_ = 0;
	std::size_t buckets_ = 0;
	std::vector<const void*> gone_;
};
