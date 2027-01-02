#include <catch2/catch_test_macros.hpp>

bool CallbackEchoAndBufferSize();
bool FutureConnect();
bool HandshakeTimeout();
bool CoroutineEcho();
bool ThreadPoolExecutor();
bool CloseWithStoppedContext();
bool TlsPskEcho();
bool TlsPskRejectsWrongKey();

TEST_CASE("callback echo and buffer size", "[kcp][callback]") {
	REQUIRE(CallbackEchoAndBufferSize());
}

TEST_CASE("FEC future connection", "[kcp][fec]") {
	REQUIRE(FutureConnect());
}

TEST_CASE("handshake timeout", "[kcp][timeout]") {
	REQUIRE(HandshakeTimeout());
}

TEST_CASE("coroutine echo", "[kcp][coroutine]") {
	REQUIRE(CoroutineEcho());
}

TEST_CASE("thread pool executor", "[kcp][executor]") {
	REQUIRE(ThreadPoolExecutor());
}

TEST_CASE("synchronous close with stopped context", "[kcp][close]") {
	REQUIRE(CloseWithStoppedContext());
}

TEST_CASE("TLS 1.3 PSK encrypted echo", "[kcp][tls][psk]") {
	REQUIRE(TlsPskEcho());
}

TEST_CASE("TLS 1.3 PSK rejects mismatched keys", "[kcp][tls][psk]") {
	REQUIRE(TlsPskRejectsWrongKey());
}
