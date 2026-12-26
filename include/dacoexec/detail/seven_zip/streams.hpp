//! Parse bounded, single-input 7z coder chains and map packed and solid streams.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_STREAMS_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_STREAMS_HPP
#include <dacoexec/detail/seven_zip/wire.hpp>

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
struct coder
{
  std::uint64_t id_{};
  bytes properties_;
  unsigned next_ = coder_capacity;
  bool bound_{};

  void read(cursor &input) noexcept
  {
    auto const flags = input.byte();
    auto const width = flags & 15U;
    if ((flags & 0xc0U) != 0 || width == 0 || width > 8) {
      input.fail(field::flags);
      return;
    }
    for (auto byte : input.take(width)) { id_ = (id_ << 8U) | std::to_integer<unsigned>(byte); }
    if ((flags & 16U) != 0) {
      auto const sources = input.number();
      auto const outputs = input.number();
      if (sources == 0 || outputs == 0) { input.fail(field::block_count); }
      if (sources != 1 || outputs != 1) { input.fail(field::block_type, errc::unsupported_coder); }
    }
    if ((flags & 32U) != 0) { properties_ = input.blob(); }
  }

  void unpack(cursor &input, folder &dest) const noexcept
  {
    if (id_ == 0 && properties_.empty()) { return; }
    if (id_ == 0x030101 && properties_.size() == 5) {
      dest.method_ = method::lzma;
      dest.props_ = lzma::unpack(properties_.front(), support::read_u32_le(properties_.subspan<1, 4>()));
      if (!lzma::valid(dest.props_)) { input.fail(field::flags); }
      if (dest.props_.lc_ + dest.props_.lp_ > lzma2::context_bits) {
        input.fail(field::flags, errc::unsupported_coder);
      }
      return;
    }
    if (id_ == 0x21 && properties_.size() == 1) {
      dest.method_ = method::lzma2;
      dest.props_.dictionary_size_ = lzma2::dictionary_size(std::to_integer<unsigned>(properties_.front()));
      if (dest.props_.dictionary_size_ == 0) { input.fail(field::dictionary); }
      return;
    }
    if (id_ == 0 || id_ == 0x030101 || id_ == 0x21) {
      input.fail(field::flags);
      return;
    }
    input.fail(field::method, errc::unsupported_coder);
  }

  void filter(cursor &input, xz::filters &chain) const noexcept
  {
    if (chain.branch_ != xz::bcj::none) {
      input.fail(field::block_type, errc::unsupported_coder);
      return;
    }
    if (id_ == 3 && chain.delta_distance_ == 0) {
      if (properties_.size() != 1) {
        input.fail(field::flags);
        return;
      }
      chain.delta_distance_ = std::to_integer<unsigned>(properties_.front()) + 1;
    } else if (id_ == 0x03030501 || id_ == 7) {
      chain.branch_ = xz::bcj::arm;
    } else if (id_ == 0x03030205 || id_ == 5) {
      chain.branch_ = xz::bcj::powerpc;
    } else {
      input.fail(field::method, errc::unsupported_coder);
    }
    if (id_ != 3 && !properties_.empty()) { input.fail(field::flags, errc::unsupported_coder); }
  }
};

inline void graph(cursor &input, folder &dest, limits const &policy) noexcept
{
  auto const count = input.bounded(policy.max_coders_, field::block_count);
  if (count == 0) {
    input.fail(field::block_count);
    return;
  }
  dest.coders_ = count;
  std::array<coder, coder_capacity> nodes{};
  for (auto &node : std::span(nodes).first(count)) { node.read(input); }
  for (unsigned pair = 1; pair < count; ++pair) {
    auto const target = input.number();
    auto const source = input.number();
    if (target >= count || source >= count || target == source || !input.good()) {
      input.fail(field::block_type);
      return;
    }
    auto &from = nodes.at(static_cast<unsigned>(source));
    auto &target_node = nodes.at(static_cast<unsigned>(target));
    if (target_node.bound_ || from.next_ != coder_capacity) {
      input.fail(field::block_type);
      return;
    }
    target_node.bound_ = true;
    from.next_ = static_cast<unsigned>(target);
  }
  if (!input.good()) { return; }
  unsigned current = 0;
  while (current < count && nodes.at(current).bound_) { ++current; }
  for (unsigned index = 0; index < count; ++index) {
    if (current >= count) {
      input.fail(field::block_type);
      return;
    }
    auto const &node = nodes.at(current);
    if (index == 0) {
      node.unpack(input, dest);
    } else {
      node.filter(input, dest.filters_);
    }
    current = node.next_;
  }
  if (current != coder_capacity) { input.fail(field::block_type); }
  if (dest.dictionary() > policy.max_dictionary_bytes_) { input.fail(field::dictionary, errc::capacity_exceeded); }
}

// The hard limits bound every loop. No fields are allocated from untrusted counts.
struct streams
{
  std::array<folder, folder_capacity> folders_{};
  std::array<part, entry_capacity> parts_{};
  unsigned count_{};
  unsigned entries_{};
  std::uint64_t packed_start_{};
  std::uint64_t total_{};

