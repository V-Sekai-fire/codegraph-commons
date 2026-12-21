#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "property.h"

#include <functional>
#include <string>
#include <vector>

#include "fdbserver/codegraph/Http.h"

using namespace codegraph;

static const std::string TOKEN = "0123456789abcdefghijklmnopqrstuvwxyzABCD";
static constexpr uint64_t MOST_BODY = 1000;

static std::string pick(witness::RNG& rng, const std::vector<std::string>& from) {
	return from[rng.int_range(0, static_cast<int>(from.size()) - 1)];
}

// A request as the test means it. `text` writes it down, and the expected status follows from the rule in Http.h.
struct Sent {
	std::string method, path, token, scheme, length, spacing;
	bool hasToken, encoded, origin, close;
	size_t padding; // bytes in another header

	std::string text() const {
		std::string head = method + " " + path + " HTTP/1.1\r\nHost: localhost\r\n";
		if (hasToken) {
			head += "aUTHORIZATION:" + spacing + scheme + " " + token + "\r\n";
		}
		if (!length.empty()) {
			head += "Content-length:" + spacing + length + "\r\n";
		}
		head += encoded ? "Transfer-Encoding: chunked\r\n" : "";
		head += origin ? "Origin: http://example.com\r\n" : "";
		head += close ? "Connection: Close\r\n" : "";
		return head + "X-Other: " + std::string(padding, 'x') + "\r\n\r\n";
	}

	int expected() const {
		if (!hasToken || token != TOKEN || (scheme != "Bearer" && scheme != "bearer")) {
			return 401;
		}
		if (origin) {
			return 403;
		}
		if (encoded) {
			return 501;
		}
		if (length.empty()) {
			return method == "POST" ? 411 : 0;
		}
		return std::stoull(length) > MOST_BODY ? 413 : 0;
	}
};

static std::string wrongToken(witness::RNG& rng) {
	std::string token = TOKEN;
	switch (rng.int_range(0, 3)) {
	case 0:
		return token.substr(0, token.size() - 1);
	case 1:
		return token + "x";
	case 2:
		return "";
	default:
		// One bit of one character, anywhere, that leaves it visible.
		token[rng.int_range(0, static_cast<int>(token.size()) - 1)] ^= 1;
		return token;
	}
}

// `odd` is what a shape has more of: a field that is changed in three of four requests, and rarely in other shapes.
enum Odd { NONE, WRONG_TOKEN, NO_TOKEN, SCHEME, LENGTH, ENCODED, ORIGIN, PADDED };

static Shape<Sent> sent(const char* name, Odd odd) {
	return { name, [=](witness::RNG& rng, const witness::Level&) {
		        auto changes = [&](Odd kind) { return rng.int_range(1, 100) <= (kind == odd ? 75 : 6); };
		        Sent s;
		        s.method = pick(rng, { "GET", "POST" });
		        s.path = pick(rng, { "/", "/status", "/mcp?x=1", "/a/b/c" });
		        s.spacing = pick(rng, { "", " ", " \t " });
		        s.token = changes(WRONG_TOKEN) ? wrongToken(rng) : TOKEN;
		        s.scheme = changes(SCHEME) ? pick(rng, { "Basic", "bearer", "Bearer:" }) : "Bearer";
		        s.hasToken = !changes(NO_TOKEN);
		        s.encoded = changes(ENCODED);
		        s.origin = changes(ORIGIN);
		        s.close = rng.int_range(0, 1);
		        s.length = std::to_string(near(rng, rng.int_range(0, 1) ? MOST_BODY : 2));
		        if (changes(LENGTH)) {
			        s.length = pick(rng, { "", "1002", "18446744073709551615", "1001" });
		        }
		        s.padding = changes(PADDED) ? rng.int_range(0, 15000) : 3;
		        return s;
	        } };
}

static const Shapes<Sent> requests = { {
	sent("mostly good", NONE),
	sent("wrong tokens", WRONG_TOKEN),
	sent("no token", NO_TOKEN),
	sent("other schemes", SCHEME),
	sent("odd lengths", LENGTH),
	sent("encoded bodies", ENCODED),
	sent("browsers", ORIGIN),
	sent("long heads", PADDED),
} };

static void print(std::ostream& out, const Sent& s) {
	out << s.text().substr(0, 400);
}

static int broken(const char* property, std::function<bool(const Sent&)> holds) {
	return falsified<Sent>(property, requests, holds, print);
}

static int answer(const HttpHead& head) {
	return refusal(head.request, TOKEN, MOST_BODY);
}

