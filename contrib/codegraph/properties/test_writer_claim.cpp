#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "property.h"

#include "fdbserver/codegraph/Kernels.h"

// The model: a claim is one 64-bit epoch and a 128-bit owner, and two claims are the same when all of it is.
struct Claim {
	uint64_t epoch, first, second;
	bool operator==(const Claim&) const = default;
};
struct Pair {
	Claim mine, stored;
};

static uint32_t high(uint64_t value) {
	return static_cast<uint32_t>(value >> 32);
}
static uint32_t low(uint64_t value) {
	return static_cast<uint32_t>(value);
}

static bool claimHolds(const Pair& p) {
	const Claim &a = p.mine, &b = p.stored;
	return writer_claim_holds(high(a.epoch),
	                          low(a.epoch),
	                          high(a.first),
	                          low(a.first),
	                          high(a.second),
	                          low(a.second),
	                          high(b.epoch),
	                          low(b.epoch),
	                          high(b.first),
	                          low(b.first),
	                          high(b.second),
	                          low(b.second));
}

static void print(std::ostream& out, const Pair& p) {
	out << std::hex << p.mine.epoch << "," << p.mine.first << "," << p.mine.second << " against " << p.stored.epoch
	    << "," << p.stored.first << "," << p.stored.second << std::dec;
}

// Half the time both claims are the same; otherwise one bit of one part of one of them is flipped.
static Pair pairOf(witness::RNG& rng, Claim claim) {
	Pair p{ claim, claim };
	if (rng.int_range(0, 1)) {
		uint64_t bit = 1ull << rng.int_range(0, 63);
		int part = rng.int_range(0, 2);
		Claim& changed = rng.int_range(0, 1) ? p.mine : p.stored;
		(part == 0 ? changed.epoch : part == 1 ? changed.first : changed.second) ^= bit;
	}
	return p;
}

// An epoch within two of a multiple of 2^32, where the low word carries, in the range the shape asks for.
static uint64_t epochNearCarry(witness::RNG& rng, uint32_t leastHigh, uint32_t mostHigh) {
	uint64_t base = static_cast<uint64_t>(rng.uint_range(leastHigh, mostHigh)) << 32;
	return base - 3 + rng.uint_range(0, 5);
}

template <class Owner>
static Shape<Pair> shape(const char* name, uint32_t leastHigh, uint32_t mostHigh, Owner owner) {
	return { name, [=](witness::RNG& rng, const witness::Level&) {
		        auto [first, second] = owner(rng);
		        return pairOf(rng, { epochNearCarry(rng, leastHigh, mostHigh), first, second });
		    } };
}

using Owner = std::pair<uint64_t, uint64_t>;
static Owner anyOwner(witness::RNG& rng) {
	return { rng.next_u64(), rng.next_u64() };
}

static const Shapes<Pair> shapes = { {
	shape("first carry", 1, 1, anyOwner),
	shape("early epochs", 1, 100, anyOwner),
	shape("sign bit of the epoch", 0x80000000, 0x80000000, anyOwner),
	shape("last epochs", 0xfffffff0, 0xffffffff, anyOwner),
	shape("any epoch", 1, 0xffffffff, anyOwner),
	shape("owner of zeros", 1, 1000, [](witness::RNG&) { return Owner{ 0, 0 }; }),
	shape("owner of ones", 1, 1000, [](witness::RNG&) { return Owner{ ~0ull, ~0ull }; }),
	shape("halves of the owner equal",
	      1,
	      1000,
	      [](witness::RNG& rng) {
	          uint64_t half = rng.next_u64();
	          return Owner{ half, half };
	      }),
} };

TEST_CASE("a claim holds exactly for the stored claim") {
	CHECK(falsified<Pair>(
	          "holds exactly for the stored claim",
	          shapes,
	          [](const Pair& p) { return claimHolds(p) == (p.mine == p.stored); },
	          print) == 0);
}

TEST_CASE("the next epoch") {
	CHECK(falsified<Pair>(
	          "the next epoch is one more",
	          shapes,
	          [](const Pair& p) {
		          uint64_t e = p.mine.epoch;
		          uint64_t next = static_cast<uint64_t>(writer_epoch_next_high(high(e), low(e))) << 32 |
		                          writer_epoch_next_low(low(e));
		          return next == e + 1;
	          },
	          print) == 0);
}

TEST_CASE("every shape reaches both answers and the carry") {
	CHECK(falsified<Pair>("no claim holds", shapes, [](const Pair& p) { return !claimHolds(p); }, print) == 8);
	CHECK(falsified<Pair>("every claim holds", shapes, claimHolds, print) == 8);
	CHECK(falsified<Pair>(
	          "the low word never carries",
	          shapes,
	          [](const Pair& p) { return low(p.mine.epoch) != 0xffffffff; },
	          print) == 8);
}
