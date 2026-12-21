#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "property.h"

#include "fdbserver/codegraph/Kernels.h"

struct Pool {
	uint32_t current, load, high, low, least, most;
};

static uint32_t next(const Pool& p) {
	return scale_next(p.current, p.load, p.high, p.low, p.least, p.most);
}

static void print(std::ostream& out, const Pool& p) {
	out << p.current << " workers, load " << p.load << ", high " << p.high << ", low " << p.low << ", range " << p.least
	    << " to " << p.most;
}

// The written rule. Outside the range, return to it. Over `high` for each worker, double. When one worker fewer would
// still be under `low` each, drop one. Otherwise change nothing.
static uint64_t model(const Pool& p) {
	uint64_t current = p.current;
	if (current < p.least || current > p.most) {
		return std::clamp<uint64_t>(current, p.least, p.most);
	}
	if (p.load > current * p.high) {
		return std::min<uint64_t>(p.most, current == 0 ? 1 : 2 * current);
	}
	if (current > p.least && p.load < (current - 1) * p.low) {
		return current - 1;
	}
	return current;
}

// A pool with up to `mostWorkers` workers. The load is near one of the two thresholds, or anywhere.
static Shape<Pool> shape(const char* name, uint32_t leastWorkers, uint32_t mostWorkers, uint32_t mostHigh) {
	return { name, [=](witness::RNG& rng, const witness::Level&) {
		        Pool p;
		        p.most = rng.uint_range(std::max(leastWorkers + 1, 2u), mostWorkers);
		        p.least = rng.uint_range(leastWorkers, p.most - 1);
		        p.high = rng.uint_range(2, mostHigh);
		        p.low = rng.uint_range(1, p.high);
		        p.current = rng.int_range(0, 9) ? rng.uint_range(p.least, p.most) : rng.uint_range(0, p.most + 5);
		        uint64_t busy = static_cast<uint64_t>(p.current) * p.high;
		        uint64_t idle = static_cast<uint64_t>(p.current ? p.current - 1 : 0) * p.low;
		        int where = rng.int_range(0, 2);
		        p.load = where == 0   ? near(rng, busy)
		                 : where == 1 ? near(rng, idle)
		                              : rng.uint_range(0, static_cast<uint32_t>(2 * busy + 10));
		        return p;
		    } };
}

static const Shapes<Pool> shapes = { {
	shape("may be empty", 0, 4, 10),
	shape("up to four", 1, 4, 100),
	shape("a few", 1, 8, 100),
	shape("tight thresholds", 1, 16, 3),
	shape("a floor of four", 4, 32, 1000),
	shape("many", 1, 200, 1000),
	shape("heavy units", 1, 20, 50000000),
	shape("very many", 1, 1000, 100000),
} };

TEST_CASE("the count follows the rule") {
	CHECK(falsified<Pool>(
	          "matches the written rule", shapes, [](const Pool& p) { return next(p) == model(p); }, print) == 0);
	CHECK(falsified<Pool>(
	          "stays in range", shapes, [](const Pool& p) { return p.least <= next(p) && next(p) <= p.most; }, print) ==
	      0);
}

TEST_CASE("the count settles") {
	// Doubling reaches any count here within ten steps, and dropping one at a time within 1,000 more.
	CHECK(falsified<Pool>(
	          "a constant load settles",
	          shapes,
	          [](Pool p) {
		          for (int step = 0; step < 1100; step++) {
			          uint32_t after = next(p);
			          if (after == p.current) {
				          return true;
			          }
			          p.current = after;
		          }
		          return false;
	          },
	          print) == 0);
}

TEST_CASE("every shape grows, shrinks and stays") {
	CHECK(falsified<Pool>("never grows", shapes, [](const Pool& p) { return next(p) <= p.current; }, print) == 8);
	CHECK(falsified<Pool>("never shrinks", shapes, [](const Pool& p) { return next(p) >= p.current; }, print) == 8);
	CHECK(falsified<Pool>("always moves", shapes, [](const Pool& p) { return next(p) != p.current; }, print) == 8);
}
