#ifndef MODULE07_IQ_IT_H
#define MODULE07_IQ_IT_H

#include "iqit_types.h"

class InverseQuantTransform {
private:
    bool m_clamp_fired;

public:
    InverseQuantTransform();

    bool was_clamped() const { return m_clamp_fired; }
    void clear_clamp_flag() { m_clamp_fired = false; }

    // 4x4 Inverse Discrete Cosine Transform per H.264 / JM inverse4x4
    // Accumulators: 32-bit signed (int32_t), Output: 16-bit signed (int16_t)
    // Clamps to [-32768, 32767] with saturation flag
    static void idct4x4(const int32_t W[4][4], int16_t res[4][4], bool &clamp_fired);
    static void idct4x4(const int32_t W[4][4], int16_t res[4][4]);

    // 4x4 Inverse Hadamard Transform for Intra_16x16 Luma DC per JM ihadamard4x4
    static void ihadamard4x4(const int32_t M4[4][4], int32_t M4_out[4][4]);

    // 2x2 Inverse Hadamard Transform for Chroma DC per JM ihadamard2x2
    static void ihadamard2x2(const int32_t tblock[4], int32_t block[4]);

    // Process macroblock residuals from parsed block coeff arrays directly
    void process_macroblock_coeffs(uint8_t qp, bool is_i16, bool is_skip,
                                   uint8_t mb_x, uint8_t mb_y, uint32_t frame_num,
                                   const bool has_block[27],
                                   const int16_t coeff_levels[27][16],
                                   MacroblockResidual &res,
                                   int8_t chroma_qp_index_offset = 0);

    // Static lookup tables
    static const int32_t dequant_coef[6][4][4];
    static const uint8_t SNGL_SCAN[16][2];
    static const uint8_t QP_SCALE_CR[52];
};

#endif // MODULE07_IQ_IT_H
