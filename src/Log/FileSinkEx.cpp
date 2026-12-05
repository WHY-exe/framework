#include "FileSinkEx.h"
#include <openssl/rand.h>
#include <spdlog/common.h>
#include <spdlog/details/file_helper.h>
#include <spdlog/details/os.h>
#include <utility>

namespace spdlog {
namespace sinks {

template <typename Mutex>
SPDLOG_INLINE FileSinkEx<Mutex>::FileSinkEx(
	const filename_t&		   filename,
	bool					   truncate,
	const file_event_handlers& event_handlers,
	bool					   encrypt_enable,
	std::string				   encryption_key)
	: FileSinkEx(truncate, event_handlers, EncryptionConfig::Make(std::move(encryption_key), filename, encrypt_enable)) {
}

template <typename Mutex>
SPDLOG_INLINE FileSinkEx<Mutex>::FileSinkEx(
	bool					   truncate,
	const file_event_handlers& event_handlers,
	EncryptionConfig		   enc_config)
	: basic_file_sink<Mutex>(enc_config.GetFileName(), truncate, event_handlers) {
	if (enc_config) {
		aes_ = std::make_unique<encrypt::AES>(enc_config.GetKey(), enc_config.GetIV());
	}
}

template <typename Mutex>
SPDLOG_INLINE void FileSinkEx<Mutex>::sink_it_(const details::log_msg& msg) {
	memory_buf_t formatted;
	base_sink<Mutex>::formatter_->format(msg, formatted);

	memory_buf_t ouput_buf;
	if (aes_ != nullptr) {
		auto input_size = formatted.size();
		ouput_buf.resize(encrypt::AES::GetRequireBufferSize(input_size));
		auto ret = aes_->Encrypt(
			gsl::span<const uint8_t>((uint8_t*)formatted.data(), input_size), gsl::span<uint8_t>((uint8_t*)ouput_buf.data(), ouput_buf.size()));
		if (!ret) {
			throw spdlog_ex("encryption failed");
		}
		ouput_buf.resize(ret->size());
	} else {
		ouput_buf = std::move(formatted);
	}
	basic_file_sink<Mutex>::to_file(std::move(ouput_buf));
}

template <typename Mutex>
SPDLOG_INLINE void FileSinkEx<Mutex>::flush_() {
	basic_file_sink<Mutex>::flush();
}

} // namespace sinks
} // namespace spdlog

template class SPDLOG_API spdlog::sinks::FileSinkEx<std::mutex>;
template class SPDLOG_API spdlog::sinks::FileSinkEx<spdlog::details::null_mutex>;
