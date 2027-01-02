#include "KcpTlsSession.h"

#include <openssl/crypto.h>
#include <openssl/err.h>

#include <algorithm>
#include <array>
#include <limits>

namespace net::detail {
namespace {
constexpr std::size_t	k_tls_chunk_size			= 16 * 1024;
constexpr std::size_t	k_tls_psk_size				= 32;
constexpr int			k_tls13_version				= 0x0304;
constexpr unsigned char k_tls13_aes128_gcm_sha256[] = { 0x13, 0x01 };
} // namespace

KcpTlsSession::~KcpTlsSession() {
	if (ssl_) {
		SSL_free(ssl_);
	}
	if (ctx_) {
		SSL_CTX_free(ctx_);
	}
	if (!psk_.empty()) {
		OPENSSL_cleanse(&psk_[0], psk_.size());
	}
}

bool KcpTlsSession::Initialize(bool clientSide, const std::string& identity,
	const std::string& psk) {
	if (identity.empty() || identity.size() > 128 || psk.size() != k_tls_psk_size) {
		return false;
	}
	identity_ = identity;
	psk_	  = psk;

	ctx_ = SSL_CTX_new(TLS_method());
	if (!ctx_ ||
		SSL_CTX_set_min_proto_version(ctx_, k_tls13_version) != 1 ||
		SSL_CTX_set_max_proto_version(ctx_, k_tls13_version) != 1 ||
		SSL_CTX_set_ciphersuites(ctx_, "TLS_AES_128_GCM_SHA256") != 1) {
		return false;
	}

	if (clientSide) {
		SSL_CTX_set_psk_use_session_callback(ctx_, &KcpTlsSession::ClientPsk);
	} else {
		SSL_CTX_set_psk_find_session_callback(ctx_, &KcpTlsSession::ServerPsk);
	}

	ssl_ = SSL_new(ctx_);
	if (!ssl_) {
		return false;
	}
	if (SSL_set_app_data(ssl_, this) != 1) {
		return false;
	}
	readBio_  = BIO_new(BIO_s_mem());
	writeBio_ = BIO_new(BIO_s_mem());
	if (!readBio_ || !writeBio_) {
		if (readBio_) {
			BIO_free(readBio_);
			readBio_ = nullptr;
		}
		if (writeBio_) {
			BIO_free(writeBio_);
			writeBio_ = nullptr;
		}
		return false;
	}
	BIO_set_mem_eof_return(readBio_, -1);
	BIO_set_mem_eof_return(writeBio_, -1);
	SSL_set_bio(ssl_, readBio_, writeBio_);
	if (clientSide) {
		SSL_set_connect_state(ssl_);
	} else {
		SSL_set_accept_state(ssl_);
	}
	return true;
}

int KcpTlsSession::ClientPsk(SSL* ssl, const EVP_MD*, const unsigned char** identity,
	std::size_t* identitySize, SSL_SESSION** session) noexcept {
	auto* self = static_cast<KcpTlsSession*>(SSL_get_app_data(ssl));
	if (!self || !identity || !identitySize || !session) {
		return 0;
	}
	SSL_SESSION* new_session = SSL_SESSION_new();
	if (!new_session) {
		return 0;
	}
	const auto* cipher = SSL_CIPHER_find(ssl, k_tls13_aes128_gcm_sha256);
	if (SSL_SESSION_set_protocol_version(new_session, k_tls13_version) != 1 ||
		!cipher || SSL_SESSION_set_cipher(new_session, cipher) != 1 ||
		SSL_SESSION_set1_master_key(new_session,
			reinterpret_cast<const unsigned char*>(self->psk_.data()), self->psk_.size()) != 1 ||
		SSL_SESSION_set_max_early_data(new_session, 0) != 1) {
		SSL_SESSION_free(new_session);
		return 0;
	}
	*identity	  = reinterpret_cast<const unsigned char*>(self->identity_.data());
	*identitySize = self->identity_.size();
	*session	  = new_session;
	return 1;
}

int KcpTlsSession::ServerPsk(SSL* ssl, const unsigned char* identity,
	std::size_t identitySize, SSL_SESSION** session) noexcept {
	auto* self = static_cast<KcpTlsSession*>(SSL_get_app_data(ssl));
	if (!self || !identity || !session || identitySize != self->identity_.size() ||
		!std::equal(identity, identity + identitySize,
			reinterpret_cast<const unsigned char*>(self->identity_.data()))) {
		return 0;
	}
	SSL_SESSION* new_session = SSL_SESSION_new();
	if (!new_session) {
		return 0;
	}
	const auto* cipher = SSL_CIPHER_find(ssl, k_tls13_aes128_gcm_sha256);
	if (SSL_SESSION_set_protocol_version(new_session, k_tls13_version) != 1 ||
		!cipher || SSL_SESSION_set_cipher(new_session, cipher) != 1 ||
		SSL_SESSION_set1_master_key(new_session,
			reinterpret_cast<const unsigned char*>(self->psk_.data()), self->psk_.size()) != 1 ||
		SSL_SESSION_set_max_early_data(new_session, 0) != 1) {
		SSL_SESSION_free(new_session);
		return 0;
	}
	*session = new_session;
	return 1;
}

bool KcpTlsSession::DrainOutput(std::vector<Packet>& output) {
	while (BIO_ctrl_pending(writeBio_) != 0) {
		const auto pending = BIO_ctrl_pending(writeBio_);
		Packet	   packet(std::min<std::size_t>(pending, k_tls_chunk_size + 1024));
		const int  read = BIO_read(writeBio_, packet.data(), static_cast<int>(packet.size()));
		if (read <= 0) {
			return false;
		}
		packet.resize(static_cast<std::size_t>(read));
		output.push_back(std::move(packet));
	}
	return true;
}

bool KcpTlsSession::AdvanceHandshake(std::vector<Packet>& output,
	HandshakeResult&									  result) {
	ERR_clear_error();
	const int ret		= SSL_do_handshake(ssl_);
	const int ssl_error = ret == 1 ? SSL_ERROR_NONE : SSL_get_error(ssl_, ret);
	if (!DrainOutput(output)) {
		result = HandshakeResult::error;
		return false;
	}
	if (ret == 1) {
		handshakeComplete_ = true;
		result			   = HandshakeResult::complete;
		return true;
	}
	if (ssl_error == SSL_ERROR_WANT_READ || ssl_error == SSL_ERROR_WANT_WRITE) {
		result = HandshakeResult::needInput;
		return true;
	}
	result = HandshakeResult::error;
	return false;
}

KcpTlsSession::HandshakeResult KcpTlsSession::StartHandshake(
	std::vector<Packet>& output) {
	HandshakeResult result = HandshakeResult::error;
	AdvanceHandshake(output, result);
	return result;
}

bool KcpTlsSession::ReadPlaintext(std::vector<Packet>& output,
	std::vector<std::uint8_t>&						   plaintext) {
	std::array<std::uint8_t, k_tls_chunk_size> buffer{};
	for (;;) {
		ERR_clear_error();
		const int ret = SSL_read(ssl_, buffer.data(), static_cast<int>(buffer.size()));
		if (ret > 0) {
			plaintext.insert(plaintext.end(), buffer.begin(), buffer.begin() + ret);
			if (!DrainOutput(output)) {
				return false;
			}
			continue;
		}
		const int ssl_error = SSL_get_error(ssl_, ret);
		if (ssl_error == SSL_ERROR_WANT_READ || ssl_error == SSL_ERROR_WANT_WRITE) {
			return DrainOutput(output);
		}
		return false;
	}
}

bool KcpTlsSession::Receive(const std::uint8_t* data, std::size_t size,
	std::vector<Packet>& output, std::vector<std::uint8_t>& plaintext) {
	if (!ssl_ || size > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
		BIO_write(readBio_, data, static_cast<int>(size)) != static_cast<int>(size)) {
		return false;
	}
	if (!handshakeComplete_) {
		HandshakeResult result = HandshakeResult::error;
		if (!AdvanceHandshake(output, result)) {
			return false;
		}
		if (result != HandshakeResult::complete) {
			return true;
		}
	}
	return ReadPlaintext(output, plaintext);
}

bool KcpTlsSession::Write(const std::uint8_t* data, std::size_t size,
	std::vector<Packet>& output) {
	if (!handshakeComplete_ || !ssl_) {
		return false;
	}
	std::size_t offset = 0;
	while (offset < size) {
		const auto chunk = std::min(k_tls_chunk_size, size - offset);
		ERR_clear_error();
		const int written = SSL_write(ssl_, data + offset, static_cast<int>(chunk));
		if (written <= 0) {
			return false;
		}
		offset += static_cast<std::size_t>(written);
		if (!DrainOutput(output)) {
			return false;
		}
	}
	return true;
}

} // namespace net::detail
