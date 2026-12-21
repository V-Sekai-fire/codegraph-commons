/*
 * Http.h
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

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// The rules of the code graph's HTTP endpoint: what a request must look like, and which requests are refused. It does no
// waiting and no networking, and includes nothing from Flow, so contrib/codegraph/properties can test it alone.
//
// This is not fdbrpc/HTTP.h, which reads a whole body before anybody can check who sent it, and writes the headers of a
// malformed request, the token among them, to the trace files.

namespace codegraph {

struct HttpRequest {
	std::string method;
	std::string path;
	std::string token; // of an "Authorization: Bearer" header, else empty
	std::optional<uint64_t> bodyBytes; // from Content-Length
	bool encoded = false; // has a Transfer-Encoding, which is not supported
	bool fromBrowser = false; // has an Origin
	bool close = false; // the client wants the connection closed afterwards
};

struct HttpHead {
	// 0 when more bytes are needed, 200 when `request` is complete, else the status to refuse the connection with.
	int status = 0;
	size_t bytes = 0; // the length of the head, after which the body starts
	HttpRequest request;
};

constexpr size_t HTTP_HEAD_BYTES = 16 * 1024;
constexpr size_t HTTP_TOKEN_BYTES = 32; // the least a token may have

// Reads the request line and headers at the start of `received`.
HttpHead readHead(std::string_view received);

// The token in a token file: its text without white space around it. Nothing if it is short or has other characters
// than visible ASCII, since such a token could not be sent, or could be guessed.
std::optional<std::string> tokenFromFile(std::string_view text);

// Compares in a time that depends only on the lengths.
bool sameToken(std::string_view given, std::string_view expected);

// The status to refuse a request with before its body is read, or 0 to go on. Whoever has no valid token learns only that.
int refusal(const HttpRequest& request, std::string_view expectedToken, uint64_t mostBodyBytes);

// A complete response. An empty body is allowed.
std::string httpResponse(int status, std::string_view json, bool close);

} // namespace codegraph
