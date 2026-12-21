/*
 * CodeGraphInterface.h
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

#include "fdbclient/FDBTypes.h"
#include "fdbrpc/Locality.h"
#include "fdbrpc/fdbrpc.h"
#include "flow/serialize.h"

// How the cluster controller watches and retires the CodeGraph role, and how that role runs its workers. This stays out
// of fdbclient so that the client library is Apple's, byte for byte.
struct CodeGraphInterface {
	constexpr static FileIdentifier file_identifier = 15820441;
	RequestStream<ReplyPromise<Void>> waitFailure;
	RequestStream<struct HaltCodeGraphRequest> haltCodeGraph;
	RequestStream<struct CodeGraphHeartbeatRequest> heartbeat;
	RequestStream<struct CodeGraphStatusRequest> status;
	struct LocalityData locality;
	UID myId;

	CodeGraphInterface() = default;
	explicit CodeGraphInterface(const struct LocalityData& locality, UID id) : locality(locality), myId(id) {}

	void initEndpoints() {}
	UID id() const { return myId; }
	NetworkAddress address() const { return waitFailure.getEndpoint().getPrimaryAddress(); }
	bool operator==(const CodeGraphInterface& other) const { return id() == other.id(); }
	bool operator!=(const CodeGraphInterface& other) const { return !(*this == other); }

	template <class Archive>
	void serialize(Archive& ar) {
		serializer(ar, waitFailure, haltCodeGraph, locality, myId, heartbeat, status);
	}
};

struct HaltCodeGraphRequest {
	constexpr static FileIdentifier file_identifier = 15820442;
	UID requesterID;
	ReplyPromise<Void> reply;

	HaltCodeGraphRequest() = default;
	explicit HaltCodeGraphRequest(UID requesterID) : requesterID(requesterID) {}

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, requesterID, reply);
	}
};

enum class CodeGraphWorkerKind : uint8_t {
	Server, // answers queries from shards in memory
	Indexer, // parses files
};

struct CodeGraphWorkerInterface {
	constexpr static FileIdentifier file_identifier = 15820444;
	CodeGraphWorkerKind kind = CodeGraphWorkerKind::Server;
	uint32_t slot = 0; // what place_pick knows this worker by; never 0 in a running worker
	UID myId;
	struct LocalityData locality;
	RequestStream<struct CodeGraphShardRequest> shard;

	CodeGraphWorkerInterface() = default;
	CodeGraphWorkerInterface(CodeGraphWorkerKind kind, uint32_t slot, UID id, const struct LocalityData& locality)
	  : kind(kind), slot(slot), myId(id), locality(locality) {}

	UID id() const { return myId; }
	NetworkAddress address() const { return shard.getEndpoint().getPrimaryAddress(); }
	bool operator==(const CodeGraphWorkerInterface& other) const { return id() == other.id(); }

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, kind, slot, myId, locality, shard);
	}
};

struct CodeGraphShardReply {
	constexpr static FileIdentifier file_identifier = 15820446;
	uint32_t shard = 0;
	uint32_t slot = 0; // of the server that answered

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, shard, slot);
	}
};

// Fails with server_overloaded when too many requests already wait for this shard.
struct CodeGraphShardRequest {
	constexpr static FileIdentifier file_identifier = 15820445;
	uint32_t shard = 0;
	ReplyPromise<CodeGraphShardReply> reply;

	CodeGraphShardRequest() = default;
	explicit CodeGraphShardRequest(uint32_t shard) : shard(shard) {}

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, shard, reply);
	}
};

struct CodeGraphHeartbeatReply {
	constexpr static FileIdentifier file_identifier = 15820450;
	bool keep = false; // whether the worker should keep running

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, keep);
	}
};

// A worker reports to the manager.
struct CodeGraphHeartbeatRequest {
	constexpr static FileIdentifier file_identifier = 15820447;
	CodeGraphWorkerInterface worker;
	uint32_t load = 0;
	ReplyPromise<CodeGraphHeartbeatReply> reply;

	CodeGraphHeartbeatRequest() = default;
	CodeGraphHeartbeatRequest(const CodeGraphWorkerInterface& worker, uint32_t load) : worker(worker), load(load) {}

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, worker, load, reply);
	}
};

struct CodeGraphStatusReply {
	constexpr static FileIdentifier file_identifier = 15820449;
	std::vector<CodeGraphWorkerInterface> servers;
	std::vector<CodeGraphWorkerInterface> indexers;

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, servers, indexers);
	}
};

// Asks the manager which workers to use.
struct CodeGraphStatusRequest {
	constexpr static FileIdentifier file_identifier = 15820448;
	ReplyPromise<CodeGraphStatusReply> reply;

	template <class Ar>
	void serialize(Ar& ar) {
		serializer(ar, reply);
	}
};
