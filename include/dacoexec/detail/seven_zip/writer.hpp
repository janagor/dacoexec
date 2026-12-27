//! Measure non-solid streams before publishing the seek-free 7z prefix.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_WRITER_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_WRITER_HPP
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/seven_zip/header.hpp>// IWYU pragma: export
#include <dacoexec/lzma/encoder.hpp>
#include <dacoexec/lzma2/encoder.hpp>

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
using codec::encode_result;

struct source
{
  bytes input_;
  xz::pipeline pipeline_;
  std::array<std::byte, codec::step_slice> page_{};
  std::size_t offset_{};
  std::size_t size_{};
  std::uint32_t crc_{};

  auto operator()(storage destination) noexcept -> read_result
  {
    if (offset_ == size_) {
      auto const part = input_.first(std::min(page_.size(), input_.size()));
      crc_ = support::extend_crc32(crc_, part);
      std::ranges::copy(part, page_.begin());
      auto const page = storage(page_).first(part.size());
      pipeline_.branch(page, false);
      pipeline_.delta(page, false);
      input_ = input_.subspan(part.size());
      offset_ = 0;
      size_ = part.size();
    }
    auto const count = std::min(destination.size(), size_ - offset_);
    std::ranges::copy(bytes(page_).subspan(offset_, count), destination.begin());
    offset_ += count;
    return { .count_ = count, .final_ = offset_ == size_ && input_.empty() };
  }
};

