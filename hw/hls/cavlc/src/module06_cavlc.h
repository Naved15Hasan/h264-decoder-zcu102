#ifndef MODULE06_CAVLC_H
#define MODULE06_CAVLC_H

#include "cavlc_types.h"
#include "module05_exp_golomb.h"
#include "vlc_tables.h"

class CavlcDecoder {
private:
    // State line buffers for neighbor nC derivation
    // 120 MBs across frame width:
    // Luma: 4 columns per MB = 480 bytes
    // Cb: 2 columns per MB = 240 bytes
    // Cr: 2 columns per MB = 240 bytes
    uint8_t m_line_luma[PIC_WIDTH_MBS * 4];
    uint8_t m_line_cb[PIC_WIDTH_MBS * 2];
    uint8_t m_line_cr[PIC_WIDTH_MBS * 2];

    // Current MB 4x4 state
    uint8_t m_curr_luma[4][4];
    uint8_t m_curr_cb[2][2];
    uint8_t m_curr_cr[2][2];

    // Left MB 4x4 state
    uint8_t m_left_luma[4]; // right column of left MB
    uint8_t m_left_cb[2];   // right column of left MB
    uint8_t m_left_cr[2];   // right column of left MB
    bool    m_left_avail;

    // Slice context
    uint8_t m_slice_type;
    uint8_t m_slice_qp;
    int32_t m_curr_qp;
    int32_t m_cod_counter; // P-skip run counter (-1 = need read)

public:
    CavlcDecoder();
    void reset_slice(uint8_t slice_type, uint8_t slice_qp);

    // Decode one macroblock (synthesizable bounded array of 27 blocks)
    bool decode_macroblock(BitstreamReader &reader, uint32_t frame_num, uint16_t mb_addr,
                           uint8_t mb_x, uint8_t mb_y,
                           MacroblockOutput &mb_out,
                           DecodedBlock blocks_out[27], uint8_t &num_blocks);

private:
    // nC derivation
    int16_t derive_nc_luma(uint8_t mb_x, uint8_t mb_y, uint8_t bx, uint8_t by);
    int16_t derive_nc_luma_dc(uint8_t mb_x, uint8_t mb_y);
    int16_t derive_nc_chroma(uint8_t mb_x, uint8_t mb_y, uint8_t uv, uint8_t bx, uint8_t by);

    // Residual block decode
    bool decode_residual_block(BitstreamReader &reader, int16_t nC, uint8_t max_coeffs,
                               uint8_t start_idx, uint8_t block_id, const char *block_type_name,
                               DecodedBlock &blk_out);

    // VLC lookups
    bool lookup_coeff_token(BitstreamReader &reader, int16_t nC, uint8_t &total_coeff, uint8_t &trailing_ones);
    bool lookup_total_zeros(BitstreamReader &reader, uint8_t total_coeff, uint8_t max_coeffs, bool is_chroma_dc, uint8_t &total_zeros);
    bool lookup_run_before(BitstreamReader &reader, uint8_t zeros_left, uint8_t &run_before);
};

#endif // MODULE06_CAVLC_H
