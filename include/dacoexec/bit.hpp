//! Checked MSB-first fields and native byte output iterators.
#ifndef DACOEXEC_BIT_HPP
#define DACOEXEC_BIT_HPP
#include <cstddef>
#include <dacoexec/detail/bit/codeword.hpp>
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec {
//! Call reset with storage and a valid bit count. The span must outlive the reader.
//! A failed field read leaves the current bit position intact.
using bit_reader = detail::bit::input;

//! Write the low 0 through 32 bits of a codeword, MSB first. Reject values
//! outside the stated width. A bounded span reports capacity_exceeded on
//! exhaustion. A native output iterator must have room for all bytes.
//! Host iterator exceptions propagate and permanently retire the writer.
//! Moving transfers pending output and retires the source before moving
//! the iterator. Failed move assignment leaves both writers retired.
//! Only finish emits a final partial byte. Repeated finish calls report
//! the same zero padding count. Destruction discards any pending bits.
template<class Out>
  requires requires { typename detail::bit::output<Out>; }
// NOLINTNEXTLINE(bugprone-exception-escape) A throwing host iterator must propagate move failures.
class bit_writer final : public detail::bit::output<Out>
{
public:
  using detail::bit::output<Out>::output;
};
template<class Out> bit_writer(Out) -> bit_writer<Out>;
template<std::size_t extent> bit_writer(std::span<std::byte, extent>) -> bit_writer<std::span<std::byte>>;
}// namespace dacoexec
#endif
