#include <array>
#include <cstddef>
#include <dacoexec/zip.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_zip_round_trip() -> bool
{
  using namespace dacoexec;
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return write_result{ bytes.size() };
  };
  zip::writer<decltype(sink)> writer(sink);
  for (auto const method : { zip::method::store, zip::method::deflate }) {
    auto source = [method](std::span<std::byte> page) {
      page.front() = method == zip::method::store ? std::byte{ 'a' } : std::byte{ 'b' };
      return read_result{ 1, true };
    };
    auto const sent = writer.add("same-name", source, method);
    if (!sent.has_value() || sent.value_if()->status_ != encode_status::complete) { return false; }
  }
  auto const finished = writer.finish();
  if (!finished.has_value() || finished.value_if()->status_ != encode_status::complete) { return false; }

  archive::memory_source const source{ wire };
  zip::index index;
  if (!index.reset(wire.size()).has_value()) { return false; }
  zip::decoder reader;
  bool selected = false;
  for (;;) {
    auto const next = index.step(source, 32);
    if (!next.has_value()) { return false; }
    if (*next.value_if() == zip::index_status::done) { break; }
    if (*next.value_if() == zip::index_status::entry && index.current().info_.index_ == 1) {
      selected = reader.reset(index.current()).has_value();
    }
  }
  if (!selected) { return false; }
  std::array<std::byte, 1> plain{};
  auto const decoded = reader.step(source, plain, 256);
  return decoded.has_value() && *decoded.value_if() == step_status::done && plain.front() == std::byte{ 'b' };
}
