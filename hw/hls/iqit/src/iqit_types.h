#ifndef IQIT_TYPES_H
#define IQIT_TYPES_H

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

// Dedicated IQIT Fault Registry
enum IqitFaultCode {
    IQIT_FAULT_NONE              = 0, // Normal decoding
    IQIT_FAULT_UNEXPECTED_BEAT   = 1, // Unexpected beat count or premature stream termination
    IQIT_FAULT_SATURATION_CLAMP  = 2, // IDCT accumulator overflow / clamp triggered
    IQIT_FAULT_INVALID_TUSER     = 3  // Invalid TUSER metadata or block_id >= 27
};

#include "../../common/h264_shared_interfaces.h"

// Macroblock Residual Output (IQIT_IP -> Downstream Reconstruction / Prediction)
struct MacroblockResidual {
    uint32_t frame_num;
    uint16_t mb_addr;
    int16_t  residual_y[16][16]; // 16x16 luma residual samples (spatial raster order)
    int16_t  residual_u[8][8];   // 8x8 chroma Cb residual samples (spatial raster order)
    int16_t  residual_v[8][8];   // 8x8 chroma Cr residual samples (spatial raster order)
};

#endif // IQIT_TYPES_H
