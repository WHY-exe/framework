#include "FileSinkEx.h"
#include <spdlog/common.h>
#include <spdlog/details/file_helper.h>
#include <spdlog/details/os.h>

#include <string>
#include <utility>

namespace spdlog {
namespace sinks {
namespace {
EncryptionConfig LoadEncryptionConfig(std::string public_key, const filename_t& filename, bool encrypt_enable) {
	auto config = EncryptionConfig::Make(std::move(public_key), filename, encrypt_enable);
	if (!config) {
		throw spdlog_ex("failed to initialize log encryption: " + config.error()->Message());
	}
	return std::move(*config);
}
} //namespace

template <typename Mutex>
SPDLOG_INLINE FileSinkEx<Mutex>::FileSinkEx(
	const filename_t&		   filename,
	bool					   truncate,
	const file_event_handlers& event_handlers,
	bool					   encrypt_enable,
	std::string				   public_key)
	: FileSinkEx(truncate, event_handlers, LoadEncryptionConfig(std::move(public_key), filename, encrypt_enable)) {
}

template <typename Mutex>
SPDLOG_INLINE FileSinkEx<Mutex>::FileSinkEx(
	bool					   truncate,
	const file_event_handlers& event_handlers,
	EncryptionConfig		   enc_config)
	: basic_file_sink<Mutex>(enc_config.GetFileName(), truncate, event_handlers) {
	if (enc_config) {
		auto aes = encrypt::AES::Make(enc_config.GetKey(), enc_config.GetIV());
		if (!aes) {
			throw spdlog_ex("failed to initialize log encryption: " + aes.error()->Message());
		}
		aes_	= std::make_unique<encrypt::AES>(std::move(*aes));
		header_ = enc_config.GetHeader();
		// The run-specific file name is new, so the first write starts the header.
		header_pending_ = true;
	}
}

template <typename Mutex>
SPDLOG_INLINE void FileSinkEx<Mutex>::sink_it_(const details::log_msg& msg) {
	memory_buf_t formatted;
	base_sink<Mutex>::formatter_->format(msg, formatted);

	if (aes_ == nullptr) {
		basic_file_sink<Mutex>::to_file(std::move(formatted));
		return;
	}

	std::string ciphertext(encrypt::AES::GetRequireBufferSize(formatted.size()), '\0');
	auto		ret = aes_->Encrypt(
		   gsl::span<const uint8_t>(reinterpret_cast<const uint8_t*>(formatted.data()), formatted.size()),
		   gsl::span<uint8_t>(reinterpret_cast<uint8_t*>(ciphertext.data()), ciphertext.size()));
	if (!ret) {
		throw spdlog_ex("log encryption failed: " + ret.error()->Message());
	}
	ciphertext.resize(ret->size());

	auto record = EncryptionConfig::MakeRecord(ciphertext);
	if (!record) {
		throw spdlog_ex("log encryption failed: " + record.error()->Message());
	}

	memory_buf_t output;
	output.reserve((header_pending_ ? header_.size() : 0) + record->size());
	if (header_pending_ && !header_.empty()) {
		output.append(header_.data(), header_.data() + header_.size());
		header_pending_ = false;
	}
	output.append(record->data(), record->data() + record->size());
	basic_file_sink<Mutex>::to_file(std::move(output));
}

template <typename Mutex>
SPDLOG_INLINE void FileSinkEx<Mutex>::flush_() {
	basic_file_sink<Mutex>::flush();
}

} // namespace sinks
} // namespace spdlog

template class SPDLOG_API spdlog::sinks::FileSinkEx<std::mutex>;
template class SPDLOG_API spdlog::sinks::FileSinkEx<spdlog::details::null_mutex>;
