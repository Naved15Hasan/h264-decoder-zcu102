#ifndef IQIT_IP_TOP_H
#define IQIT_IP_TOP_H

#include "iqit_types.h"
#include "module07_iq_it.h"

// Top-level class for IQIT IP Core (Module 07)
class IqitIpTop {
private:
    InverseQuantTransform m_iqit;
    IqitFaultCode         m_fault;

public:
    IqitIpTop() : m_fault(IQIT_FAULT_NONE) {}

    IqitFaultCode get_fault() const { return m_fault; }

    // Stream one macroblock transaction from in_stream, compute residuals, and return residual
    bool process_macroblock_stream(hls::stream<CavlcAxiStreamBeat> &in_stream,
                                   uint32_t frame_num,
                                   MacroblockResidual &out_res,
                                   int8_t chroma_qp_index_offset = 0);

    // Stream an entire slice of macroblocks from in_stream to out_stream
    bool process_slice_stream(hls::stream<CavlcAxiStreamBeat> &in_stream,
                              uint32_t frame_num,
                              uint16_t num_mbs,
                              hls::stream<MacroblockResidual> &out_stream,
                              int8_t chroma_qp_index_offset = 0);
};

#endif // IQIT_IP_TOP_H
