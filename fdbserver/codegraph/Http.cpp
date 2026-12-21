/*
 * Http.cpp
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

#include "fdbserver/codegraph/Http.h"

#include <algorithm>
#include <charconv>

namespace codegraph {

namespace {

bool isVisible(char c) {
	return c > ' ' && c < 0x7f;
}

// The characters of a header name or a method.
bool isName(std::string_view text) {
	return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) {
		return isVisible(c) && std::string_view("\"(),/:;<=>?@[\\]{}").find(c) == std::string_view::npos;
	});
}

bool sameWord(std::string_view left, std::string_view right) {
	auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
	return std::equal(left.begin(), left.end(), right.begin(), right.end(), [&](char a, char b) {
		return lower(a) == lower(b);
	});
}

std::string_view trim(std::string_view text, std::string_view spaces) {
	size_t first = text.find_first_not_of(spaces);
	if (first == std::string_view::npos) {
		return {};
	}
	return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

// Returns the status: 200 if the line is a good request line.
int readRequestLine(std::string_view line, HttpRequest& request) {
	size_t first = line.find(' ');
	size_t last = line.rfind(' ');
	if (first == std::string_view::npos || first == last) {
		return 400;
	}
	std::string_view method = line.substr(0, first);
	std::string_view path = line.substr(first + 1, last - first - 1);
	if (!isName(method) || path.empty() || path[0] != '/' || !std::all_of(path.begin(), path.end(), isVisible)) {
		return 400;
	}
	if (line.substr(last + 1) != "HTTP/1.1") {
		return 505;
	}
	request.method = method;
	request.path = path;
	return 200;
}

// Returns false if the header is malformed, or given twice where that could be read in two ways.
bool readHeader(std::string_view line, HttpRequest& request, bool& authorized) {
	size_t colon = line.find(':');
	if (colon == std::string_view::npos || !isName(line.substr(0, colon))) {
		return false;
	}
	std::string_view name = line.substr(0, colon);
	std::string_view value = trim(line.substr(colon + 1), " \t");
	if (std::any_of(value.begin(), value.end(), [](char c) { return c != '\t' && (static_cast<uint8_t>(c) < ' ' || c == 0x7f); })) {
		return false;
	}
	if (sameWord(name, "content-length")) {
		uint64_t bytes = 0;
		auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), bytes);
		if (request.bodyBytes || value.empty() || error != std::errc() || end != value.data() + value.size()) {
			return false;
		}
		request.bodyBytes = bytes;
	} else if (sameWord(name, "authorization")) {
		if (authorized) {
			return false;
		}
		authorized = true;
		constexpr std::string_view SCHEME = "bearer ";
		if (sameWord(value.substr(0, SCHEME.size()), SCHEME)) {
			request.token = trim(value.substr(SCHEME.size()), " ");
		}
	} else if (sameWord(name, "transfer-encoding")) {
		request.encoded = true;
	} else if (sameWord(name, "origin")) {
		request.fromBrowser = true;
	} else if (sameWord(name, "connection")) {
		request.close = request.close || sameWord(value, "close");
	}
	return true;
}

const char* reason(int status) {
	switch (status) {
	case 200:
		return "OK";
	case 400:
		return "Bad Request";
	case 401:
		return "Unauthorized";
	case 403:
		return "Forbidden";
	case 404:
		return "Not Found";
	case 411:
		return "Length Required";
	case 413:
		return "Content Too Large";
	case 431:
		return "Request Header Fields Too Large";
	case 501:
		return "Not Implemented";
	case 503:
		return "Service Unavailable";
	case 505:
		return "HTTP Version Not Supported";
	default:
		return "Error";
	}
}

} // namespace

HttpHead readHead(std::string_view received) {
	HttpHead head;
	size_t end = received.substr(0, HTTP_HEAD_BYTES).find("\r\n\r\n");
	if (end == std::string_view::npos) {
		head.status = received.size() >= HTTP_HEAD_BYTES ? 431 : 0;
		return head;
	}
	head.bytes = end + 4;
	std::string_view rest = received.substr(0, end + 2); // every line with its line end
	bool authorized = false;
	bool isFirst = true;
	while (!rest.empty()) {
		size_t lineEnd = rest.find("\r\n");
		std::string_view line = rest.substr(0, lineEnd);
		rest.remove_prefix(lineEnd + 2);
		if (isFirst) {
			head.status = readRequestLine(line, head.request);
			isFirst = false;
		} else if (!readHeader(line, head.request, authorized)) {
			head.status = 400;
		}
		if (head.status != 200) {
			return head;
		}
	}
	return head;
}

std::optional<std::string> tokenFromFile(std::string_view text) {
	std::string_view token = trim(text, " \t\r\n");
	if (token.size() < HTTP_TOKEN_BYTES || !std::all_of(token.begin(), token.end(), isVisible)) {
		return {};
	}
	return std::string(token);
}

bool sameToken(std::string_view given, std::string_view expected) {
	if (given.size() != expected.size() || expected.empty()) {
		return false;
	}
	volatile uint8_t difference = 0;
	for (size_t i = 0; i < expected.size(); i++) {
		difference = difference | static_cast<uint8_t>(given[i] ^ expected[i]);
	}
	return difference == 0;
}

int refusal(const HttpRequest& request, std::string_view expectedToken, uint64_t mostBodyBytes) {
	if (!sameToken(request.token, expectedToken)) {
		return 401;
	}
	// Agents send no Origin. A page in a browser does, and has no business here.
	if (request.fromBrowser) {
		return 403;
	}
	if (request.encoded) {
		return 501;
	}
	if (!request.bodyBytes && (request.method == "POST" || request.method == "PUT")) {
		return 411;
	}
	if (request.bodyBytes.value_or(0) > mostBodyBytes) {
		return 413;
	}
	return 0;
}

std::string httpResponse(int status, std::string_view json, bool close) {
	std::string text = "HTTP/1.1 " + std::to_string(status) + " " + reason(status) + "\r\n";
	if (status == 401) {
		text += "WWW-Authenticate: Bearer\r\n";
	}
	if (!json.empty()) {
		text += "Content-Type: application/json\r\n";
	}
	if (close) {
		text += "Connection: close\r\n";
	}
	text += "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n";
	text += json;
	return text;
}

} // namespace codegraph
