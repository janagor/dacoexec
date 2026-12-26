#ifndef DACOEXEC_CLI_TAR_HPP
#define DACOEXEC_CLI_TAR_HPP
#include "../encoder_driver.hpp"
#include "archive_io.hpp"
#include "temporary_output.hpp"
#include <CLI/CLI.hpp>
#include <dacoexec/tar.hpp>
#include <string>
#include <vector>

namespace dacoexec::cli {
class tar_source
{
  std::span<std::string const> files_;
  std::string name_;
  std::optional<file_source> source_;

public:
  explicit tar_source(std::span<std::string const> files) : files_(files) {}

  auto next() -> tar::next_file
  {
    source_.reset();
    if (files_.empty()) { return tar::next_file::success({}); }
    std::filesystem::path path(files_.front());
    files_ = files_.subspan(1);
    if (!path.has_filename()) { path = path.parent_path(); }
    name_ = path.filename().string();
    auto const status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_directory(status)) {
      name_ += '/';
      return tar::next_file::success(
        tar::file{ .name_ = name_, .size_ = 0, .modified_ = 0, .kind_ = archive::kind::directory });
    }
    if (!std::filesystem::exists(status)) { return tar::next_file::fail({ errc::io_error, field::input }); }
    if (!std::filesystem::is_regular_file(status)) {
      return tar::next_file::fail({ errc::unsupported_coder, field::method });
    }
    source_.emplace(path);
    if (!source_->open()) { return tar::next_file::fail({ errc::io_error, field::input }); }
    return tar::next_file::success(tar::file{ .name_ = name_, .size_ = std::filesystem::file_size(path) });
  }

  auto operator()(std::span<std::byte> page) -> read_result
  {
    if (!source_) { return { .failed_ = true }; }
    return (*source_)(page);
  }
};

class tar_command
{
  CLI::App *list_;
  CLI::App *read_;
  CLI::App *create_;
  std::string archive_;
  std::string destination_;
  std::string compression_ = "none";
  std::vector<std::string> files_;
  std::uint64_t selected_{};
  std::uint64_t limit_ = std::numeric_limits<std::uint64_t>::max();
  bool force_{};
  bool pax_{};

  auto create() const -> result<void>
  {
    if (std::filesystem::exists(archive_)) {
      if (!force_) { return result<void>::fail({ errc::invalid_argument, field::output }); }
      for (auto const &name : files_) {
        if (std::filesystem::equivalent(archive_, name)) {
          return result<void>::fail({ errc::invalid_argument, field::output });
        }
      }
    }
    temporary_output output(archive_);
    tar_source source(files_);
    auto compression = tar::compression::none;
    if (compression_ == "gzip") { compression = tar::compression::gzip; }
    if (compression_ == "bzip2") { compression = tar::compression::bzip2; }
    auto const status =
      client::require_complete(tar::encode(source, output, { .compression_ = compression, .pax_ = pax_ }));
    if (!status.has_value()) { return status; }
    return output.publish(archive_, force_);
  }

  static auto pump(file_source &source, auto &reader, std::optional<temporary_output> &output) -> result<void>
  {
    constexpr std::size_t page_size = 4096;
    std::array<std::byte, page_size> input{};
    std::array<std::byte, page_size> page{};
    std::span<std::byte const> pending;
    bool final = false;
    for (;;) {
      if (pending.empty() && !final) {
        auto const read = source(input);
        if (read.failed_ || (!read.final_ && !read.count_)) {
          return result<void>::fail({ errc::io_error, field::input });
        }
        pending = std::span(input).first(read.count_);
        final = read.final_;
      }
      auto const status = reader.step(pending, final, page, page_size);
      if (auto const *error = status.error_if()) { return result<void>::fail(*error); }
      pending = pending.subspan(reader.progress().consumed_);
      if (output) {
        auto const sent = output->write(std::span(page).first(reader.progress().written_));
        if (!sent.has_value()) { return sent; }
      } else if (*status.value_if() == tar::status::entry) {
        print_entry(reader.current());
      }
      if (*status.value_if() == tar::status::done) { break; }
    }
    return result<void>::success();
  }

  template<class Decoder> auto scan() const -> result<void>
  {
    file_source source(archive_);
    if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
    std::optional<temporary_output> output;
    std::optional<std::uint64_t> selected;
    if (read_->parsed()) {
      if (std::filesystem::exists(destination_) && (!force_ || std::filesystem::equivalent(archive_, destination_))) {
        return result<void>::fail({ errc::invalid_argument, field::output });
      }
      output.emplace(destination_);
      selected = selected_;
    }
    Decoder reader;
    std::vector<std::byte> scratch(Decoder::workspace_size());
    auto const reset = reader.reset({ .max_output_bytes_ = limit_ }, selected, scratch);
    if (!reset.has_value()) { return reset; }
    auto const pumped = pump(source, reader, output);
    if (!pumped.has_value()) { return pumped; }
    if (output) { return output->publish(destination_, force_); }
    std::cout.flush();
    if (!std::cout) { return result<void>::fail({ errc::io_error, field::output }); }
    return result<void>::success();
  }

public:
  explicit tar_command(CLI::App &app)
    : list_(app.add_subcommand("tar-list", "List TAR entries by index, size, kind and escaped name")),
      read_(app.add_subcommand("tar-read", "Scan TAR and publish one regular file to a chosen destination")),
      create_(app.add_subcommand("tar-create", "Write ustar entries from files and directories by basename"))
  {
    for (auto *command : { list_, read_, create_ }) {
      command->add_option("archive", archive_)->required();
      command->add_option("--compression", compression_, "Outer stream (default none)")
        ->check(CLI::IsMember({ "none", "gzip", "bzip2" }));
    }
    for (auto *command : { read_, create_ }) { command->add_flag("--force", force_); }
    read_->add_option("index", selected_)->required();
    read_->add_option("output", destination_)->required();
    read_->add_option("--max-output-size", limit_);
    create_->add_option("--file", files_, "Files and directories to add in order, without recursion");
    create_->add_flag("--pax", pax_, "Allow POSIX extended headers for long names and large sizes");
  }

  [[nodiscard]] auto parsed() const -> bool { return list_->parsed() || read_->parsed() || create_->parsed(); }

  auto run() const -> result<void>
  {
    if (create_->parsed()) { return create(); }
    if (compression_ == "gzip") { return scan<tar::gzip_decoder>(); }
    if (compression_ == "bzip2") { return scan<tar::bzip2_decoder>(); }
    return scan<tar::decoder>();
  }
};
}// namespace dacoexec::cli
#endif
