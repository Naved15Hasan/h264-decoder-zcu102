#ifndef CAVLC_IP_TOP_H
#define CAVLC_IP_TOP_H

#include "cavlc_types.h"
#include "module05_exp_golomb.h"
#include "module06_cavlc.h"

#ifndef __SYNTHESIS__
#include <vector>
#endif

// Top-level class for CAVLC IP Core (Module 06 + private Module 05)
class CavlcIpTop {
private:
    CavlcDecoder   m_decoder;
    CavlcFaultCode m_fault;

public:
    CavlcIpTop() : m_fault(FAULT_NONE) {}

    CavlcFaultCode get_fault() const { return m_fault; }

    // Synthesizable AXI4-Stream top-level entry point per AXI4-Stream specification
    // Inputs:
    //   - slice_data_stream: AXI4-Stream byte stream carrying slice NAL payload
    //   - slice_size_bytes: total byte count in slice
    //   - initial_bit_pos: bit offset where slice_data begins (from NALPARSER handoff)
    //   - ctx: slice header parameters from NALPARSER (first_mb_in_slice, num_mbs_in_slice, etc.)
    //   - frame_num: current frame index
    // Output:
    //   - out_stream: master AXI4-Stream carrying CavlcAxiStreamBeat to IQIT_IP
    bool decode_slice_stream(hls::stream<uint8_t> &slice_data_stream,
                             uint32_t slice_size_bytes, uint32_t initial_bit_pos,
                             const SliceContext &ctx, uint32_t frame_num,
                             hls::stream<CavlcAxiStreamBeat> &out_stream,
                             hls::stream<ap_uint<256>> &meta_stream);

#ifndef __SYNTHESIS__
    // Convenience overload for pointer-based callers in software testbenches
    bool decode_slice_stream(const uint8_t *slice_data, uint32_t slice_size_bytes, uint32_t initial_bit_pos,
                             const SliceContext &ctx, uint32_t frame_num,
                             hls::stream<CavlcAxiStreamBeat> &out_stream,
                             hls::stream<ap_uint<256>> &meta_stream);

    // Diagnostics / testbench entry point (provides mb_outputs and all_blocks for golden tracing)
    bool decode_slice(const uint8_t *slice_data, uint32_t slice_size_bytes, uint32_t initial_bit_pos,
                      const SliceContext &ctx, uint32_t frame_num,
                      std::vector<MacroblockOutput> &mb_outputs,
                      std::vector<std::vector<DecodedBlock>> &all_blocks,
                      hls::stream<CavlcAxiStreamBeat> &out_stream,
                      hls::stream<ap_uint<256>> &meta_stream);
#endif

};

#endif // CAVLC_IP_TOP_H
