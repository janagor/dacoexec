#ifndef DACOEXEC_CLI_SEVEN_ZIP_HPP
#define DACOEXEC_CLI_SEVEN_ZIP_HPP
#include "../encoder_driver.hpp"
#include "archive_io.hpp"
#include "temporary_output.hpp"
#include <CLI/CLI.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/seven_zip.hpp>
#include <dacoexec/xz/decoder.hpp>
#include <filesystem>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace dacoexec::cli {
class seven_zip_command
{
  CLI::App *list_;
  CLI::App *read_;
  CLI::App *create_;
  std::string archive_;
  std::string destination_;
  std::array<std::vector<std::string>, 3> groups_;
  std::string branch_ = "none";
  std::uint64_t selected_{};
  seven_zip::limits limits_{};
  static constexpr std::uint64_t default_input = 1ULL << 28U;
  std::uint64_t input_limit_ = default_input;
  static constexpr unsigned max_delta = 256;
  unsigned delta_{};
  bool force_{};

  struct content
  {
    std::string name_;
    std::vector<std::byte> bytes_;

    auto load(std::filesystem::path const &path, std::uint64_t &available) -> result<archive::kind>
    {
      using kind = result<archive::kind>;
      auto const name = path.filename().u8string();
      name_.assign(name.begin(), name.end());
      auto const status = std::filesystem::symlink_status(path);
      if (std::filesystem::is_directory(status)) { return kind::success(archive::kind::directory); }
      if (!std::filesystem::exists(status)) { return kind::fail({ errc::io_error, field::input }); }
      if (!std::filesystem::is_regular_file(status)) { return kind::fail({ errc::unsupported_coder, field::flags }); }
      auto const size = std::filesystem::file_size(path);
      if (size > available || size > bytes_.max_size()) {
        return kind::fail({ errc::input_limit_exceeded, field::input });
      }
      available -= size;
      file_source source(path);
      if (!source.open()) { return kind::fail({ errc::io_error, field::input }); }
      bytes_.resize(static_cast<std::size_t>(size));
      auto page = std::span(bytes_);
      while (!page.empty()) {
        auto const loaded = source(page);
        if (loaded.failed_ || loaded.count_ == 0) { return kind::fail({ errc::io_error, field::input }); }
        page = page.subspan(loaded.count_);
      }
      std::byte extra{};
      auto const last = source(std::span(&extra, 1));
      if (last.failed_ || last.count_ != 0) { return kind::fail({ errc::io_error, field::input }); }
      return kind::success(archive::kind::regular);
    }
  };

  auto create() const -> result<void>
  {
    auto const exists = std::filesystem::exists(archive_);
    if (exists && !force_) { return result<void>::fail({ errc::invalid_argument, field::output }); }
    std::size_t count = 0;
    for (auto const &group : groups_) {
      if (group.size() > limits_.max_entries_ - count) {
        return result<void>::fail({ errc::capacity_exceeded, field::member_count });
      }
      count += group.size();
    }
    std::vector<content> inputs(count);
    std::vector<seven_zip::file> files;
    auto remaining = input_limit_;
    for (auto method : { seven_zip::method::copy, seven_zip::method::lzma, seven_zip::method::lzma2 }) {
      for (auto const &name : groups_.at(static_cast<unsigned>(method))) {
        auto path = std::filesystem::path(name);
        if (!path.has_filename()) { path = path.parent_path(); }
        if (exists && std::filesystem::equivalent(path, archive_)) {
          return result<void>::fail({ errc::invalid_argument, field::output });
        }
        auto &input = inputs.at(files.size());
        auto const loaded = input.load(path, remaining);
        if (auto const *bad = loaded.error_if()) { return result<void>::fail(*bad); }
        files.push_back(
          { .name_ = input.name_, .data_ = input.bytes_, .method_ = method, .kind_ = *loaded.value_if() });
      }
    }
    seven_zip::encode_options options{ .limits_ = limits_ };
    options.limits_.max_input_bytes_ = input_limit_;
    options.filters_.delta_distance_ = delta_;
    if (branch_ == "arm") { options.filters_.branch_ = xz::bcj::arm; }
    if (branch_ == "powerpc") { options.filters_.branch_ = xz::bcj::powerpc; }
    temporary_output output(archive_);
    auto const built = client::require_complete(seven_zip::encode(files, output, options));
    if (!built.has_value()) { return built; }
    return output.publish(archive_, force_);
  }

public:
  explicit seven_zip_command(CLI::App &app)
    : list_(app.add_subcommand("7z-list", "List 7z entries by index, size, kind and escaped UTF-8 name")),
      read_(app.add_subcommand("7z-read", "Replay a 7z folder and publish only the chosen file")),
      create_(app.add_subcommand("7z-create", "Write a non-solid 7z archive by basename"))
  {
    for (auto *command : { list_, read_, create_ }) { command->add_option("archive", archive_)->required(); }
    for (auto *command : { read_, create_ }) {
      command->add_flag("--force", force_);
      command->add_option("--max-output-size", limits_.max_output_bytes_);
    }
    read_->add_option("index", selected_)->required();
    read_->add_option("output", destination_)->required();
    read_->add_option(
      "--max-folder-size", limits_.max_folder_bytes_, "Limit decoded folder size including solid siblings");
    create_->add_option("--max-input-size", input_limit_, "Total input staging limit (default 256 MiB)");
    create_->add_option("--copy", groups_.front(), "Files and empty directories to store");
    create_->add_option("--lzma", groups_.at(1), "Files for LZMA compression");
    create_->add_option("--lzma2", groups_.at(2), "Files for LZMA2 compression");
    create_->add_option("--delta", delta_, "Delta distance (0 disables)")->check(CLI::Range(0U, max_delta));
    create_->add_option("--branch", branch_, "Branch conversion")->check(CLI::IsMember({ "none", "arm", "powerpc" }));
  }

  [[nodiscard]] auto parsed() const -> bool { return list_->parsed() || read_->parsed() || create_->parsed(); }

  auto run() const -> result<void>
  {
    if (create_->parsed()) { return create(); }
    file_source source(archive_);
    if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
    seven_zip::index index;
    seven_zip::decoder reader;
    std::vector<std::byte> directory(seven_zip::index::workspace_size(limits_));
    std::vector<std::byte> scratch;
    auto const reset = index.reset(std::filesystem::file_size(archive_), limits_, directory);
    if (!reset.has_value()) { return reset; }
    bool found = false;
    for (;;) {
      auto const next = index.step(source, 4096);
      if (auto const *bad = next.error_if()) { return result<void>::fail(*bad); }
      if (*next.value_if() == seven_zip::index_status::done) { break; }
      if (*next.value_if() != seven_zip::index_status::entry) { continue; }
      auto const &item = index.current();
      if (list_->parsed()) {
        print_entry(item.info());
      } else if (item.info().index_ == selected_) {
        scratch.resize(item.workspace_size());
        auto const selected = reader.reset(item, limits_, scratch);
        if (!selected.has_value()) { return selected; }
        found = true;
      }
    }
    if (list_->parsed()) {
      std::cout.flush();
      if (!std::cout) { return result<void>::fail({ errc::io_error, field::output }); }
      return result<void>::success();
    }
    if (!found) { return result<void>::fail({ errc::invalid_argument, field::member_count }); }
    return publish_range(source, reader, archive_, destination_, force_);
  }
};
}// namespace dacoexec::cli
#endif
