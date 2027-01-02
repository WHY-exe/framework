#include "Net/Kcp/KcpListener.h"

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <thread>

using namespace std::chrono_literals;

bool TlsPskEcho() {
	boost::asio::io_context context;
	net::KcpOptions			options;
	options.tlsPskIdentity = "kcp-smoke";
	options.tlsPsk		   = std::string(32, 'k');

	auto listener_result = net::KcpListener::Listen(context,
		{ boost::asio::ip::address_v4::loopback(), 0 }, options);
	if (!listener_result) {
		return false;
	}
	auto listener	   = std::move(*listener_result);
	auto client_result = net::KcpSocket::Make(context, 0x746c7331, options);
	if (!client_result) {
		return false;
	}
	auto client = std::move(*client_result);
	auto work	= boost::asio::make_work_guard(context);

	const std::array<char, 5> payload{ 't', 'l', 's', '1', '3' };
	std::array<char, 16>	  peer_buffer{};
	std::array<char, 16>	  client_buffer{};
	std::atomic_bool		  accepted{ false };
	std::atomic_bool		  connected{ false };
	std::atomic_bool		  ok{ true };
	std::atomic_bool		  client_send_done{ false };
	std::atomic_bool		  peer_send_done{ false };
	std::atomic_bool		  client_received{ false };
	bool					  done = false;
	std::promise<void>		  completion;
	auto					  completed		= completion.get_future();
	auto					  maybe_complete = [&] {
		 if (!done && (!ok || (accepted && connected && client_send_done && peer_send_done && client_received))) {
			 done = true;
			 completion.set_value();
		 }
	};

	listener.async_accept([&](const boost::system::error_code& error, net::KcpSocket socket) {
		if (error) {
			ok = false;
			maybe_complete();
			return;
		}
		accepted = true;
		maybe_complete();
		auto peer = std::make_shared<net::KcpSocket>(std::move(socket));
		peer->async_receive(boost::asio::buffer(peer_buffer),
			[peer, &ok, &peer_buffer, &peer_send_done, &maybe_complete](
				const boost::system::error_code& receive_error,
				std::size_t						 received) {
				if (receive_error || received != 5) {
					ok = false;
					maybe_complete();
					return;
				}
				peer->async_send(boost::asio::buffer(peer_buffer.data(), received),
					[peer, &ok, &peer_send_done, &maybe_complete](
						const boost::system::error_code& send_error, std::size_t sent) {
						(void)peer;
						ok			 = ok && !send_error && sent == 5;
						peer_send_done = true;
						maybe_complete();
					});
			});
	});

	client.async_connect(listener.local_endpoint(),
		[&](const boost::system::error_code& error) {
			if (error) {
				ok = false;
				maybe_complete();
				return;
			}
			connected = true;
			maybe_complete();
			client.async_receive(boost::asio::buffer(client_buffer),
				[&](const boost::system::error_code& receive_error, std::size_t received) {
					ok = ok && !receive_error && received == payload.size() &&
						std::equal(payload.begin(), payload.end(), client_buffer.begin());
					client_received = true;
					maybe_complete();
				});
			client.async_send(boost::asio::buffer(payload),
				[&](const boost::system::error_code& send_error, std::size_t sent) {
					ok			   = ok && !send_error && sent == payload.size();
					client_send_done = true;
					maybe_complete();
				});
		});

	std::thread runner([&] { context.run(); });
	const bool	completed_in_time = completed.wait_for(3s) == std::future_status::ready;
	const bool	success			= completed_in_time && accepted && connected && client_send_done &&
		peer_send_done && client_received && ok;
	client.close();
	listener.close();
	work.reset();
	context.stop();
	runner.join();
	return success;
}

bool TlsPskRejectsWrongKey() {
	boost::asio::io_context context;
	net::KcpOptions			server_options;
	server_options.tlsPskIdentity	 = "kcp-smoke";
	server_options.tlsPsk			 = std::string(32, 's');
	server_options.handshakeTimeoutMs = 500;

	auto listener_result = net::KcpListener::Listen(context,
		{ boost::asio::ip::address_v4::loopback(), 0 }, server_options);
	if (!listener_result) {
		return false;
	}
	auto listener = std::move(*listener_result);

	auto client_options	 = server_options;
	client_options.tlsPsk = std::string(32, 'c');
	auto client_result	 = net::KcpSocket::Make(context, 0x746c7332, client_options);
	if (!client_result) {
		return false;
	}
	auto client = std::move(*client_result);
	auto work	= boost::asio::make_work_guard(context);

	std::atomic_bool   accepted{ false };
	std::atomic_bool   rejected{ false };
	std::atomic_bool   signaled{ false };
	std::promise<void> completion;
	auto			   completed		= completion.get_future();
	auto			   signal_completion = [&] {
		  if (!signaled.exchange(true)) {
			  completion.set_value();
		  }
	};

	listener.async_accept([&](const boost::system::error_code&, net::KcpSocket) {
		accepted = true;
		signal_completion();
	});
	client.async_connect(listener.local_endpoint(),
		[&](const boost::system::error_code& error) {
			rejected = static_cast<bool>(error);
			signal_completion();
		});

	std::thread runner([&] { context.run(); });
	const bool	completed_in_time = completed.wait_for(2s) == std::future_status::ready;
	const bool	success			= completed_in_time && rejected && !accepted;
	client.close();
	listener.close();
	work.reset();
	context.stop();
	runner.join();
	return success;
}
