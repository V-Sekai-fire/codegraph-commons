#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "property.h"

#include <algorithm>
#include <map>
#include <vector>

#include "fdbserver/codegraph/Pool.h"

using codegraph::Pool;
using codegraph::PoolRules;

// One second of a scenario: the load on the whole pool, and whether a worker dies.
struct Second {
	uint32_t load;
	bool death;
};

struct Scenario {
	uint32_t least, most;
	std::vector<Second> seconds;
	int restart; // the second in which the manager is replaced, or -1
};

// A worker as the test sees it, apart from the pool's own record.
struct Worker {
	Pool::Id id;
	int died = -1;
	int unlisted = -1; // since when it is missing from the list
	bool stopped = false;
};

struct Seen {
	bool tooMany = false, tooFew = false; // more than `most` listed, or fewer than `least` after the last death settled
	bool ghost = false; // a dead worker listed after four seconds of silence
	bool stoppedListed = false; // a listed worker told to stop
	bool stoppedEarly = false; // told to stop less than five seconds after leaving the list
	bool recruitedInGrace = false; // recruits within four seconds of the start
	bool forgot = false; // after a restart, a live worker of the old manager was left out of the first list
	bool unsettled = false; // still changing after a long constant load
	bool grew = false, shrank = false, replaced = false;
};

// Runs the pool for one report and one step a second, with rules: silent for 3 seconds is gone, 10 seconds of low load
// to shrink, 5 to drain, 4 of grace. Each worker carries an equal share of the load.
static Seen run(const Scenario& s, bool settle) {
	PoolRules rules{ s.least, s.most, 100, 40, 3, 10, 5, 4 };
	Pool pool(rules, 0);
	std::map<uint32_t, Worker> fleet;
	Seen seen;
	uint32_t nextSlot = 1;
	int started = 0, lastDeath = -100;
	size_t before = 0;
	std::vector<Second> seconds = s.seconds;
	// To see it settle, a constant load follows. Leaving one worker takes 10 seconds, so 24 workers settle within 260.
	const int constantFrom = static_cast<int>(seconds.size());
	seconds.resize(seconds.size() + (settle ? 270 : 0), Second{ seconds.back().load, false });
	int lastChange = 0;

	for (int now = 0; now < static_cast<int>(seconds.size()); now++) {
		if (now == s.restart) {
			pool = Pool(rules, now);
			started = now;
			lastDeath = now;
		}
		std::vector<uint32_t> alive;
		for (auto& [slot, worker] : fleet) {
			if (worker.died < 0 && !worker.stopped) {
				alive.push_back(slot);
			}
		}
		if (seconds[now].death && !alive.empty()) {
			fleet[alive[now % alive.size()]].died = now;
			alive.erase(alive.begin() + now % alive.size());
			lastDeath = now;
			seen.replaced = true;
		}
		std::vector<uint32_t> list = pool.listed();
		for (uint32_t slot : alive) {
			Worker& worker = fleet[slot];
			bool listed = std::ranges::count(list, slot) > 0;
			uint32_t load = seconds[now].load / static_cast<uint32_t>(alive.size());
			if (!pool.report(now, slot, worker.id, load)) {
				worker.stopped = true;
				seen.stoppedListed |= listed;
				seen.stoppedEarly |= worker.unlisted < 0 || now - worker.unlisted < 5;
			}
		}
		uint32_t recruits = pool.step(now);
		seen.recruitedInGrace |= recruits > 0 && now - started < 4;
		for (; recruits > 0; recruits--) {
			uint32_t slot = nextSlot++;
			fleet[slot].id = { slot * 7ull, slot };
			pool.report(now, slot, fleet[slot].id, 0);
		}

		list = pool.listed();
		seen.tooMany |= list.size() > s.most;
		seen.tooFew |= list.size() < s.least && now - lastDeath > 4 && now - started > 4;
		for (uint32_t slot : list) {
			seen.ghost |= fleet[slot].died >= 0 && now - fleet[slot].died >= 4;
		}
		if (now == s.restart) {
			for (uint32_t slot : alive) {
				seen.forgot |= std::ranges::count(list, slot) == 0;
			}
		}
		for (auto& [slot, worker] : fleet) {
			bool listed = std::ranges::count(list, slot) > 0;
			worker.unlisted = listed ? -1 : worker.unlisted < 0 ? now : worker.unlisted;
		}
		if (now != s.restart) {
			seen.grew |= list.size() > before && before > 0;
			seen.shrank |= list.size() < before && now - lastDeath > 4;
		}
		if (list.size() != before) {
			lastChange = now;
		}
		before = list.size();
	}
	seen.unsettled = settle && lastChange - constantFrom >= 260;
	return seen;
}

static void print(std::ostream& out, const Scenario& s) {
	out << s.least << " to " << s.most << " workers, restart " << s.restart << ", loads";
	for (const Second& second : s.seconds) {
		out << " " << second.load << (second.death ? "+death" : "");
	}
}

