#include "Net/Doh/DohResolver.h"
#include "Net/Doh/details/DohDnsMessage.h"

#include <catch2/catch_test_macros.hpp>

#include <boost/asio/io_context.hpp>

#include <vector>

namespace {

std::vector<unsigned char> MakeAResponse(std::uint16_t id) {
	std::vector<unsigned char> message;
	REQUIRE(net::detail::BuildDnsQuery("example.com", 1, id, message));
	message[2] = 0x81;
	message[3] = 0x80;
	message[6] = 0;
	message[7] = 1;
	message.insert(message.end(), { 0xc0, 0x0c, // Answer name points to the question name.
									  0x00, 0x01, // A
									  0x00, 0x01, // IN
									  0x00, 0x00, 0x00, 0x3c, // TTL
									  0x00, 0x04, // Address length
									  192, 0, 2, 42 });
	return message;
}

} // namespace

TEST_CASE("DoH DNS query encodes a valid A-label name", "[doh][dns]") {
	std::vector<unsigned char> message;
	REQUIRE(net::detail::BuildDnsQuery("example.com.", 28, 0x1234, message));
	REQUIRE(message.size() == 29);
	CHECK(message[0] == 0x12);
	CHECK(message[1] == 0x34);
	CHECK(message[2] == 0x01);
	CHECK(message[12] == 7);
	CHECK_FALSE(net::detail::BuildDnsQuery("bad..example", 1, 0, message));
	CHECK_FALSE(net::detail::BuildDnsQuery("é.example", 1, 0, message));
}

TEST_CASE("DoH DNS response parses compressed IPv4 answers", "[doh][dns]") {
	const auto							  response = MakeAResponse(0xabcd);
	std::vector<boost::asio::ip::address> addresses;
	REQUIRE_FALSE(net::detail::ParseDnsResponse(response, 0xabcd, 1, addresses));
	REQUIRE(addresses.size() == 1);
	CHECK(addresses.front().to_string() == "192.0.2.42");
}

TEST_CASE("DoH DNS response rejects mismatched IDs and truncated records", "[doh][dns]") {
	auto								  response = MakeAResponse(0x1234);
	std::vector<boost::asio::ip::address> addresses;
	CHECK(net::detail::ParseDnsResponse(response, 0x4321, 1, addresses));

	response.pop_back();
	CHECK(net::detail::ParseDnsResponse(response, 0x1234, 1, addresses));
}

TEST_CASE("DoH resolver validates options and completes invalid objects", "[doh][resolver]") {
	boost::asio::io_context context;
	net::DohOptions			invalid_options;
	invalid_options.maxResponseSize = 8;
	CHECK_FALSE(net::DohResolver::Make(context, invalid_options));

	net::DohResolver empty_resolver;
	bool			 completed = false;
	empty_resolver.async_resolve("example.com", "443",
		[&completed](boost::system::error_code error, const net::DohResolver::Results& results) {
			completed = true;
			CHECK(error == boost::asio::error::operation_aborted);
			CHECK(results.empty());
		});
	CHECK(completed);
}

TEST_CASE("DoH resolver cancel and close abort outstanding work", "[doh][resolver]") {
	boost::asio::io_context context;
	auto					created = net::DohResolver::Make(context);
	REQUIRE(created);
	auto resolver = std::move(created).value();

	bool cancelled = false;
	resolver.async_resolve("example.com", "80",
		[&cancelled](boost::system::error_code error, const net::DohResolver::Results& results) {
			cancelled = true;
			CHECK(error == boost::asio::error::operation_aborted);
			CHECK(results.empty());
		});
	resolver.cancel();
	CHECK(resolver.is_open());
	context.run();
	CHECK(cancelled);

	context.restart();
	bool closed = false;
	resolver.async_resolve("example.com", "80",
		[&closed](boost::system::error_code error, const net::DohResolver::Results& results) {
			closed = true;
			CHECK(error == boost::asio::error::operation_aborted);
			CHECK(results.empty());
		});
	resolver.close();
	CHECK_FALSE(resolver.is_open());
	context.run();
	CHECK(closed);

	bool rejected = false;
	resolver.async_resolve("example.com", "80",
		[&rejected](boost::system::error_code error, const net::DohResolver::Results& results) {
			rejected = true;
			CHECK(error == boost::asio::error::operation_aborted);
			CHECK(results.empty());
		});
	CHECK(rejected);
}

TEST_CASE("AliDNS DoH resolves www.baidu.com", "[.integration][doh][resolver]") {
	boost::asio::io_context context;
	net::DohOptions			options;
	options.server		   = "dns.alidns.com";
	options.connectAddress = "223.5.5.5";

	auto created = net::DohResolver::Make(context, options);
	REQUIRE(created);
	auto resolver = std::move(created).value();

	boost::system::error_code resolve_error;
	net::DohResolver::Results results;
	resolver.async_resolve("www.baidu.com", "443",
		[&resolve_error, &results](boost::system::error_code error, net::DohResolver::Results endpoints) {
			resolve_error = error;
			results		  = std::move(endpoints);
		});
	context.run();

	CHECK_FALSE(resolve_error);
	CHECK_FALSE(results.empty());
}
