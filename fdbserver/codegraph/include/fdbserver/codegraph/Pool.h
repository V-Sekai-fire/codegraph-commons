/*
 * Pool.h
 *
 * This source file is part of the FoundationDB open source project
 *
 * Copyright 2013-2026 Apple Inc. and the FoundationDB project authors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The decisions about one pool of code graph workers: who is in it, how many to recruit, and who should leave. It does
// no waiting and no messaging, and includes nothing from Flow, so contrib/codegraph/properties can test it alone.

namespace codegraph {

struct PoolRules {
	// How many workers to run.
	uint32_t least = 1;
	uint32_t most = 1;
	// The pool grows when the load for each worker is over `high`, and shrinks when one worker fewer would still have
	// less than `low` each.
	uint32_t high = 1;
	uint32_t low = 1;
	// A worker silent for this long is gone.
	double deadSeconds = 0;
	// The load must stay low for this long before a worker leaves.
	double shrinkSeconds = 0;
	// A leaving worker is no longer listed, but serves for this long, while others still hold the old list.
	double drainSeconds = 0;
	// A new manager first waits this long for the workers of the last one to report.
	double graceSeconds = 0;
};

class Pool {
public:
	using Id = std::pair<uint64_t, uint64_t>;

	Pool(PoolRules rules, double now);

	// A worker reports. `slot` is the number that place_pick knows it by, never 0. Returns whether it should keep
	// running.
	bool report(double now, uint32_t slot, Id id, uint32_t load);

	// Drops silent workers and starts a leave if the pool is too large. Returns how many workers to recruit.
	uint32_t step(double now);

	// The slots that should be given work, in order.
	std::vector<uint32_t> listed() const;

	bool uses(uint32_t slot) const { return members.contains(slot); }

private:
	struct Member {
		Id id;
		uint32_t load;
		double lastReport;
		std::optional<double> leaving; // since when
	};

	void startLeaving(double now, uint32_t count);

	PoolRules rules;
	double started;
	std::optional<double> lowSince;
	std::map<uint32_t, Member> members;
};

} // namespace codegraph
