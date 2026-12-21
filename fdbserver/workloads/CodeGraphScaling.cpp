/*
 * CodeGraphScaling.cpp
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

#include <algorithm>
#include <iterator>
#include <set>

#include "fdbclient/NativeAPI.h"
#include "fdbrpc/simulator.h"
#include "fdbserver/codegraph/Worker.h"
#include "fdbserver/core/Knobs.h"
#include "fdbserver/core/ServerDBInfo.h"
#include "fdbserver/tester/workloads.h"
#include "flow/ActorCollection.h"
#include "flow/IRandom.h"
#include "flow/Trace.h"
#include "flow/genericactors.h"

// One level of the scaling track in design/frontier: the pools of code graph workers hold steady, grow and shrink with
// load, and recover from the loss of a server, an indexer, the manager or the cluster controller. Requests run
// throughout, and every one must be answered, correctly, within `answerSeconds`. contrib/codegraph/frontier/scaling.py
// runs the levels and their controls.
struct CodeGraphScalingWorkload : TestWorkload {
	static constexpr auto NAME = "CodeGraphScaling";
	static constexpr uint32_t SHARDS = 64;

	std::string level;
	double timeoutSeconds, answerSeconds;
	double requestsPerSecond = 5;
	uint64_t answered = 0, refused = 0;

	explicit CodeGraphScalingWorkload(WorkloadContext const& context) : TestWorkload(context) {
		level = getOption(options, "level"_sr, "grow"_sr).toString();
		timeoutSeconds = getOption(options, "timeoutSeconds"_sr, 90.0);
		answerSeconds = getOption(options, "answerSeconds"_sr, 30.0);
	}

	Future<Void> start(Database const&) override { return clientId == 0 ? run(this) : Future<Void>(Void()); }
	Future<bool> check(Database const&) override { return true; }
	void getMetrics(std::vector<PerfMetric>& metrics) override {
		metrics.emplace_back("Answered", answered, Averaged::False);
		metrics.emplace_back("Refused", refused, Averaged::False);
	}

	static std::set<UID> ids(const std::vector<CodeGraphWorkerInterface>& workers) {
		std::set<UID> found;
		for (const CodeGraphWorkerInterface& worker : workers) {
			found.insert(worker.id());
		}
		return found;
	}

	static Future<CodeGraphStatusReply> status(CodeGraphScalingWorkload* self) {
		while (true) {
			Optional<CodeGraphInterface> manager = self->dbInfo->get().codeGraph;
			if (manager.present()) {
				Optional<ErrorOr<CodeGraphStatusReply>> reply =
				    co_await timeout(manager.get().status.tryGetReply(CodeGraphStatusRequest()), 2.0);
				if (reply.present() && reply.get().present()) {
					co_return reply.get().get();
				}
			}
			co_await delay(0.5);
		}
	}

	static Future<Void> askOnce(CodeGraphScalingWorkload* self, std::vector<CodeGraphWorkerInterface> servers) {
		uint32_t shard = deterministicRandom()->randomInt(0, SHARDS);
		double deadline = now() + self->answerSeconds;
		while (now() < deadline) {
			ErrorOr<CodeGraphShardReply> reply = co_await errorOr(codegraph::askShard(servers, shard));
			if (reply.present()) {
				bool known = std::any_of(servers.begin(), servers.end(), [&](const CodeGraphWorkerInterface& server) {
					return server.slot == reply.get().slot;
				});
				if (reply.get().shard != shard || !known) {
					TraceEvent(SevError, "CodeGraphScalingWrongAnswer")
					    .detail("Asked", shard)
					    .detail("Shard", reply.get().shard)
					    .detail("Slot", reply.get().slot);
				}
				self->answered++;
				co_return;
			}
			self->refused++;
			co_await delay(0.5);
			servers = (co_await status(self)).servers;
		}
		TraceEvent(SevError, "CodeGraphScalingUnanswered").detail("Shard", shard);
	}

	// Sends requests at the current rate, with a server list up to a second old, as a real caller would hold.
	static Future<Void> askForever(CodeGraphScalingWorkload* self) {
		ActorCollection asking(false);
		Future<Void> broken = asking.getResult();
		std::vector<CodeGraphWorkerInterface> servers;
		double refreshed = -1;
		while (true) {
			if (servers.empty() || now() - refreshed > 1.0) {
				servers = (co_await status(self)).servers;
				refreshed = now();
			}
			asking.add(askOnce(self, servers));
			co_await (delay(1.0 / self->requestsPerSecond) || broken);
		}
	}

	// Waits until the pools satisfy `done`, and returns them.
	template <class Done>
	static Future<CodeGraphStatusReply> waitFor(CodeGraphScalingWorkload* self, const char* what, Done done) {
		double deadline = now() + self->timeoutSeconds;
		CodeGraphStatusReply pools;
		while (now() < deadline) {
			Optional<CodeGraphStatusReply> current = co_await timeout(status(self), 5.0);
			if (current.present()) {
				pools = current.get();
				if (done(pools)) {
					TraceEvent("CodeGraphScalingReached").detail("What", what);
					co_return pools;
				}
			}
			co_await delay(0.5);
		}
		TraceEvent(SevError, "CodeGraphScalingTimedOut")
		    .detail("What", what)
		    .detail("Servers", pools.servers.size())
		    .detail("Indexers", pools.indexers.size());
		throw timed_out();
	}

	static bool atLeast(const CodeGraphStatusReply& pools) {
		return pools.servers.size() == SERVER_KNOBS->CODE_GRAPH_SERVERS_MIN &&
		       pools.indexers.size() == SERVER_KNOBS->CODE_GRAPH_INDEXERS_MIN;
	}

	static void reboot(NetworkAddress address) {
		ISimulator::ProcessInfo* process = g_simulator->getProcessByAddress(address);
		TraceEvent("CodeGraphScalingReboot").detail("Address", address);
		g_simulator->rebootProcess(process, ISimulator::KillType::RebootProcess);
	}

	// After the processes at `addresses` are lost: the pools fill up again without their workers, keep all of the
	// others, and start no more new ones than were lost.
	static Future<Void> recovers(CodeGraphScalingWorkload* self,
	                             CodeGraphStatusReply before,
	                             std::set<NetworkAddress> addresses) {
		std::set<UID> lost, kept, added;
		for (const std::vector<CodeGraphWorkerInterface>& pool : { before.servers, before.indexers }) {
			for (const CodeGraphWorkerInterface& worker : pool) {
				(addresses.contains(worker.address()) ? lost : kept).insert(worker.id());
			}
		}
		co_await waitFor(self, "recovery", [&](const CodeGraphStatusReply& pools) {
			std::set<UID> listed = ids(pools.servers);
			listed.merge(ids(pools.indexers));
			std::copy_if(listed.begin(), listed.end(), std::inserter(added, added.end()), [&](UID id) {
				return !lost.contains(id) && !kept.contains(id);
			});
			return atLeast(pools) && std::includes(listed.begin(), listed.end(), kept.begin(), kept.end()) &&
			       std::none_of(lost.begin(), lost.end(), [&](UID id) { return listed.contains(id); });
		});
		if (added.size() > lost.size()) {
			TraceEvent(SevError, "CodeGraphScalingNeedless").detail("Added", added.size()).detail("Lost", lost.size());
		}
	}

	static Future<Void> play(CodeGraphScalingWorkload* self) {
		CodeGraphStatusReply before = co_await waitFor(self, "start", atLeast);
		if (self->level == "steady") {
			// Nothing happens but requests, and nobody may come or go.
			co_await delay(30.0);
			co_await recovers(self, before, {});
		} else if (self->level == "grow" || self->level == "shrink") {
			// Over the threshold for each server even when all of them run.
			self->requestsPerSecond =
			    1.5 * SERVER_KNOBS->CODE_GRAPH_SERVER_LOAD_HIGH * SERVER_KNOBS->CODE_GRAPH_SERVERS_MAX;
			CodeGraphStatusReply grown = co_await waitFor(self, "growth", [](const CodeGraphStatusReply& pools) {
				return pools.servers.size() == SERVER_KNOBS->CODE_GRAPH_SERVERS_MAX;
			});
			std::set<Optional<Standalone<StringRef>>> processes;
			for (const CodeGraphWorkerInterface& server : grown.servers) {
				processes.insert(server.locality.processId());
			}
			ASSERT_EQ(processes.size(), grown.servers.size());
			if (self->level == "shrink") {
				self->requestsPerSecond = 5;
				co_await waitFor(self, "shrinking", atLeast);
			}
		} else if (self->level == "lose_server" || self->level == "lose_indexer") {
			const auto& pool = self->level == "lose_server" ? before.servers : before.indexers;
			NetworkAddress address = deterministicRandom()->randomChoice(pool).address();
			reboot(address);
			co_await recovers(self, before, { address });
		} else if (self->level == "lose_manager") {
			CodeGraphInterface manager = self->dbInfo->get().codeGraph.get();
			co_await errorOr(manager.haltCodeGraph.tryGetReply(HaltCodeGraphRequest(manager.id())));
			while (!self->dbInfo->get().codeGraph.present() || self->dbInfo->get().codeGraph.get() == manager) {
				co_await self->dbInfo->onChange();
			}
			// Nothing was lost, so the new manager must end up with the same workers.
			co_await recovers(self, before, {});
		} else if (self->level == "lose_controller") {
			// The manager goes too, so that the new controller has to find a new one.
			CodeGraphInterface manager = self->dbInfo->get().codeGraph.get();
			std::set<NetworkAddress> addresses{ self->dbInfo->get().clusterInterface.address(), manager.address() };
			std::for_each(addresses.begin(), addresses.end(), reboot);
			while (!self->dbInfo->get().codeGraph.present() || self->dbInfo->get().codeGraph.get() == manager) {
				co_await self->dbInfo->onChange();
			}
			co_await recovers(self, before, addresses);
		} else {
			ASSERT(false); // unknown level
		}
		// Long enough for a late change to show as a failed request.
		co_await delay(SERVER_KNOBS->CODE_GRAPH_DRAIN_SECONDS + 5.0);
	}

	static Future<Void> run(CodeGraphScalingWorkload* self) {
		if (!g_network->isSimulated()) {
			co_return;
		}
		co_await (timeoutError(play(self), 5 * self->timeoutSeconds) || askForever(self));
		ASSERT(self->answered > 0);
		TraceEvent("CodeGraphScalingPassed")
		    .detail("Level", self->level)
		    .detail("Answered", self->answered)
		    .detail("Refused", self->refused);
	}
};

WorkloadFactory<CodeGraphScalingWorkload> CodeGraphScalingWorkloadFactory(UntrustedMode::False);
