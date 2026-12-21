/*
 * CodeGraph.cpp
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

#include "fdbserver/codegraph/CodeGraph.h"

#include <variant>

#include "fdbclient/NativeAPI.h"
#include "fdbserver/codegraph/Manager.h"
#include "fdbserver/codegraph/WriterEpoch.h"
#include "fdbserver/core/ServerDBInfo.h"
#include "fdbserver/core/WaitFailure.h"
#include "fdbserver/core/WorkerInterface.h"
#include "flow/ActorCollection.h"
#include "flow/Trace.h"

namespace {

// How soon a replaced role notices and stops. Writes are fenced on their own, so this only bounds wasted work.
constexpr double WRITER_CHECK_SECONDS = 5.0;

Future<Void> holdWriterEpoch(Database database, UID id) {
	codegraph::WriterClaim claim = co_await codegraph::claimWriter(database, id);
	TraceEvent("CodeGraphWriterClaimed", id).detail("Epoch", claim.epoch);
	while (true) {
		co_await delay(WRITER_CHECK_SECONDS);
		Optional<codegraph::WriterClaim> current = co_await codegraph::readWriter(database);
		if (!current.present() || !(current.get() == claim)) {
			TraceEvent("CodeGraphWriterReplaced", id).detail("Epoch", claim.epoch);
			co_return;
		}
	}
}

} // namespace

Future<Void> codeGraph(CodeGraphInterface interface, Reference<AsyncVar<ServerDBInfo> const> dbInfo) {
	Database database = openDBOnServer(dbInfo, TaskPriority::DefaultEndpoint, LockAware::True);
	ActorCollection actors;
	TraceEvent("CodeGraphStart", interface.id()).log();
	actors.add(traceRole(Role::CODE_GRAPH, interface.id()));
	actors.add(waitFailureServer(interface.waitFailure.getFuture()));

	try {
		std::variant<Void, HaltCodeGraphRequest, Void, Void> result =
		    co_await race(holdWriterEpoch(database, interface.id()),
		                  interface.haltCodeGraph.getFuture(),
		                  actors.getResult(),
		                  codegraph::manageWorkers(interface, dbInfo));
		if (result.index() == 1) {
			HaltCodeGraphRequest request = std::get<1>(std::move(result));
			request.reply.send(Void());
			TraceEvent("CodeGraphHalted", interface.id()).detail("RequesterID", request.requesterID);
		}
	} catch (Error& error) {
		TraceEvent("CodeGraphError", interface.id()).errorUnsuppressed(error);
		throw;
	}
}
