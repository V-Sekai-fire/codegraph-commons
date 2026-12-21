/*
 * Worker.h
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

#include "fdbserver/core/CodeGraphInterface.h"
#include "flow/flow.h"

struct ServerDBInfo;

// Runs one CodeGraphServer or CodeGraphIndexer until the manager retires it, no manager answers for a while, or it is
// cancelled.
Future<Void> codeGraphWorker(CodeGraphWorkerInterface interface, Reference<AsyncVar<ServerDBInfo> const> dbInfo);

namespace codegraph {

// Asks the server that holds `shard`, and the next best ones if it does not answer. Fails with server_overloaded if the
// server is busy, or all_alternatives_failed if none answers.
Future<CodeGraphShardReply> askShard(std::vector<CodeGraphWorkerInterface> servers, uint32_t shard);

} // namespace codegraph
