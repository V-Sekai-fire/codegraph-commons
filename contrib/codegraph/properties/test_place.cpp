#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "property.h"

#include <algorithm>
#include <set>
#include <vector>

#include "fdbserver/codegraph/Kernels.h"

struct Placement {
	uint32_t shard;
	std::vector<uint32_t> workers; // distinct and never 0
	uint32_t lost; // an index into workers
};

static uint32_t pick(uint32_t shard, std::vector<uint32_t> workers) {
	return place_pick(shard, static_cast<uint32_t>(workers.size()), workers.data());
}

static void print(std::ostream& out, const Placement& p) {
	out << "shard " << p.shard << " losing " << p.lost << " of";
	for (uint32_t worker : p.workers) {
		out << " " << worker;
	}
}

// The written rule: the highest score wins, and the higher id between equal scores. Arithmetic is modulo 2^32.
static uint32_t model(const Placement& p) {
	const uint64_t M = 1ull << 32;
	std::vector<std::pair<uint64_t, uint32_t>> scored;
	for (uint32_t worker : p.workers) {
		uint64_t s = p.shard ^ (worker * 2654435761ull % M);
		s = (s ^ s / 65536) * 2246822507ull % M;
		s = (s ^ s / 8192) * 3266489909ull % M;
		scored.emplace_back(s, worker);
	}
	return std::max_element(scored.begin(), scored.end())->second;
}

template <class Id>
static Shape<Placement> shape(const char* name, int least, int most, Id id) {
	return { name, [=](witness::RNG& rng, const witness::Level&) {
		        std::set<uint32_t> ids;
		        size_t count = rng.int_range(least, most);
		        while (ids.size() < count) {
			        ids.insert(std::max(1u, id(rng)));
		        }
		        Placement p;
		        p.shard = rng.uint_range(0, 0xffffffff);
		        p.workers.assign(ids.begin(), ids.end());
		        std::shuffle(p.workers.begin(), p.workers.end(), rng.gen);
		        p.lost = rng.uint_range(0, static_cast<uint32_t>(count - 1));
		        return p;
		    } };
}

static uint32_t anyId(witness::RNG& rng) {
	return rng.uint_range(1, 0xffffffff);
}

static const Shapes<Placement> shapes = { {
	// With two workers, losing one leaves no choice, so three is the least that says anything.
	shape("three workers", 3, 3, anyId),
	shape("four workers", 4, 4, anyId),
	shape("a few workers", 2, 8, anyId),
	shape("many workers", 20, 64, anyId),
	shape("consecutive ids", 2, 16, [](witness::RNG& rng) { return rng.uint_range(1, 20); }),
	shape("ids near the top", 2, 16, [](witness::RNG& rng) { return rng.uint_range(0xffffffe0, 0xffffffff); }),
	shape("ids that differ in high bits", 2, 16, [](witness::RNG& rng) { return rng.uint_range(0, 255) << 24 | 1; }),
	shape("ids that are powers of two", 2, 16, [](witness::RNG& rng) { return 1u << rng.int_range(0, 31); }),
} };

TEST_CASE("the choice follows the rule") {
	CHECK(falsified<Placement>(
	          "matches the written rule",
	          shapes,
	          [](const Placement& p) { return pick(p.shard, p.workers) == model(p); },
	          print) == 0);
	CHECK(falsified<Placement>(
	          "the worker is listed",
	          shapes,
	          [](const Placement& p) { return std::ranges::count(p.workers, pick(p.shard, p.workers)) == 1; },
	          print) == 0);
}

TEST_CASE("the choice is stable") {
	CHECK(falsified<Placement>(
	          "order does not matter",
	          shapes,
	          [](const Placement& p) {
		          std::vector<uint32_t> sorted = p.workers;
		          std::ranges::sort(sorted);
		          return pick(p.shard, sorted) == pick(p.shard, p.workers);
	          },
	          print) == 0);
	CHECK(falsified<Placement>(
	          "losing another worker moves nothing",
	          shapes,
	          [](const Placement& p) {
		          uint32_t chosen = pick(p.shard, p.workers);
		          std::vector<uint32_t> left = p.workers;
		          left.erase(left.begin() + p.lost);
		          return p.workers[p.lost] == chosen || pick(p.shard, left) == chosen;
	          },
	          print) == 0);
}

TEST_CASE("every shape reaches the first worker, the last and a loss that matters") {
	CHECK(falsified<Placement>(
	          "never the first",
	          shapes,
	          [](const Placement& p) { return pick(p.shard, p.workers) != p.workers.front(); },
	          print) == 8);
	CHECK(falsified<Placement>(
	          "never the last",
	          shapes,
	          [](const Placement& p) { return pick(p.shard, p.workers) != p.workers.back(); },
	          print) == 8);
	CHECK(falsified<Placement>(
	          "the lost worker never held the shard",
	          shapes,
	          [](const Placement& p) { return pick(p.shard, p.workers) != p.workers[p.lost]; },
	          print) == 8);
}
