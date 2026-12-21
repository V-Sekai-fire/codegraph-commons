/*
 * Kernels.h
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

// The integer kernels generated from fdbserver/codegraph/lean. Include them only through this header: they are C, and
// C++ has no `restrict`.
#define restrict __restrict
extern "C" {
#include "fdbserver/codegraph/place_gen.h"
#include "fdbserver/codegraph/scale_gen.h"
#include "fdbserver/codegraph/writer_claim_gen.h"
}
#undef restrict