template<class Sink> class writer
{
  std::reference_wrapper<Sink> sink_;
  encode_options options_;
  std::stop_token stop_;
  encode_statistics stats_{};
  std::vector<folder> folders_;
  std::uint64_t total_{};
  std::uint64_t packed_{};

  auto write(bytes part) -> status
  {
    codec::encode_output output{ sink_.get(), options_.limits_.max_output_bytes_, stats_.output_bytes_ };
    return output.write(part);
  }

  auto stream(source &read, auto &send, folder const &item) -> status
  {
    if (item.method_ == method::copy) {
      std::array<std::byte, codec::step_slice> page{};
      while (!stop_.stop_requested()) {
        auto const got = read(page);
        auto const sent = send(bytes(page).first(got.count_));
        if (sent.failed_) { return status::fail({ errc::io_error, field::output }); }
        if (got.final_) { break; }
      }
      return status::success();
    }
    auto const encoded =
      item.method_ == method::lzma
        ? dacoexec::lzma::encode(
            read, send, { .properties_ = item.props_, .size_ = item.plain_, .raw_ = true, .end_marker_ = false }, stop_)
        : dacoexec::lzma2::encode(read, send, { .properties_ = item.props_ }, stop_);
    if (auto const *bad = encoded.error_if()) { return status::fail(*bad); }
    return status::success();
  }

  auto process(bytes data, folder &item, bool publish) -> status
  {
    source read{ .input_ = data, .pipeline_ = { .chain_ = item.filters_ } };
    std::uint64_t size = 0;
    std::uint32_t checksum = 0;
    std::optional<failure> error;
    auto const send = [&](bytes part) -> write_result {
      auto const limit = options_.limits_.max_output_bytes_;
      if (part.size() > limit - size) {
        error = failure{ errc::output_limit_exceeded, field::output };
        return { .failed_ = true };
      }
      size += part.size();
      checksum = support::extend_crc32(checksum, part);
      if (publish) {
        auto const sent = write(part);
        if (auto const *bad = sent.error_if()) {
          error = *bad;
          return { .failed_ = true };
        }
      }
      return { .accepted_ = part.size() };
    };
    auto const result = stream(read, send, item);
    if (error) { return status::fail(*error); }
    if (!result.has_value()) { return result; }
    if (publish) {
      stats_.input_bytes_ += data.size() - read.input_.size();
      if (stop_.stop_requested() && size != item.packed_) { return result; }
      if (size != item.packed_ || checksum != item.packed_crc_ || read.crc_ != item.plain_crc_) {
        return status::fail({ errc::invalid_argument, field::input });
      }
      ++stats_.blocks_;
    } else {
      item.plain_crc_ = read.crc_;
      item.packed_crc_ = checksum;
      item.packed_ = size;
    }
    return status::success();
  }

  auto prepare(file const &input) -> status
  {
    auto const &limits = options_.limits_;
    if (input.name_.size() > limits.max_name_bytes_) { return status::fail({ errc::capacity_exceeded, field::name }); }
    if (input.method_ > method::lzma2 || input.kind_ > archive::kind::directory
        || (input.kind_ == archive::kind::directory && !input.data_.empty())) {
      return status::fail({ errc::invalid_argument, field::flags });
    }
    auto const size = input.data_.size();
    if (size == 0) { return status::success(); }
    if (size > limits.max_input_bytes_ - total_) { return status::fail({ errc::input_limit_exceeded, field::input }); }
    if (size > limits.max_folder_bytes_ || size > limits.max_total_bytes_ - total_
        || folders_.size() >= limits.max_folders_) {
      return status::fail({ errc::capacity_exceeded, field::block_count });
    }
    total_ += size;
    folder item{};
    item.plain_ = size;
    item.method_ = input.method_;
    item.filters_ = options_.filters_;
    item.props_ = options_.properties_;
    if (item.method_ == method::lzma2) {
      auto const property = lzma2::dictionary_property(item.props_.dictionary_size_);
      item.props_.dictionary_size_ = lzma2::dictionary_size(std::to_integer<unsigned>(property));
    }
    if (item.dictionary() > limits.max_dictionary_bytes_) {
      return status::fail({ errc::capacity_exceeded, field::dictionary });
    }
    if (item.filters_.branch_ != xz::bcj::none) { ++item.coders_; }
    if (item.filters_.delta_distance_ != 0) { ++item.coders_; }
    if (item.coders_ > limits.max_coders_) { return status::fail({ errc::capacity_exceeded, field::block_count }); }
    auto const built = process(input.data_, item, false);
    if (!built.has_value() || stop_.stop_requested()) { return built; }
    if (item.packed_ > limits.max_output_bytes_ - packed_) {
      return status::fail({ errc::output_limit_exceeded, field::output });
    }
    packed_ += item.packed_;
    folders_.push_back(item);
    return status::success();
  }

public:
  writer(Sink &sink, encode_options options, std::stop_token stop)
    : sink_(sink), options_(options), stop_(std::move(stop))
  {}

  auto encode(files_view source_files) -> encode_result
  {
    auto const &limits = options_.limits_;
    if (!valid(limits) || !xz::valid(options_.filters_) || options_.filters_.start_offset_ != 0
        || !lzma2::supported(options_.properties_)) {
      return encode_result::fail({ errc::invalid_argument, field::limits });
    }
    if (source_files.size() > limits.max_entries_) {
      return encode_result::fail({ errc::capacity_exceeded, field::member_count });
    }
    std::vector<file> const inputs(source_files.begin(), source_files.end());
    for (auto const &input : inputs) {
      if (stop_.stop_requested()) { return encode_result::success(stats_); }
      auto const planned = prepare(input);
      if (auto const *bad = planned.error_if()) { return encode_result::fail(*bad); }
    }
    if (stop_.stop_requested()) { return encode_result::success(stats_); }
    buffer header(limits.max_header_bytes_);
    if (!inputs.empty()) {
      auto const built = header.directory(inputs, folders_);
      if (auto const *bad = built.error_if()) { return encode_result::fail(*bad); }
    }
    auto const remaining = limits.max_output_bytes_ - packed_;
    if (remaining < prefix_size || header.data_.size() > remaining - prefix_size) {
      return encode_result::fail({ errc::output_limit_exceeded, field::output });
    }
    auto const prefix = signature_header(packed_, header.data_);
    if (stop_.stop_requested()) { return encode_result::success(stats_); }
    auto const started = write(prefix);
    if (auto const *bad = started.error_if()) { return encode_result::fail(*bad); }
    std::size_t index = 0;
    for (auto const &input : inputs) {
      if (stop_.stop_requested()) { return encode_result::success(stats_); }
      if (input.data_.empty()) { continue; }
      auto const sent = process(input.data_, folders_.at(index++), true);
      if (auto const *bad = sent.error_if()) { return encode_result::fail(*bad); }
    }
    if (stop_.stop_requested()) { return encode_result::success(stats_); }
    auto const end = write(header.data_);
    if (auto const *bad = end.error_if()) { return encode_result::fail(*bad); }
    stats_.status_ = encode_status::complete;
    stats_.members_ = inputs.size();
    return encode_result::success(stats_);
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
