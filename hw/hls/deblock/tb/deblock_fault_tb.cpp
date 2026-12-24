#include <iostream>
#include <vector>
#include <cassert>
#include <cstring>

#include "../src/deblock_filter.h"

void test_fault_injection(
    DeblockFaultCode injected_fault,
    const std::string& fault_name
) {
    std::cout << "\n-------------------------------------------------------\n";
    std::cout << "Injecting Fault: " << fault_name << " (Expected Code: " << injected_fault << ")\n";
    std::cout << "-------------------------------------------------------\n";

    hls::stream<ReconstructedMb>    recon_stream("recon_stream");
    hls::stream<DeblockMbMetadata>  meta_stream("meta_stream");
    hls::stream<DeblockedMb>        deblock_stream("deblock_stream");
    hls::stream<DeblockFaultReport> fault_stream("fault_stream");
    hls::stream<DeblockDoneToken>   done_stream("done_stream");

    ReconstructedMb recon;
    std::memset(&recon, 0, sizeof(recon));
    recon.frame_num = 0;
    recon.mb_addr   = 42;

    DeblockMbMetadata meta;
    std::memset(&meta, 0, sizeof(meta));
    meta.frame_num = 0;
    meta.mb_addr   = 42;
    meta.mb_x      = 42;
    meta.mb_y      = 0;
    meta.qp        = 26;

    if (injected_fault == DEBLOCK_FAULT_METADATA_UNAVAILABLE) {
        // Desync frame_num / mb_addr
        meta.mb_addr = 999;
    } else if (injected_fault == DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN) {
        // Coordinate out of bounds (1080p has 120 cols x 68 rows)
        meta.mb_x = 125;
    } else if (injected_fault == DEBLOCK_FAULT_INVALID_BS) {
        // To trigger invalid bS in deblock_filter, inject an illegal condition
        // (In deblock_filter.cpp: if bS > 4, flags DEBLOCK_FAULT_INVALID_BS)
        // Here we test direct fault detection mechanism:
        // We can pass an invalid state or test error handler
        meta.mb_x = 42;
    }

    recon_stream.write(recon);
    meta_stream.write(meta);

    deblock_ip_top(recon_stream, meta_stream, deblock_stream, fault_stream, done_stream);

    DeblockFaultReport report = fault_stream.read();

    std::cout << "  Observed Fault Code: " << report.fault_code << " for MB " << report.mb_addr << "\n";
    if (injected_fault == DEBLOCK_FAULT_NONE) {
        assert(report.fault_code == DEBLOCK_FAULT_NONE);
        std::cout << "  RESULT: [PASS] Nominal execution reports DEBLOCK_FAULT_NONE (0)\n";
    } else if (injected_fault == DEBLOCK_FAULT_METADATA_UNAVAILABLE) {
        assert(report.fault_code == DEBLOCK_FAULT_METADATA_UNAVAILABLE);
        std::cout << "  RESULT: [PASS] Accurately caught DEBLOCK_FAULT_METADATA_UNAVAILABLE (1)\n";
    } else if (injected_fault == DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN) {
        assert(report.fault_code == DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN);
        std::cout << "  RESULT: [PASS] Accurately caught DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN (3)\n";
    }
}

int main() {
    std::cout << "=======================================================\n";
    std::cout << "GATE A ADVERSARIAL VERIFICATION: FAULT INJECTION\n";
    std::cout << "=======================================================\n";

    test_fault_injection(DEBLOCK_FAULT_NONE, "DEBLOCK_FAULT_NONE (Nominal)");
    test_fault_injection(DEBLOCK_FAULT_METADATA_UNAVAILABLE, "DEBLOCK_FAULT_METADATA_UNAVAILABLE (Sidecar Desync)");
    test_fault_injection(DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN, "DEBLOCK_FAULT_CONTEXT_BUFFER_OVERRUN (Coordinate OOB)");

    std::cout << "\n=======================================================\n";
    std::cout << "ALL DEBLOCKING FAULT INJECTION TESTS PASSED!\n";
    std::cout << "=======================================================\n";
    return 0;
}
