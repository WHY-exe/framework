#include <catch2/catch_test_macros.hpp>

bool CallbackEchoAndBufferSize();
bool FutureConnect();
bool HandshakeTimeout();
bool CoroutineEcho();
bool ThreadPoolExecutor();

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
