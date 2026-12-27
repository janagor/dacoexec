//! Strict concatenated XZ streams with bounded record storage and LZMA2 pages.
#ifndef DACOEXEC_XZ_DECODER_HPP
#define DACOEXEC_XZ_DECODER_HPP
#include <dacoexec/detail/xz/body.hpp>
#include <dacoexec/detail/xz/wire.hpp>// IWYU pragma: export

namespace dacoexec::detail::xz {
class input_stream
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { header, tag, descriptor, body, trailer, index, crc, footer, between };
  stage next_ = stage::header;
  limits limits_{};
  std::span<std::byte> workspace_;
  std::span<std::byte> records_;
  std::size_t count_{};
  std::uint64_t metadata_{};
  std::uint64_t stream_start_{};
  lz::header_bytes<maximum_header> field_{};
  std::size_t required_ = stream_header;
  check check_{};
  body body_{};
  std::size_t header_size_{};
  std::uint64_t index_size_{};
  std::uint32_t index_crc_{};
  std::size_t values_{};
  integer value_{};

  [[nodiscard]] auto position(std::size_t offset = 0) const noexcept -> std::uint64_t
  { return field_.position_ + (offset * octet); }

  [[nodiscard]] auto invalid(field item, std::size_t offset = 0) const noexcept -> status
  { return status::fail({ errc::invalid_frame, item, position(offset) }); }

  [[nodiscard]] auto mismatch(std::size_t offset) const noexcept -> status
  { return status::fail({ errc::checksum_mismatch, field::checksum, position(offset) }); }

  auto expect(stage next, std::size_t size = 1) noexcept -> status
  {
    next_ = next;
    required_ = size;
    field_.filled_ = 0;
    return status::success();
  }

  auto header(bytes data) noexcept -> status
  {
    constexpr auto flag = magic.size();
    constexpr auto crc = flag + 2;
    if (!std::ranges::equal(data.first(flag), magic)) { return invalid(field::signature); }
    if (support::crc32(data.subspan(flag, 2)) != support::read_u32_le(data.last<word>())) { return mismatch(crc); }
    if (data.subspan(flag).front() != std::byte{}) { return invalid(field::reserved, flag); }
    constexpr unsigned reserved = 0xf0;
    auto const identifier = std::to_integer<unsigned>(data.subspan(flag + 1).front());
    if ((identifier & reserved) != 0) { return invalid(field::reserved, flag + 1); }
    check_ = static_cast<check>(identifier);
    if (!valid(check_)) { return status::fail({ errc::unsupported_coder, field::checksum, position(flag + 1) }); }
    stream_start_ = position() / octet;
    count_ = 0;
    return expect(stage::tag);
  }

  auto tag(bytes data, decode_progress const &progress) noexcept -> status
  {
    auto const identifier = std::to_integer<unsigned>(data.front());
    if (identifier == 0) {
      index_size_ = 1;
      index_crc_ = support::crc32(data);
      values_ = 0;
      value_ = {};
      return expect(stage::index);
    }
    if (progress.blocks_ == limits_.max_records_) {
      return status::fail({ errc::capacity_exceeded, field::block_count, position() });
    }
    next_ = stage::descriptor;
    required_ = (static_cast<std::size_t>(identifier) + 1) * word;
    return status::success();
  }

  auto descriptor_header(bytes data, decode_progress const &progress) noexcept -> status
  {
    header_size_ = data.size();
    auto const fields = data.first(data.size() - word);
    if (support::crc32(fields) != support::read_u32_le(data.last<word>())) { return mismatch(fields.size()); }
    body_ = {};
    auto const parsed = descriptor(fields, position()).parse(body_.info_);
    if (!parsed.has_value()) { return parsed; }
    auto const started = body_.start(check_, limits_, workspace_, progress);
    if (!started.has_value()) { return started; }
    return expect(stage::body);
  }

  auto trailer(bytes data, decode_progress &progress) noexcept -> status
  {
    auto const pad = padding(body_.packed());
    for (std::size_t i = 0; i < pad; ++i) {
      if (data.subspan(i).front() != std::byte{}) { return invalid(field::padding, i); }
    }
    auto const length = check_size(check_);
    auto const checksum = support::write_le(body_.checksum_);
    if (!std::ranges::equal(data.subspan(pad), bytes(checksum).first(length))) { return mismatch(pad); }
    if (length != 0 && progress.verified_bytes_ == progress.decoded_bytes_ - body_.plain()) {
      progress.verified_bytes_ = progress.decoded_bytes_;
    }
    auto const unpadded = header_size_ + body_.packed() + length;
    auto const record = records_.subspan(count_ * record_bytes, record_bytes);
    std::ranges::copy(support::write_le(unpadded), record.begin());
    std::ranges::copy(support::write_le(body_.plain()), record.last<sizeof(std::uint64_t)>().begin());
    ++progress.blocks_;
    ++count_;
    return expect(stage::tag);
  }

