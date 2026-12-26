//! Keep a first-RLE run intact across source pages and block boundaries.
#ifndef DACOEXEC_DETAIL_BZIP2_RECORDS_HPP
#define DACOEXEC_DETAIL_BZIP2_RECORDS_HPP
#include <algorithm>
#include <cstddef>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::bzip2 {
class records
{
  std::size_t limit_;
  std::vector<std::byte> data_;
  block_crc crc_;
  std::byte pending_{};
  std::size_t count_ = 0;

  auto flush(auto &emit) -> result<void>
  {
    auto const status = emit(std::span<std::byte const>(data_), crc_.value());
    if (!status.has_value()) { return status; }
    data_.clear();
    crc_ = {};
    return status;
  }

  auto append(auto &emit) -> result<void>
  {
    auto const width = count_ < run_prefix ? count_ : run_prefix + 1;
    if (width > limit_ - data_.size()) {
      if (width > limit_) { return result<void>::fail({ errc::capacity_exceeded, field::plain_size }); }
      auto const status = flush(emit);
      if (!status.has_value()) { return status; }
    }
    crc_.append(pending_, count_);
    data_.insert(data_.end(), std::min(count_, run_prefix), pending_);
    if (count_ >= run_prefix) { data_.push_back(static_cast<std::byte>(count_ - run_prefix)); }
    count_ = 0;
    return result<void>::success();
  }

public:
  explicit records(std::size_t capacity) : limit_(capacity) { data_.reserve(capacity); }

  auto feed(std::span<std::byte const> page, auto &emit) -> result<void>
  {
    for (auto value : page) {
      if (count_ != 0 && (value != pending_ || count_ == max_run)) {
        auto const status = append(emit);
        if (!status.has_value()) { return status; }
      }
      pending_ = value;
      ++count_;
    }
    return result<void>::success();
  }

  auto finish(auto &emit) -> result<void>
  {
    if (count_ != 0) {
      auto const status = append(emit);
      if (!status.has_value()) { return status; }
    }
    return data_.empty() ? result<void>::success() : flush(emit);
  }
};
}// namespace dacoexec::detail::bzip2
#endif
