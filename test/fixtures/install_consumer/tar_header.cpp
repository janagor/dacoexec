#include <dacoexec/tar.hpp>
#include <vector>

namespace {
struct sample_source
{
  bool sent_{};

  auto next() -> dacoexec::tar::next_file
  {
    if (sent_) { return dacoexec::tar::next_file::success({}); }
    sent_ = true;
    return dacoexec::tar::next_file::success(dacoexec::tar::file{ "message", 1 });
  }

  auto operator()(std::span<std::byte> page) const -> dacoexec::read_result
  {
    page.front() = std::byte{ 'a' };
    return { .count_ = 1, .final_ = true };
  }
};
}// namespace

[[nodiscard]] auto installed_tar_round_trip() -> bool
{
  namespace tar = dacoexec::tar;
  std::vector<std::byte> file;
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    file.insert(file.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = tar::encode(sample_source{}, sink, { .compression_ = tar::compression::gzip });
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }
  tar::gzip_decoder decoder;
  if (!decoder.reset({}, 0).has_value()) { return false; }
  std::array<std::byte, 1> output{};
  auto input = std::span(file);
  while (!decoder.progress().complete_) {
    auto const decoded = decoder.step(input, true, output, 32);
    if (!decoded.has_value()) { return false; }
    input = input.subspan(decoder.progress().consumed_);
  }
  return input.empty() && output.front() == std::byte{ 'a' } && decoder.progress().verified_bytes_ == 1;
}