TEST_CASE("requests are read and refused by the rule") {
	CHECK(broken("a good head is read as sent", [](const Sent& s) {
		      std::string text = s.text();
		      HttpHead head = readHead(text + "body bytes");
		      return head.status == 200 && head.bytes == text.size() && head.request.method == s.method &&
		             head.request.path == s.path && head.request.close == s.close &&
		             head.request.bodyBytes.has_value() == !s.length.empty() &&
		             (s.length.empty() || *head.request.bodyBytes == std::stoull(s.length));
	      }) == 0);
	CHECK(broken("the refusal follows the rule",
	             [](const Sent& s) { return answer(readHead(s.text())) == s.expected(); }) == 0);
	CHECK(broken("without the token the answer is always 401", [](const Sent& s) {
		      Sent other = s;
		      other.token = s.token == TOKEN ? TOKEN.substr(1) + "?" : s.token;
		      return answer(readHead(other.text())) == 401;
	      }) == 0);
	CHECK(broken("a head cut short waits for more", [](const Sent& s) {
		      std::string text = s.text();
		      for (size_t bytes : { size_t(0), size_t(1), text.size() / 2, text.size() - 1 }) {
			      if (readHead(std::string_view(text).substr(0, bytes)).status != 0) {
				      return false;
			      }
		      }
		      return true;
	      }) == 0);
}

// A good request with one thing wrong in it.
struct Bad {
	std::string text;
	int status;
};

static Shape<Bad> bad(const char* name, int status, std::function<std::string(witness::RNG&)> make) {
	return { name, [=](witness::RNG& rng, const witness::Level&) { return Bad{ make(rng), status }; } };
}

static std::string with(const std::string& header) {
	return "POST /mcp HTTP/1.1\r\nHost: x\r\n" + header + "\r\nAccept: */*\r\n\r\n";
}

static const Shapes<Bad> malformed = { {
	bad("two lengths",
	    400,
	    [](witness::RNG& rng) {
		    std::string length = std::to_string(rng.int_range(0, 99));
		    return with("Content-Length: " + length + "\r\nContent-Length: " + length);
	    }),
	bad("lengths that are no number",
	    400,
	    [](witness::RNG& rng) {
		    return with("Content-Length: " + pick(rng, { "-1", "+1", "0x10", "1 2", "", "1,1", "18446744073709551616" }));
	    }),
	bad("two authorizations",
	    400,
	    [](witness::RNG& rng) {
		    return with("Authorization: Bearer " + TOKEN + "\r\nAuthorization: " + pick(rng, { "Basic x", "Bearer " + TOKEN }));
	    }),
	bad("names that are no name",
	    400,
	    [](witness::RNG& rng) { return with(pick(rng, { "Content-Length : 5", " folded: 1", ": 1", "no colon", "a b: 1" })); }),
	bad("control characters in a value",
	    400,
	    [](witness::RNG& rng) { return with("X: a" + std::string(1, static_cast<char>(rng.int_range(0, 8))) + "b"); }),
	bad("bad request lines",
	    400,
	    [](witness::RNG& rng) {
		    return pick(rng, { "GET", "GET /", "GET  HTTP/1.1", "GET x HTTP/1.1", "G(T / HTTP/1.1", "GET /a b HTTP/1.1", "" }) +
		           "\r\nHost: x\r\n\r\n";
	    }),
	bad("other versions",
	    505,
	    [](witness::RNG& rng) { return "GET / " + pick(rng, { "HTTP/1.0", "HTTP/2", "http/1.1", "HTTP/1.1x" }) + "\r\n\r\n"; }),
	bad("heads that are too long",
	    431,
	    [](witness::RNG& rng) { return with("X: " + std::string(HTTP_HEAD_BYTES + rng.int_range(0, 5000), 'x')); }),
} };

TEST_CASE("malformed requests are refused") {
	CHECK(falsified<Bad>(
	          "a malformed head is refused",
	          malformed,
	          [](const Bad& b) { return readHead(b.text).status == b.status; },
	          [](std::ostream& out, const Bad& b) { out << b.status << " for " << b.text.substr(0, 200); }) == 0);
}

TEST_CASE("token files and responses") {
	CHECK(tokenFromFile("  " + TOKEN + "\n") == TOKEN);
	CHECK(!tokenFromFile(TOKEN.substr(0, 31)));
	CHECK(tokenFromFile(TOKEN.substr(0, 32)));
	CHECK(!tokenFromFile(TOKEN + " " + TOKEN));
	CHECK(!tokenFromFile(""));
	CHECK(!sameToken("", "")); // no token is never a match, not even with itself
	CHECK(httpResponse(200, "{}", false) ==
	      "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}");
	CHECK(httpResponse(401, "", true) ==
	      "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Bearer\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
}

TEST_CASE("every shape has requests that pass and that are refused") {
	CHECK(broken("nothing passes", [](const Sent& s) { return s.expected() != 0; }) == 8);
	CHECK(broken("nothing is refused", [](const Sent& s) { return s.expected() == 0; }) == 8);
}
