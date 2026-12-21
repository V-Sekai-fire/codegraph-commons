/*
 * Pool.cpp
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

#include "fdbserver/codegraph/Pool.h"

#include <algorithm>
#include <limits>

#include "fdbserver/codegraph/Kernels.h"

namespace codegraph {

Pool::Pool(PoolRules given, double now) : rules(given), started(now) {
	// scale_next needs least <= most, low <= high, and most * high within 32 bits.
	rules.most = std::max(rules.most, 1u);
	rules.least = std::min(rules.least, rules.most);
	rules.high = std::clamp(rules.high, 1u, std::numeric_limits<uint32_t>::max() / rules.most);
	rules.low = std::min(rules.low, rules.high);
}

bool Pool::report(double now, uint32_t slot, Id id, uint32_t load) {
	if (slot == 0) {
		return false;
	}
	auto [found, added] = members.try_emplace(slot, Member{ id, load, now, {} });
	Member& member = found->second;
	if (member.id != id) {
		return false; // Another worker has this slot.
	}
	member.load = load;
	member.lastReport = now;
	return !member.leaving || now - *member.leaving < rules.drainSeconds;
}

uint32_t Pool::step(double now) {
	std::erase_if(members, [&](const auto& entry) { return now - entry.second.lastReport > rules.deadSeconds; });
	if (now - started < rules.graceSeconds) {
		return 0;
	}

	uint64_t load = 0;
	uint32_t count = 0;
	for (const auto& [slot, member] : members) {
		load += member.load;
		count += member.leaving ? 0 : 1;
	}
	uint32_t capped = std::min<uint64_t>(load, std::numeric_limits<uint32_t>::max());
	uint32_t wanted = scale_next(count, capped, rules.high, rules.low, rules.least, rules.most);

	if (count > rules.most) {
		startLeaving(now, count - wanted);
		return 0;
	}
	if (wanted >= count) {
		lowSince.reset();
		uint32_t missing = wanted - count;
		// A worker that is leaving but has not been told to stop is cheaper to keep than a new one.
		for (auto& [slot, member] : members) {
			if (missing > 0 && member.leaving && now - *member.leaving < rules.drainSeconds) {
				member.leaving.reset();
				missing--;
			}
		}
		return missing;
	}
	if (!lowSince) {
		lowSince = now;
	}
	if (now - *lowSince >= rules.shrinkSeconds) {
		startLeaving(now, count - wanted);
		lowSince = now;
	}
	return 0;
}

std::vector<uint32_t> Pool::listed() const {
	std::vector<uint32_t> slots;
	for (const auto& [slot, member] : members) {
		if (!member.leaving) {
			slots.push_back(slot);
		}
	}
	return slots;
}

void Pool::startLeaving(double now, uint32_t count) {
	for (; count > 0; count--) {
		Member* idlest = nullptr;
		for (auto& [slot, member] : members) {
			if (!member.leaving && (!idlest || member.load < idlest->load)) {
				idlest = &member;
			}
		}
		if (!idlest) {
			return;
		}
		idlest->leaving = now;
	}
}

} // namespace codegraph
