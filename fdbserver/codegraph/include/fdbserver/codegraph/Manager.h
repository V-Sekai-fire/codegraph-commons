/*
 * Manager.h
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

namespace codegraph {

// Runs the servers and indexers of the CodeGraph role `manager`: hears from them, recruits, and retires. Never returns.
Future<Void> manageWorkers(CodeGraphInterface manager, Reference<AsyncVar<ServerDBInfo> const> dbInfo);

} // namespace codegraph
