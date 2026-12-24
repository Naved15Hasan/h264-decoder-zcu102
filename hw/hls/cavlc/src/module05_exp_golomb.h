#ifndef MODULE05_EXP_GOLOMB_H
#define MODULE05_EXP_GOLOMB_H

#include "cavlc_types.h"
#include <stdint.h>

class BitstreamReader {
private:
    hls::stream<uint8_t> &m_stream;
    uint32_t              m_size_bytes;
    uint32_t              m_bit_offset;
    CavlcFaultCode        m_fault;
    uint64_t              m_shift_reg;
    uint8_t               m_bits_in_reg;
    uint32_t              m_bytes_read;
    bool                  m_allow_eof;

public:
    BitstreamReader(hls::stream<uint8_t> &stream, uint32_t size_bytes, uint32_t initial_bit_pos = 0)
        : m_stream(stream), m_size_bytes(size_bytes), m_bit_offset(initial_bit_pos),
          m_fault(FAULT_NONE), m_shift_reg(0), m_bits_in_reg(0), m_bytes_read(0), m_allow_eof(false) {
        // Discard initial byte prefix if initial_bit_pos >= 8
        uint32_t discard_bytes = initial_bit_pos >> 3;
        for (uint32_t b = 0; b < discard_bytes && b < size_bytes; b++) {
            (void)m_stream.read();
            m_bytes_read++;
        }
        refill();
        uint8_t bit_discard = (uint8_t)(initial_bit_pos & 7);
        if (bit_discard > 0) {
            m_bits_in_reg -= bit_discard;
            // Do not use flush_bits here to avoid double-counting m_bit_offset
        }
    }

    void set_allow_eof(bool allow) {
        m_allow_eof = allow;
    }

    void refill_1byte() {
#pragma HLS INLINE
        if (m_bits_in_reg <= 56 && m_bytes_read < m_size_bytes) {
            if (m_allow_eof && m_stream.empty()) {
                m_shift_reg = (m_shift_reg << 8);
            } else {
                uint8_t b = m_stream.read();
                m_shift_reg = (m_shift_reg << 8) | (uint64_t)b;
            }
            m_bytes_read++;
            m_bits_in_reg += 8;
        }
    }

    void refill_4bytes() {
#pragma HLS INLINE
        refill_1byte();
        refill_1byte();
        refill_1byte();
        refill_1byte();
    }

    void refill() {
        for (int i = 0; i < 8; i++) {
            if (m_bits_in_reg > 56 || m_bytes_read >= m_size_bytes) break;
            if (m_allow_eof && m_stream.empty()) {
                m_shift_reg = (m_shift_reg << 8);
                m_bits_in_reg += 8;
                m_bytes_read++;
                continue;
            }
            uint8_t b = m_stream.read();
            m_bytes_read++;
            m_shift_reg = (m_shift_reg << 8) | (uint64_t)b;
            m_bits_in_reg += 8;
        }
    }

    uint32_t peek_bits_fast(uint8_t n) {
#pragma HLS INLINE
        if (n == 0) return 0;
        if (m_bits_in_reg == 0) {
            set_fault(FAULT_SLICE_BITSTREAM_UNDERRUN);
            return 0;
        }
        if (n > m_bits_in_reg) {
            uint8_t shift = n - m_bits_in_reg;
            return (uint32_t)((m_shift_reg & ((1ULL << m_bits_in_reg) - 1ULL)) << shift);
        }
        return (uint32_t)((m_shift_reg >> (m_bits_in_reg - n)) & ((1ULL << n) - 1ULL));
    }

    uint32_t get_bit_offset() const { return m_bit_offset; }
    uint32_t get_bytes_read() const { return m_bytes_read; }
    CavlcFaultCode get_fault() const { return m_fault; }
    void set_fault(CavlcFaultCode f) { if (m_fault == FAULT_NONE) m_fault = f; }

    bool has_more_bits() const {
        return (m_bits_in_reg > 0) || (m_bytes_read < m_size_bytes);
    }

    bool is_byte_aligned() const {
        return (m_bit_offset % 8) == 0;
    }

    uint32_t peek_bits(uint8_t n) {
        if (n == 0) return 0;
        if (m_bits_in_reg < n) {
            refill();
        }
        if (m_bits_in_reg == 0) {
            set_fault(FAULT_SLICE_BITSTREAM_UNDERRUN);
            return 0;
        }
        if (n > m_bits_in_reg) {
            // End of stream lookahead: return available bits left-aligned in n-bit window
            uint8_t shift = n - m_bits_in_reg;
            return (uint32_t)((m_shift_reg & ((1ULL << m_bits_in_reg) - 1ULL)) << shift);
        }
        return (uint32_t)((m_shift_reg >> (m_bits_in_reg - n)) & ((1ULL << n) - 1ULL));
    }

    void flush_bits(uint8_t n) {
        if (n > m_bits_in_reg) {
            m_bits_in_reg = 0;
            set_fault(FAULT_SLICE_BITSTREAM_UNDERRUN);
        } else {
            m_bits_in_reg -= n;
        }
        m_bit_offset += n;
    }


    uint32_t read_u(uint8_t n) {
#pragma HLS INLINE
        uint32_t val = peek_bits(n);
        flush_bits(n);
        return val;
    }

    uint32_t read_ue() {
        // Single-cycle bounded 32-bit window combinational leading zero count
        // H.264 clause 9.1 (Exp-Golomb parsing)
        uint32_t w = peek_bits(32);
        if (w == 0) {
            set_fault(FAULT_INVALID_MBTYPE);
            return 0;
        }
        uint8_t leading_zeros = (uint8_t)__builtin_clz(w);
        flush_bits(leading_zeros + 1);
        if (leading_zeros == 0) {
            return 0;
        }
        uint32_t info = read_u(leading_zeros);
        return ((1U << leading_zeros) - 1U) + info;
    }

    int32_t read_se() {
#pragma HLS INLINE
        uint32_t codeNum = read_ue();
        if (codeNum & 1) {
            return (int32_t)((codeNum + 1) >> 1);
        } else {
            return -(int32_t)(codeNum >> 1);
        }
    }
};

#endif // MODULE05_EXP_GOLOMB_H
