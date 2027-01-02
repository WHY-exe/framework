#include "Net/Kcp/KcpListener.h"

#include <boost/asio/thread_pool.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

using namespace std::chrono_literals;

bool ThreadPoolExecutor() {
	boost::asio::thread_pool pool(2);
	const bool				 result = [&pool] {
		  std::mutex					  mutex;
		  std::condition_variable		  condition;
		  bool							  accepted	= false;
		  bool							  connected = false;
		  bool							  failed	= false;
		  std::shared_ptr<net::KcpSocket> peer;

		  auto listener_result = net::KcpListener::Listen(
			  pool.get_executor(), { boost::asio::ip::address_v4::loopback(), 0 });
		  if (!listener_result) {
			  return false;
		  }
		  auto listener		 = std::move(*listener_result);
		  auto client_result = net::KcpSocket::Make(pool.get_executor(), 0x55667788);
		  if (!client_result) {
			  listener.close();
			  return false;
		  }
		  auto client = std::move(*client_result);

		  listener.async_accept([&](const boost::system::error_code& error, net::KcpSocket socket) {
			  std::lock_guard lock(mutex);
			  if (error) {
				  failed = true;
			  } else {
				  peer	   = std::make_shared<net::KcpSocket>(std::move(socket));
				  accepted = true;
			  }
			  condition.notify_one();
		  });
		  client.async_connect(listener.local_endpoint(), [&](const boost::system::error_code& error) {
			  std::lock_guard lock(mutex);
			  if (error) {
				  failed = true;
			  } else {
				  connected = true;
			  }
			  condition.notify_one();
		  });

		  {
			  std::unique_lock lock(mutex);
			  condition.wait_for(lock, 2s, [&] { return failed || (accepted && connected); });
		  }
		  const bool success = !failed && accepted && connected;
		  if (peer) {
			  peer->close();
		  }
		  client.close();
		  listener.close();
		  return success;
	}();
	pool.stop();
	pool.join();
	return result;
}
