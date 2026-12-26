#ifndef DACOEXEC_CLI_ZIP_HPP
#define DACOEXEC_CLI_ZIP_HPP

#include "../encoder_driver.hpp"
#include "archive_io.hpp"
#include "temporary_output.hpp"
#include <CLI/CLI.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/zip.hpp>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace dacoexec::cli {
class zip_command
{
  CLI::App *list_;
  CLI::App *read_;
  CLI::App *create_;
  std::string archive_;
  std::string destination_;
  std::vector<std::string> stored_;
  std::vector<std::string> deflated_;
  std::uint64_t selected_{};
  std::uint64_t limit_ = std::numeric_limits<std::uint64_t>::max();
  bool force_{};
  bool wide_{};

  auto create() const -> result<void>
  {
    auto const exists = std::filesystem::exists(archive_);
    if (exists && !force_) { return result<void>::fail({ errc::invalid_argument, field::output }); }
    temporary_output output(archive_);
    zip::writer<temporary_output> writer(output, { .zip64_ = wide_ });
    for (auto const method : { zip::method::store, zip::method::deflate }) {
      for (auto const &name : method == zip::method::store ? stored_ : deflated_) {
        if (exists && std::filesystem::equivalent(archive_, name)) {
          return result<void>::fail({ errc::invalid_argument, field::output });
        }
        file_source source(name);
        if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
        auto const added =
          client::require_complete(writer.add(std::filesystem::path(name).filename().string(), source, method));
        if (!added.has_value()) { return added; }
      }
    }
    auto const done = client::require_complete(writer.finish());
    if (!done.has_value()) { return done; }
    return output.publish(archive_, force_);
  }

  auto extract(file_source &source, zip::decoder &reader) const -> result<void>
  {
    if (std::filesystem::exists(destination_) && (!force_ || std::filesystem::equivalent(archive_, destination_))) {
      return result<void>::fail({ errc::invalid_argument, field::output });
    }
    temporary_output output(destination_);
    constexpr std::size_t page_size = 16384;
    std::array<std::byte, page_size> page{};
    for (;;) {
      auto const status = reader.step(source, page, 4096);
      if (auto const *error = status.error_if()) { return result<void>::fail(*error); }
      auto const sent = output.write(std::span(page).first(reader.progress().written_));
      if (!sent.has_value()) { return sent; }
      if (*status.value_if() == step_status::done) { return output.publish(destination_, force_); }
    }
  }

public:
  explicit zip_command(CLI::App &app)
    : list_(app.add_subcommand("zip-list", "List ZIP entries by index, size, kind and escaped name")),
      read_(app.add_subcommand("zip-read", "Verify one ZIP entry and publish it to a chosen file")),
      create_(app.add_subcommand("zip-create", "Write a ZIP archive with Store entries followed by Deflate entries"))
  {
    for (auto *command : { list_, read_, create_ }) { command->add_option("archive", archive_)->required(); }
    for (auto *command : { read_, create_ }) { command->add_flag("--force", force_); }
    read_->add_option("index", selected_)->required();
    read_->add_option("output", destination_)->required();
    read_->add_option("--max-output-size", limit_);
    create_->add_option("--store", stored_, "Files to store by basename");
    create_->add_option("--deflate", deflated_, "Files to deflate by basename");
    create_->add_flag("--zip64", wide_, "Emit ZIP64 sizes, offsets and directory");
  }

  [[nodiscard]] auto parsed() const -> bool { return list_->parsed() || read_->parsed() || create_->parsed(); }

  auto run() const -> result<void>
  {
    if (create_->parsed()) { return create(); }
    file_source source(archive_);
    if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
    zip::index index;
    zip::decoder reader;
    zip::limits const limits{ .max_output_bytes_ = limit_ };
    auto const reset = index.reset(std::filesystem::file_size(archive_), limits);
    if (!reset.has_value()) { return reset; }
    bool found = false;
    for (;;) {
      auto const next = index.step(source, 4096);
      if (auto const *error = next.error_if()) { return result<void>::fail(*error); }
      if (*next.value_if() == zip::index_status::done) { break; }
      if (*next.value_if() != zip::index_status::entry) { continue; }
      auto const &item = index.current();
      if (list_->parsed()) {
        print_entry(item.info_);
      } else if (item.info_.index_ == selected_) {
        if (item.info_.kind_ != archive::kind::regular) {
          return result<void>::fail({ errc::invalid_argument, field::name });
        }
        auto const selected = reader.reset(item, limits);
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
    return extract(source, reader);
  }
};
}// namespace dacoexec::cli
#endif
