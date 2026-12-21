/*
 * WriterEpoch.cpp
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

#include "fdbserver/codegraph/WriterEpoch.h"

#include "fdbclient/Tuple.h"
#include "fdbserver/codegraph/Kernels.h"

namespace codegraph {

namespace {

// Bump when the stored layout changes incompatibly, so old and new layouts never share a key.
constexpr int64_t LAYOUT_VERSION = 1;

Key writerKey() {
	return Tuple::makeTuple("codegraph"_sr, LAYOUT_VERSION, "writer"_sr).pack();
}

Value encodeClaim(const WriterClaim& claim) {
	return Tuple::makeTuple(claim.epoch, StringRef(claim.owner.toString())).pack();
}

WriterClaim decodeClaim(const ValueRef& value) {
	Tuple tuple = Tuple::unpack(value);
	WriterClaim claim;
	claim.epoch = tuple.getInt(0);
	claim.owner = UID::fromString(tuple.getString(1).toString());
	return claim;
}

uint32_t high(uint64_t value) {
	return value >> 32;
}

uint32_t low(uint64_t value) {
	return static_cast<uint32_t>(value);
}

int64_t nextEpoch(int64_t epoch) {
	uint64_t next = writer_epoch_next_high(high(epoch), low(epoch));
	return static_cast<int64_t>(next << 32 | writer_epoch_next_low(low(epoch)));
}

bool holds(const WriterClaim& claim, const WriterClaim& stored) {
	return writer_claim_holds(high(claim.epoch),
	                          low(claim.epoch),
	                          high(claim.owner.first()),
	                          low(claim.owner.first()),
	                          high(claim.owner.second()),
	                          low(claim.owner.second()),
	                          high(stored.epoch),
	                          low(stored.epoch),
	                          high(stored.owner.first()),
	                          low(stored.owner.first()),
	                          high(stored.owner.second()),
	                          low(stored.owner.second()));
}

Future<Optional<WriterClaim>> readWriterIn(Transaction* transaction) {
	Optional<Value> value = co_await transaction->get(writerKey());
	if (!value.present()) {
		co_return Optional<WriterClaim>();
	}
	co_return decodeClaim(value.get());
}

} // namespace

Future<WriterClaim> claimWriter(Database database, UID owner) {
	Transaction transaction(database);
	while (true) {
		Error failure;
		try {
			Optional<WriterClaim> current = co_await readWriterIn(&transaction);
			// A commit whose result was unknown may have made the claim already.
			if (current.present() && current.get().owner == owner) {
				co_return current.get();
			}
			WriterClaim claim;
			claim.epoch = nextEpoch(current.present() ? current.get().epoch : 0);
			claim.owner = owner;
			transaction.set(writerKey(), encodeClaim(claim));
			co_await transaction.commit();
			co_return claim;
		} catch (Error& error) {
			failure = error;
		}
		co_await transaction.onError(failure);
	}
}

Future<Optional<WriterClaim>> readWriter(Database database) {
	Transaction transaction(database);
	while (true) {
		Error failure;
		try {
			Optional<WriterClaim> current = co_await readWriterIn(&transaction);
			co_return current;
		} catch (Error& error) {
			failure = error;
		}
		co_await transaction.onError(failure);
	}
}

Future<bool> isWriter(Transaction* transaction, WriterClaim claim) {
	Optional<WriterClaim> current = co_await readWriterIn(transaction);
	co_return current.present() && holds(claim, current.get());
}

} // namespace codegraph
