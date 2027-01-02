#pragma once

#include <openssl/bio.h>
#include <openssl/ssl.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace net::detail {

class KcpTlsSession {
public:
	using Packet = std::vector<std::uint8_t>;
	enum class HandshakeResult {
		complete,
		needInput,
		error
	};

	KcpTlsSession() = default;
	~KcpTlsSession();
	KcpTlsSession(const KcpTlsSession&)			   = delete;
	KcpTlsSession& operator=(const KcpTlsSession&) = delete;

	bool			Initialize(bool clientSide, const std::string& identity, const std::string& psk);
	HandshakeResult StartHandshake(std::vector<Packet>& output);
	bool			Receive(const std::uint8_t* data, std::size_t size,
				   std::vector<Packet>& output, std::vector<std::uint8_t>& plaintext);
	bool			Write(const std::uint8_t* data, std::size_t size,
				   std::vector<Packet>& output);
	bool			IsHandshakeComplete() const noexcept { return handshakeComplete_; }

private:
	static int ClientPsk(SSL* ssl, const EVP_MD* md, const unsigned char** identity,
		std::size_t* identitySize, SSL_SESSION** session) noexcept;
	static int ServerPsk(SSL* ssl, const unsigned char* identity, std::size_t identitySize,
		SSL_SESSION** session) noexcept;
	bool	   AdvanceHandshake(std::vector<Packet>& output, HandshakeResult& result);
	bool	   DrainOutput(std::vector<Packet>& output);
	bool	   ReadPlaintext(std::vector<Packet>& output, std::vector<std::uint8_t>& plaintext);

	SSL_CTX*	ctx_	  = nullptr;
	SSL*		ssl_	  = nullptr;
	BIO*		readBio_  = nullptr;
	BIO*		writeBio_ = nullptr;
	std::string identity_;
	std::string psk_;
	bool		handshakeComplete_ = false;
};

} // namespace net::detail
