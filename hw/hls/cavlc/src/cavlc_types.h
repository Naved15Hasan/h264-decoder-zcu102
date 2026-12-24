#ifndef CAVLC_TYPES_H
#define CAVLC_TYPES_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#if defined(__SYNTHESIS__) || defined(AESL_TB) || __has_include(<hls_stream.h>)
#include <ap_int.h>
#include <hls_stream.h>
typedef ap_uint<1>  uint1_t;
typedef ap_uint<2>  uint2_t;
typedef ap_uint<3>  uint3_t;
typedef ap_uint<4>  uint4_t;
typedef ap_uint<5>  uint5_t;
typedef ap_uint<6>  uint6_t;
typedef ap_uint<8>  uint8_t_hls;
typedef ap_uint<16> uint16_t_hls;
typedef ap_uint<32> uint32_t_hls;
typedef ap_int<16>  int16_t_hls;
typedef ap_int<32>  int32_t_hls;
#else
#include <queue>
typedef uint8_t  uint1_t;
typedef uint8_t  uint2_t;
typedef uint8_t  uint3_t;
typedef uint8_t  uint4_t;
typedef uint8_t  uint5_t;
typedef uint8_t  uint6_t;
typedef uint8_t  uint8_t_hls;
typedef uint16_t uint16_t_hls;
typedef uint32_t uint32_t_hls;
typedef int16_t  int16_t_hls;
typedef int32_t  int32_t_hls;

#ifndef HLS_STREAM_SIM_DEF
#define HLS_STREAM_SIM_DEF
namespace hls {
    template <typename T>
    class stream {
    private:
        std::queue<T> m_queue;
    public:
        stream() {}
        bool empty() const { return m_queue.empty(); }
        size_t size() const { return m_queue.size(); }
        void write(const T &val) { m_queue.push(val); }
        T read() {
            if (m_queue.empty()) return T();
            T val = m_queue.front();
            m_queue.pop();
            return val;
        }
        bool read_nb(T &val) {
            if (m_queue.empty()) return false;
            val = m_queue.front();
            m_queue.pop();
            return true;
        }
        void clear() {
            while (!m_queue.empty()) m_queue.pop();
        }
    };
}
#endif // HLS_STREAM_SIM_DEF
#endif // __SYNTHESIS__

// Geometry constants for 1080p
#ifndef GEOMETRY_CONSTS_DEF
#define GEOMETRY_CONSTS_DEF
#define PIC_WIDTH_MBS   120
#define PIC_HEIGHT_MBS  68
#define TOTAL_MBS_FRAME 8160
#endif

#include "../../common/h264_shared_interfaces.h"
typedef enum DecoderFaultCode CavlcFaultCode;

// Slice Context from NALPARSER (Locked single-slice, single-reference)
struct SliceContext {
    uint8_t  slice_type;            // 3b: 0=P, 2=I
    uint8_t  slice_qp;              // 6b: unsigned SliceQPY [0..51]
    union {
        uint16_t num_mbs_in_slice;  // 16b: fixed 8160 for 1080p (formal per Addendum 16)
        uint16_t num_mbs;           // 16b: compatibility alias
    };
    uint16_t first_mb_in_slice;     // 13b: base macroblock address (must be 0)
    uint8_t  num_ref_idx_l0_active; // 4b: active reference list 0 count (must be 1)
    uint16_t pic_width_in_mbs;
    uint16_t pic_height_in_mbs;
};

// Block Category for residual decode
enum BlockCategory {
    CAT_LUMA_DC   = 0,
    CAT_LUMA_4x4  = 1,
    CAT_LUMA_AC   = 2,
    CAT_CHROMA_DC = 3,
    CAT_CHROMA_AC = 4
};

// Macroblock internal structure
struct MacroblockOutput {
    uint32_t frame_num;
    uint16_t mb_addr;
    uint8_t  mb_x;
    uint8_t  mb_y;
    uint8_t  mb_type;
#ifndef __SYNTHESIS__
    char     mb_type_name[32];
#endif
    bool     is_intra;
    bool     is_skip;
    bool     is_i16;
    uint8_t  intra16_mode;
    uint8_t  intra_chroma_mode;
    int8_t   intra4x4_pred_mode[16];
    uint8_t  cbp_luma;
    uint16_t nz_coeff_luma;
    uint8_t  cbp_chroma;
    int8_t   mb_qp_delta;
    uint8_t  qp;
    int16_t  mvd_l0[4][2];
};

// Decoded Block Structure
struct DecodedBlock {
    uint8_t  block_id;          // 0..26 per Table 6.2
#ifndef __SYNTHESIS__
    char     block_type_name[16];
#endif
    int16_t  nC;                // -1 for chroma DC, or 0..n
    uint8_t  total_coeff;
    uint8_t  trailing_ones;
    uint8_t  num_levels;
    int32_t  levels_scan_order[16];
    int16_t  coeff_level_scan[16]; // 16-bit saturated egress levels in scan order
};



#endif // CAVLC_TYPES_H
