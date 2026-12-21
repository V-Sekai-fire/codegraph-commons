/*
 * Worker.cpp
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

#include "fdbserver/codegraph/Worker.h"

#include <algorithm>
#include <map>
#include <memory>
#include <variant>

#include "fdbclient/NativeAPI.h"
#include "fdbserver/codegraph/Kernels.h"
#include "fdbserver/codegraph/WriterEpoch.h"
#include "fdbserver/core/Knobs.h"
#include "fdbserver/core/ServerDBInfo.h"
#include "fdbserver/core/WorkerInterface.h"
#include "flow/CoroUtils.h"
#include "flow/Trace.h"
#include "flow/genericactors.h"

namespace {

// One shard in memory and the requests that wait for it. It loads on first use, and ends when unused for a while.
class Shard : NonCopyable {
public:
	Shard(Database database, uint32_t shard, uint32_t slot) : running(run(this, database, shard, slot)) {}

	bool ended() const { return running.isReady(); }

	void accept(const CodeGraphShardRequest& request) {
		if (waiting >= SERVER_KNOBS->CODE_GRAPH_SHARD_QUEUE) {
			CODE_PROBE(true, "Code graph shard refused a request because its queue is full");
			request.reply.sendError(server_overloaded());
			return;
		}
		waiting++;
		requests.send(request);
	}

private:
	static Future<Void> run(Shard* self, Database database, uint32_t shard, uint32_t slot) {
		// Stands for loading the shard's graph, until there is a store to load it from.
		co_await codegraph::readWriter(database);
		while (true) {
			std::variant<CodeGraphShardRequest, Void> next =
			    co_await race(self->requests.getFuture(), delay(SERVER_KNOBS->CODE_GRAPH_SHARD_IDLE_SECONDS));
			if (next.index() == 1) {
				if (self->waiting > 0) {
					continue;
				}
				co_return;
			}
			self->waiting--;
			CodeGraphShardReply reply;
			reply.shard = shard;
			reply.slot = slot;
			std::get<0>(next).reply.send(reply);
		}
	}

	PromiseStream<CodeGraphShardRequest> requests;
	int waiting = 0;
	Future<Void> running; // last, so that it is cancelled before the rest is destroyed
};

struct Worker {
	CodeGraphWorkerInterface interface;
	Reference<AsyncVar<ServerDBInfo> const> dbInfo;
	Database database;
	std::map<uint32_t, std::unique_ptr<Shard>> shards;
	uint64_t requests = 0; // since the last report

	Worker(CodeGraphWorkerInterface interface, Reference<AsyncVar<ServerDBInfo> const> dbInfo)
	  : interface(interface), dbInfo(dbInfo),
	    database(openDBOnServer(dbInfo, TaskPriority::DefaultEndpoint, LockAware::True)) {}

	// Any server answers for any shard, since a caller may hold an older list than the manager.
	Future<Void> serveShards() {
		while (true) {
			CodeGraphShardRequest request = co_await interface.shard.getFuture();
			requests++;
			std::unique_ptr<Shard>& shard = shards[request.shard];
			if (!shard || shard->ended()) {
				shard = std::make_unique<Shard>(database, request.shard, interface.slot);
			}
			shard->accept(request);
		}
	}

	// Returns when this worker should stop.
	Future<Void> report() {
		double lastAnswer = now();
		double lastReport = now();
		while (now() - lastAnswer < SERVER_KNOBS->CODE_GRAPH_ORPHAN_SECONDS) {
			co_await delay(SERVER_KNOBS->CODE_GRAPH_HEARTBEAT_SECONDS);
			std::erase_if(shards, [](const auto& entry) { return entry.second->ended(); });
			uint32_t load = requests / std::max(now() - lastReport, 0.001);
			requests = 0;
			lastReport = now();
			Optional<CodeGraphInterface> manager = dbInfo->get().codeGraph;
			if (!manager.present()) {
				continue;
			}
			Optional<ErrorOr<CodeGraphHeartbeatReply>> answer =
			    co_await timeout(manager.get().heartbeat.tryGetReply(CodeGraphHeartbeatRequest(interface, load)),
			                     SERVER_KNOBS->CODE_GRAPH_HEARTBEAT_SECONDS);
			if (answer.present() && answer.get().present()) {
				if (!answer.get().get().keep) {
					TraceEvent("CodeGraphWorkerRetired", interface.id()).detail("Manager", manager.get().id());
					co_return;
				}
				lastAnswer = now();
			}
		}
		TraceEvent("CodeGraphWorkerOrphaned", interface.id()).log();
	}
};

} // namespace

Future<Void> codeGraphWorker(CodeGraphWorkerInterface interface, Reference<AsyncVar<ServerDBInfo> const> dbInfo) {
	const Role& role =
	    interface.kind == CodeGraphWorkerKind::Server ? Role::CODE_GRAPH_SERVER : Role::CODE_GRAPH_INDEXER;
	TraceEvent("CodeGraphWorkerStart", interface.id()).detail("Kind", interface.kind).detail("Slot", interface.slot);
	Worker worker(interface, dbInfo);
	co_await (worker.report() || worker.serveShards() || traceRole(role, interface.id()));
}

namespace codegraph {

Future<CodeGraphShardReply> askShard(std::vector<CodeGraphWorkerInterface> servers, uint32_t shard) {
	while (!servers.empty()) {
		std::vector<uint32_t> slots;
		for (const CodeGraphWorkerInterface& server : servers) {
			slots.push_back(server.slot);
		}
		uint32_t slot = place_pick(shard, slots.size(), slots.data());
		auto chosen = std::find(slots.begin(), slots.end(), slot) - slots.begin();
		ErrorOr<CodeGraphShardReply> reply = co_await servers[chosen].shard.tryGetReply(CodeGraphShardRequest(shard));
		if (reply.present()) {
			co_return reply.get();
		}
		if (reply.getError().code() == error_code_server_overloaded) {
			throw reply.getError();
		}
		servers.erase(servers.begin() + chosen);
	}
	throw all_alternatives_failed();
}

} // namespace codegraph