// Loads hold for a while and then jump, up to `peak` for the whole pool. Half of the scenarios restart the manager.
static Shape<Scenario> shape(const char* name,
                             uint32_t least,
                             uint32_t most,
                             uint32_t peak,
                             int hold,
                             int deathsIn100) {
	return { name, [=](witness::RNG& rng, const witness::Level&) {
		        Scenario s{ least, most, {}, -1 };
		        uint32_t load = 0;
		        int left = 0;
		        for (int second = 0; second < 60; second++) {
			        if (left-- == 0) {
				        load = rng.int_range(0, 2) ? rng.uint_range(0, peak) : 0;
				        left = rng.int_range(1, hold);
			        }
			        s.seconds.push_back({ load, rng.int_range(1, 100) <= deathsIn100 });
		        }
		        if (rng.int_range(0, 1)) {
			        s.restart = rng.int_range(10, 50);
		        }
		        return s;
		    } };
}

static const Shapes<Scenario> shapes = { {
	shape("small and calm", 1, 3, 400, 30, 2),
	shape("up to four", 1, 4, 600, 25, 5),
	shape("deaths often", 1, 8, 1200, 25, 20),
	shape("one that must not stop", 2, 6, 900, 25, 5),
	shape("large", 1, 24, 3000, 30, 3),
	shape("bursts", 1, 12, 2000, 6, 3),
	shape("overloaded", 1, 4, 2000, 30, 5),
	shape("a high floor", 5, 10, 1500, 30, 5),
} };

// Scenarios are long, so these use fewer of them.
static const witness::Level levels[] = { { 0, 0, 0, 100 }, { 1, 0, 0, 200 } };

static int broken(const char* property, bool Seen::* flag) {
	return falsified<Scenario>(
	    property, shapes, [=](const Scenario& s) { return !(run(s, flag == &Seen::unsettled).*flag); }, print, levels);
}

TEST_CASE("a pool keeps its rules") {
	CHECK(broken("never more than the most", &Seen::tooMany) == 0);
	CHECK(broken("never fewer than the least for long", &Seen::tooFew) == 0);
	CHECK(broken("a dead worker leaves the list", &Seen::ghost) == 0);
	CHECK(broken("a listed worker is not told to stop", &Seen::stoppedListed) == 0);
	CHECK(broken("a leaving worker drains first", &Seen::stoppedEarly) == 0);
	CHECK(broken("a new manager waits before it recruits", &Seen::recruitedInGrace) == 0);
	CHECK(broken("a new manager keeps the running workers", &Seen::forgot) == 0);
	CHECK(broken("a constant load settles", &Seen::unsettled) == 0);
}

// Two workers with one slot, which place_pick could not tell apart.
struct Clash {
	uint32_t slot;
	Pool::Id first, second;
};

static Shape<Clash> clash(const char* name, uint32_t slot, uint64_t flippedBit, bool inFirst) {
	return { name, [=](witness::RNG& rng, const witness::Level&) {
		        Pool::Id id{ rng.next_u64(), rng.next_u64() };
		        Pool::Id other = id;
		        (inFirst ? other.first : other.second) ^= flippedBit;
		        return Clash{ slot ? slot : rng.uint_range(1, 0xffffffff), id, other };
		    } };
}

static const Shapes<Clash> clashes = { {
	clash("lowest bit of the first half", 0, 1, true),
	clash("highest bit of the first half", 0, 1ull << 63, true),
	clash("lowest bit of the second half", 0, 1, false),
	clash("highest bit of the second half", 0, 1ull << 63, false),
	clash("slot one", 1, 2, true),
	clash("last slot", 0xffffffff, 2, false),
	clash("middle of the first half", 0, 1ull << 32, true),
	clash("middle of the second half", 0, 1ull << 31, false),
} };

TEST_CASE("one slot belongs to one worker") {
	CHECK(falsified<Clash>(
	          "a slot belongs to one worker",
	          clashes,
	          [](const Clash& c) {
		          Pool pool({ 1, 4, 100, 40, 3, 10, 5, 4 }, 0);
		          return pool.report(0, c.slot, c.first, 5) && !pool.report(1, c.slot, c.second, 5) &&
		                 pool.report(2, c.slot, c.first, 5) && !pool.report(2, 0, c.first, 5) &&
		                 pool.listed() == std::vector<uint32_t>{ c.slot };
	          },
	          [](std::ostream& out, const Clash& c) { out << "slot " << c.slot; }) == 0);
}

TEST_CASE("every shape grows, shrinks and loses a worker") {
	CHECK(broken("never grows", &Seen::grew) == 8);
	CHECK(broken("never shrinks", &Seen::shrank) == 8);
	CHECK(broken("never loses a worker", &Seen::replaced) == 8);
}
