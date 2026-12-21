#pragma once

#include <array>
#include <cstdint>
#include <iostream>
#include <string>

#include "witness/doctest.h"

// A property is tried on eight input shapes, each over witness's whole ladder. A shape is a generator, chosen for the
// situation it creates.
template <class T>
struct Shape {
	const char* name;
	witness::Generator<T> make;
};

template <class T>
using Shapes = std::array<Shape<T>, 8>;

// How many shapes falsify `property`. Prints the line that the planted tests match, and each counterexample.
template <class T>
int falsified(const char* property,
              const Shapes<T>& shapes,
              std::function<bool(const T&)> holds,
              std::function<void(std::ostream&, const T&)> print) {
	int64_t wanted = 0;
	for (const witness::Level& level : witness::DEFAULT_LADDER) {
		wanted += level.num_inst;
	}
	int found = 0;
	for (const Shape<T>& shape : shapes) {
		witness::Shrinker<T> shrink = &witness::no_shrink<T>;
		witness::Trial trial = witness::resolve<T>(property, shape.make, holds, shrink, print);
		if (trial.outcome == witness::Outcome::FOUND) {
			found++;
			std::cout << shape.name << ": " << trial.message << "\n";
		} else {
			// witness also reports success when every input was skipped, which would check nothing.
			REQUIRE(witness::ctx().trials_counted == wanted);
		}
	}
	std::cout << property << ": falsified on " << found << "/8 shapes\n";
	return found;
}

// `value` moved by at most two either way, so that thresholds are met exactly, just missed and just passed.
inline uint32_t near(witness::RNG& rng, uint64_t value) {
	int64_t moved = static_cast<int64_t>(value) + rng.int_range(-2, 2);
	return static_cast<uint32_t>(std::clamp<int64_t>(moved, 0, 0xffffffffLL));
}