  auto index(bytes item) noexcept -> status
  {
    if (index_size_ >= max_index - word) { return invalid(field::payload_size); }
    ++index_size_;
    index_crc_ = support::extend_crc32(index_crc_, item);
    auto const needed = 1 + (count_ * 2);
    if (values_ < needed) {
      auto const complete = value_.push(item.front(), position());
      if (auto const *error = complete.error_if()) { return status::fail(*error); }
      if (!*complete.value_if()) { return expect(stage::index); }
      if (values_ == 0) {
        if (value_.value_ != count_) {
          return status::fail({ errc::invalid_frame, field::block_count, value_.start_ });
        }
      } else {
        auto const offset = (values_ - 1) * sizeof(std::uint64_t);
        auto const expected = support::read_le<std::uint64_t>(records_.subspan(offset).first<sizeof(std::uint64_t)>());
        if (value_.value_ != expected) {
          auto const part = values_ % 2 == 1 ? field::payload_size : field::plain_size;
          return status::fail({ errc::invalid_frame, part, value_.start_ });
        }
      }
      ++values_;
      value_ = {};
    } else if (item.front() != std::byte{}) {
      return invalid(field::padding);
    }
    if (values_ == needed && padding(index_size_) == 0) { return expect(stage::crc, word); }
    return expect(stage::index);
  }

  auto footer(bytes data, decode_progress &progress) noexcept -> status
  {
    constexpr std::size_t flags = 2 * sizeof(std::uint32_t);
    constexpr auto signature = flags + 2;
    if (support::crc32(data.subspan(word, flags - word + 2)) != support::read_u32_le(data.first<word>())) {
      return mismatch(0);
    }
    if (support::read_u32_le(data.subspan<word, word>()) != index_size_ / word) {
      return invalid(field::payload_size, word);
    }
    if (data.subspan(flags).front() != std::byte{}
        || data.subspan(flags + 1).front() != static_cast<std::byte>(check_)) {
      return invalid(field::flags, flags);
    }
    if (!std::ranges::equal(data.last(tail.size()), tail)) { return invalid(field::signature, signature); }
    if (progress.input_bytes_ - stream_start_ > max_vli) { return invalid(field::payload_size); }
    ++progress.frames_;
    return expect(stage::between);
  }

  auto dispatch(bytes data, decode_progress &progress) noexcept -> status
  {
    switch (next_) {
    case stage::header:
      return header(data);
    case stage::tag:
      return tag(data, progress);
    case stage::descriptor:
      return descriptor_header(data, progress);
    case stage::trailer:
      return trailer(data, progress);
    case stage::index:
      return index(data);
    case stage::crc:
      if (support::read_u32_le(data.first<word>()) != index_crc_) { return mismatch(0); }
      return expect(stage::footer, stream_header);
    case stage::footer:
      return footer(data, progress);
    case stage::between:
      if (data.front() != std::byte{}) { return invalid(field::padding); }
      return expect(stage::between);
    case stage::body:
      break;
    }
    return status::fail({ errc::invalid_state, field::session });
  }

  auto receive(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    if (pages.input_.empty()) {
      if (next_ == stage::between && pages.state_.final_ && padding(progress.input_bytes_) == 0) {
        return outcome::success(step_status::done);
      }
      return pages.missing(errc::truncated_input, field::input);
    }
    if (next_ == stage::between && pages.input_.front() != std::byte{} && padding(progress.input_bytes_) == 0) {
      return lz::transition(expect(stage::header, stream_header));
    }
    if (next_ == stage::header && progress.frames_ == limits_.max_streams_) {
      return outcome::fail({ errc::capacity_exceeded, field::frame_count, progress.bit_offset_ });
    }
    auto const left = limits_.max_input_bytes_ - progress.input_bytes_;
    if (left == 0) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
    if (metadata_ == limits_.max_metadata_bytes_) { return outcome::fail({ errc::capacity_exceeded, field::extra }); }
    auto const available = std::min(left, limits_.max_metadata_bytes_ - metadata_);
    auto const wanted = std::min<std::uint64_t>(available, required_ - field_.filled_);
    auto const previous = field_.filled_;
    auto const moved = field_.take(pages, previous + static_cast<std::size_t>(wanted));
    metadata_ += field_.filled_ - previous;
    if (!moved.has_value() || field_.filled_ != required_) { return lz::transition(moved); }
    return lz::transition(dispatch(bytes(field_.bytes_).first(required_), progress));
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits policy = {}) noexcept -> std::size_t
  {
    auto const child = lzma2::input_stream::workspace_size({ .dictionary_size_ = policy.max_dictionary_bytes_ });
    if (child == 0 || policy.max_records_ > (std::numeric_limits<std::size_t>::max() - child) / record_bytes) {
      return 0;
    }
    return child + (policy.max_records_ * record_bytes);
  }

  auto start(limits policy, std::span<std::byte> workspace) noexcept -> status
  {
    if (policy.max_dictionary_bytes_ < lzma::minimum_dictionary) {
      return status::fail({ errc::invalid_argument, field::dictionary });
    }
    auto const size = workspace_size(policy);
    if (size == 0) { return status::fail({ errc::numeric_overflow, field::workspace }); }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    limits_ = policy;
    auto const record_size = policy.max_records_ * record_bytes;
    workspace_ = workspace.first(size - record_size);
    records_ = workspace.subspan(size - record_size, record_size);
    return status::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    if (next_ != stage::body) { return receive(pages); }
    auto const advanced = body_.advance(pages);
    if (!advanced.has_value() || *advanced.value_if() != step_status::done) { return advanced; }
    limits_.max_chunks_ -= body_.chunks();
    auto const size = padding(body_.packed()) + check_size(check_);
    if (size == 0) { return lz::transition(trailer({}, pages.state_.progress_)); }
    return lz::transition(expect(stage::trailer, size));
  }
};
}// namespace dacoexec::detail::xz

namespace dacoexec::xz {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::codec::step_decoder<detail::xz::input_stream>;
}// namespace dacoexec::xz
#endif
