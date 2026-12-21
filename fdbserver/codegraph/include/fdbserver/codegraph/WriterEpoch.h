/*
 * WriterEpoch.h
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

#include "fdbclient/NativeAPI.h"

// The fence between two CodeGraph roles that overlap, which happens when the cluster controller replaces one it
// cannot reach. Only the newest claim may change the stored graph.
namespace codegraph {

struct WriterClaim {
	int64_t epoch = 0;
	UID owner;

	bool operator==(const WriterClaim& other) const { return epoch == other.epoch && owner == other.owner; }
};

// Makes `owner` the writer, with an epoch above every earlier one.
Future<WriterClaim> claimWriter(Database database, UID owner);

// The current writer, if there has ever been one.
Future<Optional<WriterClaim>> readWriter(Database database);

// True while `claim` is the current writer. A transaction that changes the graph must call this and write only on
// true: the read conflicts with a later claim, so the commit fails if another role takes over first.
Future<bool> isWriter(Transaction* transaction, WriterClaim claim);

} // namespace codegraph
