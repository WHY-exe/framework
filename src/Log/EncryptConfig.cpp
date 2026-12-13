#include "EncryptConfig.h"
#include <openssl/rand.h>
#include <spdlog/details/file_helper.h>
#include <spdlog/details/os.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <string>
#include <tuple>

#include "Encrypt/RSA.h"
#include "Encrypt/SSLErr.h"

namespace spdlog {
namespace {
constexpr std::array<char, 4> k_magic			  = { 'L', 'G', 'C', '1' };
constexpr uint8_t			  k_version			  = 1;
constexpr uint8_t			  k_key_alg_rsa_oaep  = 1;
constexpr uint8_t			  k_cipher_aes_cbc	  = 1;
constexpr size_t			  k_header_fixed_size = 26;

Result<std::string> ReadFile(const std::string& path) {
	std::ifstream stream(path, std::ios::binary);
	if (!stream) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument), "failed to open RSA public key file: " + path);
	}
	return std::string{ std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}

Result<std::string> LoadPublicKey(std::string value) {
	if (value.find("-----BEGIN") != std::string::npos) {
		return value;
	}
	return ReadFile(value);
}

void AppendU16(std::string& out, size_t value) {
	out.push_back(static_cast<char>((value >> 8) & 0xff));
	out.push_back(static_cast<char>(value & 0xff));
}

void AppendU32(std::string& out, size_t value) {
	out.push_back(static_cast<char>((value >> 24) & 0xff));
	out.push_back(static_cast<char>((value >> 16) & 0xff));
	out.push_back(static_cast<char>((value >> 8) & 0xff));
	out.push_back(static_cast<char>(value & 0xff));
}

Result<std::string> SerializeHeader(const std::string& iv, const std::string& wrapped_key) {
	if (iv.size() != EncryptionConfig::k_aes_cbc_iv_size) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument), "header iv must be 16 bytes");
	}
	if (wrapped_key.size() > 0xffff) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument), "wrapped AES key is too large to serialize");
	}

	std::string header;
	header.reserve(k_header_fixed_size + wrapped_key.size());
	header.append(k_magic.data(), k_magic.size());
	header.push_back(static_cast<char>(k_version));
	header.push_back(static_cast<char>(k_key_alg_rsa_oaep));
	header.push_back(static_cast<char>(k_cipher_aes_cbc));
	header.push_back('\0');
	header.append(iv);
	AppendU16(header, wrapped_key.size());
	header.append(wrapped_key);
	return header;
}
} //namespace

Result<EncryptionConfig> EncryptionConfig::Make(std::string public_key, filename_t filename, bool enabled) {
	EncryptionConfig config(std::move(filename), enabled);
	// Encryption is off: the configured key is irrelevant, so an empty key is fine.
	if (!enabled) {
		return config;
	}
	// Encryption is on, so a missing key is a configuration error rather than an
	// attempt to read a file whose name happens to be empty.
	if (public_key.find_first_not_of(" \t\r\n") == std::string::npos) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument),
			"log encryption is enabled but encryptPublicKey is empty");
	}

	auto pem = LoadPublicKey(std::move(public_key));
	if (!pem) {
		return tl::make_unexpected(std::move(pem.error()));
	}

	auto rsa = encrypt::RSA::Make(*pem);
	if (!rsa) {
		return tl::make_unexpected(std::move(rsa.error()));
	}

	auto iv = GenRandom(k_aes_cbc_iv_size);
	if (!iv) {
		return tl::make_unexpected(std::move(iv.error()));
	}
	auto key = GenRandom(k_aes_key_size);
	if (!key) {
		return tl::make_unexpected(std::move(key.error()));
	}

	auto wrapped = rsa->Encrypt(gsl::span<const uint8_t>(reinterpret_cast<const uint8_t*>(key->data()), key->size()));
	if (!wrapped) {
		return tl::make_unexpected(std::move(wrapped.error()));
	}

	auto header = SerializeHeader(*iv, *wrapped);
	if (!header) {
		return tl::make_unexpected(std::move(header.error()));
	}

	config.iv_		 = std::move(*iv);
	config.key_		 = std::move(*key);
	config.header_	 = std::move(*header);
	config.filename_ = MakeRunPath(config.filename_, CreatedStamp());
	return config;
}

EncryptionConfig::EncryptionConfig(filename_t filename, bool enabled) noexcept
	: filename_(std::move(filename))
	, enable_(enabled) {
}

const std::string& EncryptionConfig::GetKey() const {
	return key_;
}

const std::string& EncryptionConfig::GetIV() const {
	return iv_;
}

const std::string& EncryptionConfig::GetHeader() const {
	return header_;
}

const filename_t& EncryptionConfig::GetFileName() const {
	return filename_;
}

Result<std::string> EncryptionConfig::MakeRecord(const std::string& ciphertext) {
	if (ciphertext.size() > 0xffffffffULL) {
		return MAKE_EC_V(sslerr::MakeEc(sslerr::Errc::invalid_argument), "encrypted record is too large to serialize");
	}

	std::string record;
	record.reserve(4 + ciphertext.size());
	AppendU32(record, ciphertext.size());
	record.append(ciphertext);
	return record;
}

filename_t EncryptionConfig::ToFilenameString(const std::string& value) {
#ifdef SPDLOG_WCHAR_FILENAMES
	return filename_t(value.begin(), value.end());
#else
	return value;
#endif
}

// Local creation time as `YYYYMMDD-HHMMSS-mmm`, which sorts chronologically as text.
std::string EncryptionConfig::CreatedStamp() {
	const auto now	   = std::chrono::system_clock::now();
	const auto millis  = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
	const auto seconds = std::chrono::system_clock::to_time_t(now);

	std::tm broken_down{};
#ifdef _WIN32
	localtime_s(&broken_down, &seconds);
#else
	localtime_r(&seconds, &broken_down);
#endif

	char buffer[32] = {};
	std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &broken_down);
	const size_t length = std::strlen(buffer);
	std::snprintf(buffer + length, sizeof(buffer) - length, "-%03d", static_cast<int>(millis));
	return buffer;
}

// Inserts the run stamp before the extension, adding `-N` if a file already exists.
filename_t EncryptionConfig::MakeRunPath(const filename_t& filename, const std::string& stamp) {
	filename_t basename;
	filename_t ext;
	std::tie(basename, ext) = details::file_helper::split_by_extension(filename);

	const filename_t token = ToFilenameString(stamp);
	filename_t		 candidate;
	int				 suffix = 0;
	for (;;) {
		candidate.assign(basename);
		candidate.append(SPDLOG_FILENAME_T("."));
		candidate.append(token);
		if (suffix != 0) {
			candidate.append(SPDLOG_FILENAME_T("-"));
			candidate.append(ToFilenameString(std::to_string(suffix)));
		}
		candidate.append(ext);

		if (!details::os::path_exists(candidate)) {
			return candidate;
		}
		++suffix;
	}
}

Result<std::string> EncryptionConfig::GenRandom(size_t size) {
	std::string bytes(size, '\0');
	if (RAND_bytes(reinterpret_cast<unsigned char*>(bytes.data()), static_cast<int>(size)) != 1) {
		return MAKE_EC(sslerr::ConsumeError());
	}
	return bytes;
}
} //namespace spdlog
