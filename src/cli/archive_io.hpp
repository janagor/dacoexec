#ifndef DACOEXEC_CLI_ARCHIVE_IO_HPP
#define DACOEXEC_CLI_ARCHIVE_IO_HPP

#include "temporary_output.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <string_view>

namespace dacoexec::cli {
// Use a private file stream with its default exception mask. A failed
// positional read is never treated as a successful empty page.
class file_source
{
  std::ifstream input_;

public:
  explicit file_source(std::filesystem::path const &path) : input_(path, std::ios::binary) {}

  [[nodiscard]] auto open() const noexcept -> bool { return input_.is_open(); }

  auto operator()(std::span<std::byte> page) noexcept -> read_result
  {
    constexpr std::size_t page_size = 4096;
    std::array<char, page_size> buffer{};
    auto const size = std::min(page.size(), buffer.size());
    input_.read(buffer.data(), static_cast<std::streamsize>(size));
    auto const count = static_cast<std::size_t>(input_.gcount());
    std::ranges::copy(std::as_bytes(std::span(buffer).first(count)), page.begin());
    return { .count_ = count, .final_ = input_.eof(), .failed_ = input_.bad() || (input_.fail() && !input_.eof()) };
  }

  auto operator()(std::uint64_t offset, std::span<std::byte> output) noexcept -> read_result
  {
    if (offset > static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max())) { return { .failed_ = true }; }
    input_.clear();
    input_.seekg(static_cast<std::streamoff>(offset));
    if (!input_) { return { .failed_ = true }; }
    return (*this)(output);
  }
};

// Publish only after a seekable decoder certifies the selected output.
inline auto publish_range(file_source &source,
  auto &reader,
  std::filesystem::path const &input,
  std::filesystem::path const &destination,
  bool force) -> result<void>
{
  if (std::filesystem::exists(destination) && (!force || std::filesystem::equivalent(input, destination))) {
    return result<void>::fail({ errc::invalid_argument, field::output });
  }
  temporary_output output(destination);
  constexpr std::size_t page_size = 16384;
  std::array<std::byte, page_size> page{};
  for (;;) {
    auto const status = reader.step(source, page, 4096);
    if (auto const *error = status.error_if()) { return result<void>::fail(*error); }
    auto const sent = output.write(std::span(page).first(reader.progress().written_));
    if (!sent.has_value()) { return sent; }
    if (*status.value_if() == step_status::done) { return output.publish(destination, force); }
  }
}

inline void print_entry(archive::entry const &item)
{
  std::cout << item.index_ << '\t';
  if (item.size_) {
    std::cout << *item.size_;
  } else {
    std::cout << '?';
  }
  std::cout << '\t' << (item.kind_ == archive::kind::directory ? "dir" : "file") << '\t';
  constexpr std::string_view digits = "0123456789abcdef";
  for (auto byte : item.name_) {
    auto const code = std::to_integer<unsigned>(byte);
    if (code >= ' ' && code <= '~' && code != '\\') {
      std::cout << static_cast<char>(code);
    } else {
      std::cout << "\\x" << digits.at(code / digits.size()) << digits.at(code % digits.size());
    }
  }
  std::cout << '\n';
}
}// namespace dacoexec::cli
#endif