  void checks(cursor &input, bool packed) noexcept
  {
    if (!input.accept(id::crc)) { return; }
    auto const defined = input.defined(count_);
    for (unsigned index = 0; index < count_ && input.good(); ++index) {
      if (defined.empty() || marked(defined, index)) {
        auto &item = folders_.at(index);
        auto &checksum = packed ? item.packed_crc_ : item.plain_crc_;
        checksum = input.little<std::uint32_t>();
      }
    }
  }

  void pack(cursor &input, unsigned cap, std::uint64_t end) noexcept
  {
    input.expect(id::pack);
    auto const start = input.number();
    if (end < prefix_size || start > end - prefix_size) {
      input.fail(field::input);
      return;
    }
    packed_start_ = prefix_size + start;
    auto offset = packed_start_;
    count_ = input.bounded(cap, field::block_count);
    if (count_ == 0) {
      input.fail(field::block_count);
      return;
    }
    input.expect(id::size);
    for (auto &item : std::span(folders_).first(count_)) {
      item = {};
      item.offset_ = offset;
      item.packed_ = input.number();
      if (item.packed_ > end - offset) {
        input.fail(field::payload_size);
        return;
      }
      offset += item.packed_;
    }
    if (offset != end) {
      input.fail(field::payload_size);
      return;
    }
    checks(input, true);
    input.expect(id::end);
  }

  void unpack(cursor &input, limits const &policy, bool encoded) noexcept
  {
    input.expect(id::unpack);
    input.expect(id::folder);
    if (input.number() != count_) {
      input.fail(field::block_count);
      return;
    }
    input.internal();
    auto const active = std::span(folders_).first(count_);
    for (auto &item : active) {
      graph(input, item, policy);
      if (!input.good()) { return; }
    }
    input.expect(id::unpack_size);
    total_ = 0;
    for (auto &item : active) {
      item.plain_ = input.number();
      for (unsigned index = 1; index < item.coders_; ++index) {
        if (input.number() != item.plain_) {
          input.fail(field::plain_size);
          return;
        }
      }
      if (item.method_ == method::copy && item.packed_ != item.plain_) {
        input.fail(field::payload_size);
        return;
      }
      if (encoded) {
        if (item.plain_ > policy.max_expanded_header_bytes_) {
          input.fail(field::extra, errc::capacity_exceeded);
          return;
        }
      } else if (item.plain_ > policy.max_folder_bytes_ || item.plain_ > policy.max_total_bytes_ - total_) {
        input.fail(field::plain_size, errc::capacity_exceeded);
        return;
      }
      total_ += item.plain_;
    }
    checks(input, false);
    input.expect(id::end);
  }

  void subchecks(cursor &input, unsigned count) noexcept
  {
    auto const defined = input.defined(count);
    unsigned index = 0;
    for (auto const &item : std::span(folders_).first(count_)) {
      if (item.count_ == 1 && item.plain_crc_) { continue; }
      for (auto &file : std::span(parts_).subspan(item.first_, item.count_)) {
        if (!input.good()) { return; }
        if (defined.empty() || marked(defined, index)) { file.crc_ = input.little<std::uint32_t>(); }
        ++index;
      }
    }
  }

  void sizes(cursor &input, std::span<folder const> active) noexcept
  {
    for (auto const &item : active) {
      auto remaining = item.plain_;
      for (unsigned index = 0; index < item.count_; ++index) {
        auto &file = parts_.at(item.first_ + index);
        file = {};
        file.size_ = index + 1 == item.count_ ? remaining : input.number();
        if (file.size_ > remaining) {
          input.fail(field::plain_size);
          return;
        }
        remaining -= file.size_;
        if (item.count_ == 1) { file.crc_ = item.plain_crc_; }
      }
    }
  }

  void split(cursor &input, unsigned cap) noexcept
  {
    auto const present = input.accept(id::substreams);
    auto const counts = present && input.accept(id::counts);
    auto const active = std::span(folders_).first(count_);
    entries_ = 0;
    unsigned digests = 0;
    for (auto &item : active) {
      item.first_ = entries_;
      if (counts) { item.count_ = input.bounded(cap, field::member_count); }
      if (item.count_ == 0) {
        input.fail(field::member_count);
        return;
      }
      if (item.count_ > cap - entries_) {
        input.fail(field::member_count, errc::capacity_exceeded);
        return;
      }
      entries_ += item.count_;
      if (item.count_ != 1 || !item.plain_crc_) { digests += item.count_; }
    }
    auto const has_sizes = present && input.accept(id::size);
    if (!has_sizes && entries_ != count_) {
      input.fail(field::plain_size);
      return;
    }
    sizes(input, active);
    if (!input.good()) { return; }
    if (present) {
      if (input.accept(id::crc)) { subchecks(input, digests); }
      input.expect(id::end);
    }
  }

  void read(cursor &input, limits const &policy, std::uint64_t end, bool encoded) noexcept
  {
    pack(input, encoded ? 1U : policy.max_folders_, end);
    if (input.good()) { unpack(input, policy, encoded); }
    if (input.good()) { split(input, encoded ? 1U : policy.max_entries_); }
    input.expect(id::end);
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
