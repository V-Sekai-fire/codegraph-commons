/*
 * Manager.cpp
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

#include "fdbserver/codegraph/Manager.h"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

#include "fdbserver/codegraph/Pool.h"
#include "fdbserver/core/Knobs.h"
#include "fdbserver/core/ProcessClassRecruitment.h"
#include "fdbserver/core/QuietDatabase.h"
#include "fdbserver/core/ServerDBInfo.h"
#include "fdbserver/core/WorkerInterface.h"
#include "flow/CoroUtils.h"
#include "flow/IRandom.h"
#include "flow/Trace.h"
#include "flow/genericactors.h"

namespace codegraph {

namespace {

// How long to wait for a process list or for a process to start a worker, before the next round tries again.
constexpr double RECRUIT_SECONDS = 5.0;

struct Workers {
	CodeGraphWorkerKind kind;
	Pool pool;
	std::map<uint32_t, CodeGraphWorkerInterface> interfaces; // by slot

	Workers(CodeGraphWorkerKind kind, PoolRules rules) : kind(kind), pool(rules, now()) {}

	bool report(const CodeGraphWorkerInterface& worker, uint32_t load) {
		bool keep = pool.report(now(), worker.slot, { worker.id().first(), worker.id().second() }, load);
		if (keep) {
			interfaces[worker.slot] = worker;
		}
		return keep;
	}

	std::vector<CodeGraphWorkerInterface> listed() const {
		std::vector<CodeGraphWorkerInterface> workers;
		for (uint32_t slot : pool.listed()) {
			workers.push_back(interfaces.at(slot));
		}
		return workers;
	}

	std::set<Optional<Standalone<StringRef>>> processes() const {
		std::set<Optional<Standalone<StringRef>>> ids;
		for (const auto& [slot, worker] : interfaces) {
			ids.insert(worker.locality.processId());
		}
		return ids;
	}

	uint32_t freeSlot() const {
		uint32_t slot = 0;
		while (slot == 0 || pool.uses(slot)) {
			slot = deterministicRandom()->randomUInt32();
		}
		return slot;
	}
};

PoolRules rulesFor(CodeGraphWorkerKind kind) {
	bool server = kind == CodeGraphWorkerKind::Server;
	PoolRules rules;
	rules.least = server ? SERVER_KNOBS->CODE_GRAPH_SERVERS_MIN : SERVER_KNOBS->CODE_GRAPH_INDEXERS_MIN;
	rules.most = server ? SERVER_KNOBS->CODE_GRAPH_SERVERS_MAX : SERVER_KNOBS->CODE_GRAPH_INDEXERS_MAX;
	rules.high = server ? SERVER_KNOBS->CODE_GRAPH_SERVER_LOAD_HIGH : SERVER_KNOBS->CODE_GRAPH_INDEXER_LOAD_HIGH;
	rules.low = server ? SERVER_KNOBS->CODE_GRAPH_SERVER_LOAD_LOW : SERVER_KNOBS->CODE_GRAPH_INDEXER_LOAD_LOW;
	rules.deadSeconds = SERVER_KNOBS->CODE_GRAPH_WORKER_DEAD_SECONDS;
	rules.shrinkSeconds = SERVER_KNOBS->CODE_GRAPH_SHRINK_SECONDS;
	rules.drainSeconds = SERVER_KNOBS->CODE_GRAPH_DRAIN_SECONDS;
	rules.graceSeconds = SERVER_KNOBS->CODE_GRAPH_GRACE_SECONDS;
	return rules;
}

struct Manager {
	CodeGraphInterface interface;
	Reference<AsyncVar<ServerDBInfo> const> dbInfo;
	Workers servers{ CodeGraphWorkerKind::Server, rulesFor(CodeGraphWorkerKind::Server) };
	Workers indexers{ CodeGraphWorkerKind::Indexer, rulesFor(CodeGraphWorkerKind::Indexer) };

	Manager(CodeGraphInterface interface, Reference<AsyncVar<ServerDBInfo> const> dbInfo)
	  : interface(interface), dbInfo(dbInfo) {}

	Workers& of(CodeGraphWorkerKind kind) { return kind == CodeGraphWorkerKind::Server ? servers : indexers; }

	Future<Void> hearHeartbeats() {
		while (true) {
			CodeGraphHeartbeatRequest request = co_await interface.heartbeat.getFuture();
			CodeGraphHeartbeatReply reply;
			reply.keep = of(request.worker.kind).report(request.worker, request.load);
			request.reply.send(reply);
		}
	}

	Future<Void> answerStatus() {
		while (true) {
			CodeGraphStatusRequest request = co_await interface.status.getFuture();
			CodeGraphStatusReply reply;
			reply.servers = servers.listed();
			reply.indexers = indexers.listed();
			request.reply.send(reply);
		}
	}

	// Workers report only to the manager in ServerDBInfo. One that was replaced hears nothing, and must not take that
	// for a pool with no workers.
	bool isCurrent() const {
		const Optional<CodeGraphInterface>& current = dbInfo->get().codeGraph;
		return current.present() && current.get().id() == interface.id();
	}

	Future<Void> scale(Workers* workers) {
		for (;; co_await delay(SERVER_KNOBS->CODE_GRAPH_HEARTBEAT_SECONDS)) {
			if (!isCurrent()) {
				continue;
			}
			size_t before = workers->pool.listed().size();
			uint32_t missing = workers->pool.step(now());
			std::erase_if(workers->interfaces, [&](const auto& entry) { return !workers->pool.uses(entry.first); });
			size_t after = workers->pool.listed().size();
			if (missing > 0 || after != before) {
				TraceEvent("CodeGraphPool", interface.id())
				    .detail("Kind", workers->kind)
				    .detail("Before", before)
				    .detail("Listed", after)
				    .detail("Recruiting", missing);
			}
			if (missing > 0) {
				co_await recruit(workers, missing);
			}
		}
	}

	// Starts up to `count` workers, each on a process that has none of this kind.
	Future<Void> recruit(Workers* workers, uint32_t count) {
		Optional<std::vector<WorkerDetails>> processes =
		    co_await timeout(getWorkers(dbInfo, GetWorkersRequest::NON_EXCLUDED_PROCESSES_ONLY), RECRUIT_SECONDS);
		if (!processes.present()) {
			co_return;
		}
		std::set<Optional<Standalone<StringRef>>> taken = workers->processes();
		std::set<Optional<Standalone<StringRef>>> others = (workers == &servers ? indexers : servers).processes();

		// Best first: a process without a worker of the other kind, then the best class, then chance.
		std::vector<std::tuple<bool, bool, recruitment::Fitness, uint32_t, size_t>> choices;
		for (size_t i = 0; i < processes.get().size(); i++) {
			const WorkerDetails& process = processes.get()[i];
			const LocalityData& locality = process.interf.locality;
			recruitment::Fitness fitness =
			    recruitment::machineClassFitness(process.processClass, recruitment::CodeGraph);
			if (fitness < recruitment::ExcludeFit && locality.dcId() == interface.locality.dcId() &&
			    !taken.contains(locality.processId())) {
				choices.emplace_back(others.contains(locality.processId()),
				                     process.degraded,
				                     fitness,
				                     deterministicRandom()->randomUInt32(),
				                     i);
			}
		}
		std::sort(choices.begin(), choices.end());
		if (choices.size() < count) {
			TraceEvent("CodeGraphTooFewProcesses", interface.id())
			    .detail("Kind", workers->kind)
			    .detail("Wanted", count)
			    .detail("Free", choices.size());
		}
		std::vector<Future<Void>> starting;
		for (size_t i = 0; i < std::min<size_t>(count, choices.size()); i++) {
			starting.push_back(start(workers, processes.get()[std::get<4>(choices[i])].interf));
		}
		co_await waitForAll(starting);
	}

	Future<Void> start(Workers* workers, WorkerInterface process) {
		InitializeCodeGraphWorkerRequest request(
		    deterministicRandom()->randomUniqueID(), workers->kind, workers->freeSlot());
		Optional<ErrorOr<CodeGraphWorkerInterface>> started =
		    co_await timeout(process.codeGraphWorker.tryGetReply(request), RECRUIT_SECONDS);
		// If the reply was lost, the worker's own report still adds it.
		if (started.present() && started.get().present()) {
			workers->report(started.get().get(), 0);
		}
	}
};

} // namespace

Future<Void> manageWorkers(CodeGraphInterface interface, Reference<AsyncVar<ServerDBInfo> const> dbInfo) {
	Manager manager(interface, dbInfo);
	co_await (manager.hearHeartbeats() || manager.answerStatus() || manager.scale(&manager.servers) ||
	          manager.scale(&manager.indexers));
}

} // namespace codegraph
