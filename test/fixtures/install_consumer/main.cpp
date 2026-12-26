#include <array>
#include <cstddef>
#include <dacoexec/dacoexec.hpp>
#include <vector>
[[nodiscard]] auto installed_huffman_round_trip() -> bool;
[[nodiscard]] auto installed_ans_round_trip() -> bool;
[[nodiscard]] auto installed_arithmetic_round_trip() -> bool;
[[nodiscard]] auto installed_views_round_trip() -> bool;
[[nodiscard]] auto installed_rle_round_trip() -> bool;
[[nodiscard]] auto installed_lz77_round_trip() -> bool;
[[nodiscard]] auto installed_lzss_round_trip() -> bool;
[[nodiscard]] auto installed_adaptive_huffman_round_trip() -> bool;
[[nodiscard]] auto installed_lz4_round_trip() -> bool;
[[nodiscard]] auto installed_snappy_round_trip() -> bool;
[[nodiscard]] auto installed_lzf_round_trip() -> bool;
[[nodiscard]] auto installed_lz78_round_trip() -> bool;
[[nodiscard]] auto installed_lzw_round_trip() -> bool;
[[nodiscard]] auto installed_bwt_rle_round_trip() -> bool;
[[nodiscard]] auto installed_ppm_round_trip() -> bool;
[[nodiscard]] auto installed_ppm3_round_trip() -> bool;
[[nodiscard]] auto installed_context_range_round_trip() -> bool;
[[nodiscard]] auto installed_fse_round_trip() -> bool;
[[nodiscard]] auto installed_bzip2_round_trip() -> bool;
[[nodiscard]] auto installed_gzip_round_trip() -> bool;
[[nodiscard]] auto installed_zlib_round_trip() -> bool;
[[nodiscard]] auto installed_png_round_trip() -> bool;
[[nodiscard]] auto installed_seven_zip_round_trip() -> bool;
[[nodiscard]] auto installed_tiff_round_trip() -> bool;
[[nodiscard]] auto installed_tar_round_trip() -> bool;
[[nodiscard]] auto installed_zstd_round_trip() -> bool;
[[nodiscard]] auto installed_lzma_round_trip() -> bool;
[[nodiscard]] auto installed_lzma2_round_trip() -> bool;
[[nodiscard]] auto installed_brotli_round_trip() -> bool;
[[nodiscard]] auto installed_flac_round_trip() -> bool;
[[nodiscard]] auto installed_xz_round_trip() -> bool;
[[nodiscard]] auto installed_gif_round_trip() -> bool;
[[nodiscard]] auto installed_qoi_round_trip() -> bool;
[[nodiscard]] auto installed_zip_round_trip() -> bool;
[[nodiscard]] auto installed_inflate() -> bool;
[[nodiscard]] auto installed_mtf_round_trip() -> bool;
[[nodiscard]] auto installed_packing_round_trip() -> bool;
[[nodiscard]] auto installed_timeseries_round_trip() -> bool;
[[nodiscard]] auto installed_numeric_round_trip() -> bool;
[[nodiscard]] auto installed_integer_round_trip() -> bool;
[[nodiscard]] auto installed_bwt_round_trip() -> bool;
[[nodiscard]] auto installed_bit_round_trip() -> bool;

int main()
{
  return installed_lzma2_round_trip() && installed_xz_round_trip() && installed_lzma_round_trip()
             && installed_zstd_round_trip() && installed_png_round_trip() && installed_tar_round_trip()
             && installed_seven_zip_round_trip() && installed_tiff_round_trip() && installed_gif_round_trip()
             && installed_qoi_round_trip() && installed_zip_round_trip() && installed_huffman_round_trip()
             && installed_ans_round_trip() && installed_arithmetic_round_trip() && installed_rle_round_trip()
             && installed_lz77_round_trip() && installed_lzss_round_trip() && installed_adaptive_huffman_round_trip()
             && installed_lzf_round_trip() && installed_lz78_round_trip() && installed_lzw_round_trip()
             && installed_bwt_rle_round_trip() && installed_ppm_round_trip() && installed_ppm3_round_trip()
             && installed_context_range_round_trip() && installed_fse_round_trip() && installed_inflate()
             && installed_gzip_round_trip() && installed_bzip2_round_trip() && installed_zlib_round_trip()
             && installed_views_round_trip() && installed_mtf_round_trip() && installed_bwt_round_trip()
             && installed_bit_round_trip() && installed_numeric_round_trip() && installed_packing_round_trip()
             && installed_timeseries_round_trip() && installed_integer_round_trip() && installed_lz4_round_trip()
             && installed_snappy_round_trip() && installed_brotli_round_trip() && installed_flac_round_trip()
           ? 0
           : 1;
}
