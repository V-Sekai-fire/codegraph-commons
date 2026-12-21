/*
 * CodeGraphGate.cpp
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

#include "fdbclient/NativeAPI.h"
#include "fdbserver/codegraph/WriterEpoch.h"
#include "fdbserver/core/ServerDBInfo.h"
#include "fdbserver/tester/workloads.h"
#include "flow/Trace.h"

// Checks that the cluster recruits a CodeGraph role which claims the writer epoch, and that halting it brings up
// another with a higher epoch. CodeGraphGate-control.toml runs this with the role disabled and must fail.
struct CodeGraphGateWorkload : TestWorkload {
	static constexpr auto NAME = "CodeGraphGate";

	double timeoutSeconds;

	explicit CodeGraphGateWorkload(WorkloadContext const& context) : TestWorkload(context) {
		timeoutSeconds = getOption(options, "timeoutSeconds"_sr, 120.0);
	}

	Future<Void> start(Database const& database) override {
		return clientId == 0 ? run(this, database) : Future<Void>(Void());
	}
	Future<bool> check(Database const&) override { return true; }
	void getMetrics(std::vector<PerfMetric>&) override {}

	// Waits until the role in ServerDBInfo is also the stored writer, with an epoch above `previousEpoch`.
	static Future<codegraph::WriterClaim> waitForWriter(CodeGraphGateWorkload* self,
	                                                    Database database,
	                                                    int64_t previousEpoch) {
		double deadline = now() + self->timeoutSeconds;
		while (now() < deadline) {
			Optional<codegraph::WriterClaim> writer = co_await codegraph::readWriter(database);
			Optional<CodeGraphInterface> role = self->dbInfo->get().codeGraph;
			if (role.present() && writer.present() && writer.get().owner == role.get().id() &&
			    writer.get().epoch > previousEpoch) {
				co_return writer.get();
			}
			co_await delay(1.0);
		}
		TraceEvent(SevError, "CodeGraphGateNoWriter")
		    .detail("RolePresent", self->dbInfo->get().codeGraph.present())
		    .detail("PreviousEpoch", previousEpoch);
		throw timed_out();
	}

	static Future<Void> run(CodeGraphGateWorkload* self, Database database) {
		codegraph::WriterClaim first = co_await waitForWriter(self, database, 0);

		// The role may be replaced on its own before the halt arrives, which is a handover too.
		Optional<CodeGraphInterface> role = self->dbInfo->get().codeGraph;
		if (role.present()) {
			ErrorOr<Void> halted = co_await role.get().haltCodeGraph.tryGetReply(HaltCodeGraphRequest(first.owner));
			TraceEvent("CodeGraphGateHalted").detail("Replied", halted.present());
		}

		codegraph::WriterClaim second = co_await waitForWriter(self, database, first.epoch);
		TraceEvent("CodeGraphGatePassed")
		    .detail("FirstEpoch", first.epoch)
		    .detail("SecondEpoch", second.epoch)
		    .detail("SecondOwner", second.owner);

		// The first claim must no longer be able to write.
		Transaction transaction(database);
		while (true) {
			Error failure;
			try {
				bool stillWriter = co_await codegraph::isWriter(&transaction, first);
				ASSERT(!stillWriter);
				co_return;
			} catch (Error& error) {
				failure = error;
			}
			co_await transaction.onError(failure);
		}
	}
};

WorkloadFactory<CodeGraphGateWorkload> CodeGraphGateWorkloadFactory(UntrustedMode::False);
