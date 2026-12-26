#include <array>
#include <cstddef>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/execution.hpp>
#include <dacoexec/huffman.hpp>
#include <exec/static_thread_pool.hpp>
#include <iterator>
#include <sstream>
#include <stdexec/execution.hpp>
#include <type_traits>
#include <utility>
#include <vector>

int main()
{
  exec::static_thread_pool pool{ 2 };
  // Two compressed frames in the first batch and one RAW byte in the last.
  constexpr std::size_t block_size = 512;
  std::array<std::byte, block_size * 2 + 1> input{};
  std::vector<std::byte> const expected(input.begin(), input.end());
  std::vector<std::byte> output;
  auto sender = dacoexec::huffman::compress_parallel_on(
    pool.get_scheduler(), input, std::back_inserter(output), { .block_size_ = block_size, .max_in_flight_ = 2 });
  auto result = stdexec::sync_wait(std::move(sender));
  static_assert(
    std::is_same_v<std::remove_cvref_t<decltype(std::get<0>(*result))>, dacoexec::huffman::stream_statistics>);
  if (!result) { return 1; }
  std::vector<std::byte> decoded;
  auto decoded_result = stdexec::sync_wait(dacoexec::huffman::decompress_parallel_on(
    pool.get_scheduler(), output, std::back_inserter(decoded), { .max_in_flight_ = 2 }));
  static_assert(
    std::is_same_v<std::remove_cvref_t<decltype(std::get<0>(*decoded_result))>, dacoexec::huffman::stream_statistics>);
  if (!decoded_result || decoded != expected || output.size() >= input.size()) { return 1; }
  std::ostringstream stream;
  auto ans_sender = dacoexec::ans::compress_parallel_on(pool.get_scheduler(),
    input,
    stream,
    { .block_size_ = block_size, .max_in_flight_ = 2, .coder_ = dacoexec::ans::entropy_coder::rans4 });
  auto ans_result = stdexec::sync_wait(std::move(ans_sender));
  static_assert(
    std::is_same_v<std::remove_cvref_t<decltype(std::get<0>(*ans_result))>, dacoexec::ans::stream_statistics>);
  auto archive = stream.str();
  std::vector<std::byte> ans_decoded;
  auto ans_decoded_result = stdexec::sync_wait(
    dacoexec::ans::decompress_parallel_on(pool.get_scheduler(), archive, std::back_inserter(ans_decoded)));
  static_assert(
    std::is_same_v<std::remove_cvref_t<decltype(std::get<0>(*ans_decoded_result))>, dacoexec::ans::stream_statistics>);
  if (!ans_result || !ans_decoded_result || ans_decoded != expected || archive.size() >= input.size()) { return 1; }
  std::vector<std::byte> arithmetic_archive;
  auto arithmetic_result = stdexec::sync_wait(dacoexec::arithmetic::compress_parallel_on(pool.get_scheduler(),
    input,
    std::back_inserter(arithmetic_archive),
    { .block_size_ = block_size, .max_in_flight_ = 2, .coder_ = dacoexec::arithmetic::entropy_coder::adaptive_range }));
  std::vector<std::byte> arithmetic_decoded;
  auto arithmetic_decoded_result = stdexec::sync_wait(dacoexec::arithmetic::decompress_parallel_on(
    pool.get_scheduler(), arithmetic_archive, std::back_inserter(arithmetic_decoded)));
  static_assert(std::is_same_v<std::remove_cvref_t<decltype(std::get<0>(*arithmetic_result))>,
    dacoexec::arithmetic::stream_statistics>);
  return arithmetic_result && arithmetic_decoded_result && arithmetic_decoded == expected
             && arithmetic_archive.size() < input.size()
           ? 0
           : 1;
}
