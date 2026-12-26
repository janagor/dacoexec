//! DPC1 uses the same triple lookup and suffix order in both directions.
#ifndef DACOEXEC_PPM3_PACK_HPP
#define DACOEXEC_PPM3_PACK_HPP
#include <dacoexec/detail/ppm/pack.hpp>
#include <dacoexec/detail/ppm3/triples.hpp>

namespace dacoexec::detail::ppm3 {
using output_model = ppm::suffix_output<triples>;
}// namespace dacoexec::detail::ppm3
#endif
