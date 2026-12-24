#include "../src/iqit_ip_top.h"
#include <iostream>
#include <vector>
#include <cstdio>
#include <cstring>

static void emit_post_iqit_trace(FILE *f, const MacroblockResidual &res) {
    fprintf(f, "{\"stage\": \"post_iq_it\", \"frame_num\": %u, \"mb_addr\": %d, \"residual_y\": [", res.frame_num, res.mb_addr);
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int idx = y * 16 + x;
            if (idx > 0) fprintf(f, ", ");
            fprintf(f, "%d", res.residual_y[y][x]);
        }
    }
    fprintf(f, "], \"residual_u\": [");
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int idx = y * 8 + x;
            if (idx > 0) fprintf(f, ", ");
            fprintf(f, "%d", res.residual_u[y][x]);
        }
    }
    fprintf(f, "], \"residual_v\": [");
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int idx = y * 8 + x;
            if (idx > 0) fprintf(f, ", ");
            fprintf(f, "%d", res.residual_v[y][x]);
        }
    }
    fprintf(f, "]}\n");
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <axi_beats.bin> <post_iqit_out.jsonl> [frame_num]" << std::endl;
        return 1;
    }

    const char *beats_path = argv[1];
    const char *out_path = argv[2];
    uint32_t frame_num = (argc >= 4) ? std::stoul(argv[3]) : 0;

    FILE *f_in = fopen(beats_path, "rb");
    if (!f_in) {
        std::cerr << "Error opening input beats file: " << beats_path << std::endl;
        return 1;
    }

    FILE *f_out = fopen(out_path, "w");
    if (!f_out) {
        std::cerr << "Error opening output trace: " << out_path << std::endl;
        fclose(f_in);
        return 1;
    }

    IqitIpTop iqit_ip;
    size_t total_mbs = 0;
    size_t total_beats = 0;

    hls::stream<CavlcAxiStreamBeat> stream_queue;
    CavlcAxiStreamBeat beat;

    while (fread(&beat, sizeof(CavlcAxiStreamBeat), 1, f_in) == 1) {
        total_beats++;
        stream_queue.write(beat);

        if (beat.tlast) {
            MacroblockResidual res;
            bool ok = iqit_ip.process_macroblock_stream(stream_queue, frame_num, res);
            if (!ok) {
                std::cerr << "FATAL: IQIT failed on MB count " << total_mbs << " with fault: " << iqit_ip.get_fault() << std::endl;
                fclose(f_in);
                fclose(f_out);
                return 2;
            }
            emit_post_iqit_trace(f_out, res);
            total_mbs++;
            if (total_mbs % TOTAL_MBS_FRAME == 0) {
                frame_num++;
            }
        }
    }

    fclose(f_in);
    fclose(f_out);

    std::cout << "[IQIT_IP Standalone TB] Completed successfully!" << std::endl;
    std::cout << "  Total macroblocks processed: " << total_mbs << std::endl;
    std::cout << "  Total AXI4-Stream beats:     " << total_beats << std::endl;

    return 0;
}
