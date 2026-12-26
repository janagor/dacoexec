#include "../test/support/native_body.hpp"
#include "encode_schedules.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/detail/ans/payload.hpp>
#include <dacoexec/detail/bwt_rle/input_frame.hpp>
#include <dacoexec/detail/bwt_rle/pack.hpp>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/fse/input_frame.hpp>
#include <dacoexec/detail/fse/pack.hpp>
#include <dacoexec/detail/lz77/pack.hpp>
#include <dacoexec/detail/lz78/pack.hpp>
#include <dacoexec/detail/lzss/pack.hpp>
#include <dacoexec/detail/lzw/pack.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm/pack.hpp>
#include <dacoexec/detail/rle/frame.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm_decoder.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <span>
#include <utility>
#include <vector>

namespace {
template<class Encode, class Decode>
void check(std::span<std::byte const> input, Encode encode, Decode decode, unsigned expected_tag)
{
  auto const archive = encode(input);
  // The committed zero seed must exercise each expected tag, including RAW for FSE.
  if (input.size() >= 1024 && std::ranges::all_of(input, [](auto byte) { return byte == std::byte{ 0 }; })) {
    if (archive.size() <= 8 || std::to_integer<unsigned>(archive[8]) != expected_tag) { std::abort(); }
  }
  auto const restored = decode(archive);
  if (!std::ranges::equal(input, restored)) { std::abort(); }
}

constexpr auto strict = []<class Decoder>(auto const &archive) {
  constexpr std::size_t limit = 4096;
  std::vector<std::byte> scratch(Decoder::workspace_size(limit));
  std::vector<std::byte> output(limit);
  Decoder decoder;
  if (!decoder.reset({ limit, limit }, scratch).has_value()) { std::abort(); }
  auto const status = decoder.step(archive, true, output, 4 * limit);
  if (!status.has_value() || !decoder.progress().complete_) { std::abort(); }
  output.resize(decoder.progress().written_);
  return output;
};

void check_ans(std::span<std::byte const> input, std::size_t block_size)
{
  using coder = dacoexec::ans::entropy_coder;
  for (auto const &[selected, tag] :
    { std::pair{ coder::rans, 1U }, std::pair{ coder::tans, 2U }, std::pair{ coder::rans4, 3U } }) {
    check(
      input,
      [=](auto source) -> auto {
        return dacoexec::test::encode_schedules(
          source, dacoexec::ans::encode_options{ .block_size_ = block_size, .coder_ = selected });
      },
      [](auto const &archive) -> auto { return strict.template operator()<dacoexec::ans::decoder>(archive); },
      tag);
  }
  // Also force a private payload when RAW wins.
  if (input.empty()) { return; }
  namespace impl = dacoexec::detail::ans;
  namespace model = dacoexec::detail::model;
  model::entropy_table table;
  for (auto selected : { coder::rans, coder::rans4, coder::tans }) {
    impl::packed_candidate candidate;
    candidate.coder_ = selected;
    candidate.table_log_ =
      impl::tans::min_table_log
      + std::to_integer<unsigned>(input.front()) % (impl::tans::max_table_log - impl::tans::min_table_log + 1);
    auto const precision = selected == coder::tans ? candidate.table_log_ : model::wire_precision;
    if (!model::normalized_table(input, table, precision).has_value()) { std::abort(); }
    auto const encoded = candidate.pack(input, table, 2 * input.size() + 17);
    if (!encoded.has_value() || !*encoded.value_if()) { std::abort(); }
    model::entropy_output metadata;
    metadata.sparse(table);
    std::vector<std::byte> body(metadata.bytes().begin(), metadata.bytes().end());
    body.insert(body.end(), candidate.payload_.begin(), candidate.payload_.end());
    std::vector<std::byte> plain(input.size());
    auto const kind = static_cast<impl::native_kind>(static_cast<unsigned>(selected) + 1U);
    if (!dacoexec::test::unpack_body<impl::packed_body>(body, plain, kind, metadata.bytes().size()).has_value()
        || !std::ranges::equal(input, plain)) {
      std::abort();
    }
  }
}

// Exercise complete candidates even when they expand and RAW wins.
void check_model_candidates(std::span<std::byte const> input)
{
  if (!input.empty()) {
    dacoexec::detail::bwt_rle::candidate candidate;
    if (!candidate.build(input).has_value()) { std::abort(); }
    auto const &body = candidate.payload_;
    if (!std::ranges::equal(
          input, dacoexec::test::valid_body<dacoexec::detail::bwt_rle::packed_body>(body, input.size()))) {
      std::abort();
    }
  }
  dacoexec::detail::ppm::candidate ppm_candidate;
  constexpr auto max_shifts = 8U;
  constexpr auto flush_bytes = 5U;
  if (!ppm_candidate.pack(input, (max_shifts * input.size()) + flush_bytes).has_value()) { std::abort(); }
  auto const &range = ppm_candidate.payload_;
  if (!std::ranges::equal(input, dacoexec::test::valid_body<dacoexec::detail::ppm::packed_body>(range, input.size()))) {
    std::abort();
  }
  dacoexec::detail::fse::candidate entropy;
  constexpr std::size_t max_header = 417;
  auto const limit =
    max_header + ((dacoexec::detail::fse::encoder_log * input.size()) / dacoexec::detail::fse::octet) + 1;
  if (!entropy.pack(input, limit).has_value()) { std::abort(); }
  auto const &fse = entropy.payload_;
  if (!fse.empty()
      && !std::ranges::equal(
        input, dacoexec::test::valid_body<dacoexec::detail::fse::packed_body>(fse, input.size()))) {
    std::abort();
  }
}
}// namespace

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  auto const input = std::as_bytes(std::span(data, std::min(size, std::size_t{ 4096 })));
  // Keep frame count bounded while covering partial frames and model resets.
  auto const block_size = input.empty() ? 1024U : 1024U << (std::to_integer<unsigned>(input.front()) % 4U);
  for (auto coder : { dacoexec::arithmetic::entropy_coder::static_range,
         dacoexec::arithmetic::entropy_coder::adaptive_range,
         dacoexec::arithmetic::entropy_coder::binary,
         dacoexec::arithmetic::entropy_coder::context_binary }) {
    check(
      input,
      [=](auto source) {
        return dacoexec::test::encode_schedules(
          source, dacoexec::arithmetic::encode_options{ .block_size_ = block_size, .coder_ = coder });
      },
      [&](auto const &archive) { return strict.template operator()<dacoexec::arithmetic::decoder>(archive); },
      coder == dacoexec::arithmetic::entropy_coder::static_range     ? 1U
      : coder == dacoexec::arithmetic::entropy_coder::adaptive_range ? 2U
      : coder == dacoexec::arithmetic::entropy_coder::binary         ? 3U
                                                                     : 4U);
  }
  check_ans(input, block_size);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::huffman::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::huffman::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::rle::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::rle::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::lz77::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::lz77::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::lzss::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::lzss::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(
        source, dacoexec::adaptive_huffman::encode_options{ .block_size_ = block_size });
    },
    [&](
      auto const &archive) -> auto { return strict.template operator()<dacoexec::adaptive_huffman::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::lz78::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::lz78::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::lzw::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::lzw::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::bwt_rle::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::bwt_rle::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::ppm::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::ppm::decoder>(archive); },
    1U);
  check(
    input,
    [=](auto source) -> auto {
      return dacoexec::test::encode_schedules(source, dacoexec::fse::encode_options{ .block_size_ = block_size });
    },
    [&](auto const &archive) -> auto { return strict.template operator()<dacoexec::fse::decoder>(archive); },
    0U);
  // RAW fallback can hide errors in packets that are larger than their source.
  std::vector<std::byte> packets;
  if (!dacoexec::detail::rle::build_packets(input, {}, packets).has_value()) { std::abort(); }
  if (!std::ranges::equal(input, dacoexec::test::valid_body<dacoexec::detail::rle::packets>(packets, input.size()))) {
    std::abort();
  }
  auto const tokens = dacoexec::test::pack_body<dacoexec::detail::lz77::pack>(input);
  if (!std::ranges::equal(
        input, dacoexec::test::valid_body<dacoexec::detail::lz77::packed_body>(tokens, input.size()))) {
    std::abort();
  }
  auto const grouped = dacoexec::test::pack_body<dacoexec::detail::lzss::pack>(input);
  if (!std::ranges::equal(
        input, dacoexec::test::valid_body<dacoexec::detail::lzss::packed_body>(grouped, input.size()))) {
    std::abort();
  }
  auto const pairs = dacoexec::test::pack_body<dacoexec::detail::lz78::pack>(input);
  if (!std::ranges::equal(
        input, dacoexec::test::valid_body<dacoexec::detail::lz78::packed_body>(pairs, input.size()))) {
    std::abort();
  }
  auto const codes = dacoexec::test::pack_body<dacoexec::detail::lzw::pack>(input);
  if (!std::ranges::equal(input, dacoexec::test::valid_body<dacoexec::detail::lzw::packed_body>(codes, input.size()))) {
    std::abort();
  }
  check_model_candidates(input);
  return 0;
}
