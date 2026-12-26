//! Native callers own the storage for a verified archive decoder.
#ifndef DACOEXEC_SRC_DECODER_STORAGE_HPP
#define DACOEXEC_SRC_DECODER_STORAGE_HPP
#include <cstddef>
#include <memory>
#include <span>

namespace dacoexec::client {
class decoder_storage
{
  // The host reserves the configured limit. Only the decoder knows which
  // rows or plaintext bytes are needed and initializes them on first use.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays,hicpp-avoid-c-arrays,modernize-avoid-c-arrays)
  using bytes = std::byte[];
  std::unique_ptr<bytes> data_;
  std::size_t capacity_ = 0;

public:
  // A larger request invalidates earlier spans. Finish the previous
  // decoder session before lending the same storage to another one.
  [[nodiscard]] auto acquire(std::size_t count) -> std::span<std::byte>
  {
    if (!data_ || count > capacity_) {
      data_ = std::make_unique_for_overwrite<bytes>(count);
      capacity_ = count;
    }
    return { data_.get(), count };
  }
};
}// namespace dacoexec::client
#endif
