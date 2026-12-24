// RCA suite copy of verif/tests/realworld_verilator/tb_verilator_pub.cpp (original untouched).
// Adds: capture of the DISPLAY path output (m_axis_video, after DPB scan-out + OutFmt) for
// CAPTURE_FRAMES frames after the last decoded frame commits. Env: CAPTURE_OUT=<file> CAPTURE_FRAMES=<n>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>
#include "Vh264_decoder_top.h"
#include "verilated.h"

double sc_time_stamp() { return 0; }

struct AwReq {
    uint64_t addr;
    uint8_t  len;
    uint8_t  size;
};

struct ArReq {
    uint64_t addr;
    uint8_t  len;
    uint8_t  size;
    uint8_t  beat;
};

static inline int popcount16(uint16_t v) {
    int c = 0;
    for (int i = 0; i < 16; i++) if ((v >> i) & 1) c++;
    return c;
}

static const uint8_t kTailFraming[10] = {
    0x00, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x01, 0x00
};

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    if (argc < 5) {
        fprintf(stderr, "Usage: %s <bitstream> <target_frames> <yuv_out> <max_cycles> [--tail-framing]\n", argv[0]);
        return 2;
    }
    const char* bs_path = argv[1];
    int target_frames = atoi(argv[2]);
    const char* yuv_path = argv[3];
    uint64_t max_cycles = strtoull(argv[4], nullptr, 10);
    bool use_tail_framing = false;
    for (int i = 5; i < argc; i++) {
        if (strcmp(argv[i], "--tail-framing") == 0) use_tail_framing = true;
    }

    FILE* fp = fopen(bs_path, "rb");
    if (!fp) { perror("fopen bitstream"); return 2; }
    fseek(fp, 0, SEEK_END);
    size_t orig_fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    std::vector<uint8_t> bs(orig_fsz + (use_tail_framing ? 10 : 0));
    if (fread(bs.data(), 1, orig_fsz, fp) != orig_fsz) { perror("fread bitstream"); return 2; }
    fclose(fp);
    if (use_tail_framing) {
        memcpy(bs.data() + orig_fsz, kTailFraming, 10);
    }
    size_t fsz = bs.size();

    FILE* yuv_fp = fopen(yuv_path, "wb");
    if (!yuv_fp) { perror("fopen yuv_out"); return 2; }

    std::vector<uint8_t> mem(64ULL * 1024 * 1024, 0);
    auto* dut = new Vh264_decoder_top;

    dut->clk_core = 0; dut->clk_mem = 0;
    dut->aresetn_core = 0; dut->aresetn_mem = 0;
    dut->vtc_vsync = 0;
    dut->ddr4_base_addr_offset = 0;
    dut->s_axis_bitstream_tdata = 0; dut->s_axis_bitstream_tvalid = 0; dut->s_axis_bitstream_tlast = 0;
    dut->m_axis_video_tready = 1;
    dut->m_axi_deblock_awready = 0; dut->m_axi_deblock_wready = 0;
    dut->m_axi_deblock_bresp = 0; dut->m_axi_deblock_bvalid = 0;
    dut->m_axi_mc_arready = 0; dut->m_axi_mc_rresp = 0; dut->m_axi_mc_rlast = 0; dut->m_axi_mc_rvalid = 0;
    memset(dut->m_axi_mc_rdata, 0, sizeof(dut->m_axi_mc_rdata));
    dut->m_axi_disp_arready = 0; dut->m_axi_disp_rresp = 0; dut->m_axi_disp_rlast = 0; dut->m_axi_disp_rvalid = 0;
    memset(dut->m_axi_disp_rdata, 0, sizeof(dut->m_axi_disp_rdata));
    dut->s_axi_diag_awaddr = 0; dut->s_axi_diag_awvalid = 0;
    dut->s_axi_diag_wdata = 0; dut->s_axi_diag_wstrb = 0; dut->s_axi_diag_wvalid = 0;
    dut->s_axi_diag_bready = 0;
    dut->s_axi_diag_araddr = 0; dut->s_axi_diag_arvalid = 0; dut->s_axi_diag_rready = 1;

    auto step_clk = [&]() {
        dut->clk_core = 0; dut->clk_mem = 0; dut->eval();
        dut->clk_core = 1; dut->clk_mem = 1; dut->eval();
    };

    for (int i = 0; i < 20; i++) step_clk();
    dut->aresetn_core = 1; dut->aresetn_mem = 1;
    for (int i = 0; i < 20; i++) step_clk();

    auto read_diag = [&](uint8_t addr) -> uint32_t {
        dut->s_axi_diag_araddr = addr;
        dut->s_axi_diag_arvalid = 1;
        for (int t = 0; t < 50; t++) {
            step_clk();
            if (dut->s_axi_diag_arready) dut->s_axi_diag_arvalid = 0;
            if (dut->s_axi_diag_rvalid) {
                uint32_t v = dut->s_axi_diag_rdata;
                dut->s_axi_diag_arvalid = 0;
                step_clk();
                return v;
            }
        }
        dut->s_axi_diag_arvalid = 0;
        return 0xDEADDEADu;
    };

    std::deque<AwReq> aw_q;
    int b_cnt = 0;
    bool w_in_burst = false;
    uint64_t w_cur_addr = 0;
    uint8_t  w_cur_size = 4;

    std::deque<ArReq> mc_q, disp_q;
    uint64_t frame_wbytes = 0;
    uint64_t cur_slot = 0;
    bool slot_seen = false;
    size_t bs_idx = 0;
    int completed_frames = 0;
    uint64_t cyc = 0;
    uint64_t last_progress_cyc = 0;
    const uint64_t kStallTimeoutCycles = 2500000ULL;

    printf("[VERILATOR-PUB] Simulating %s (%zu B, tail_framing=%d, total=%zu B), target_frames=%d, max_cycles=%llu\n",
           bs_path, orig_fsz, (int)use_tail_framing, fsz, target_frames, (unsigned long long)max_cycles);
    fflush(stdout);

    const char* cap_path = getenv("CAPTURE_OUT");
    int cap_want = getenv("CAPTURE_FRAMES") ? atoi(getenv("CAPTURE_FRAMES")) : 1;
    FILE* cap_fp = cap_path ? fopen(cap_path, "wb") : nullptr;
    int cap_done = 0; bool cap_active = false; uint64_t cap_px = 0, cap_lines = 0;
    while (cyc < max_cycles && (completed_frames < target_frames || (cap_fp && cap_done < cap_want))) {
        dut->vtc_vsync = ((cyc % 10000) < 20) ? 1 : 0;
        if (bs_idx < fsz) {
            dut->s_axis_bitstream_tvalid = 1;
            dut->s_axis_bitstream_tdata = bs[bs_idx];
            dut->s_axis_bitstream_tlast = (bs_idx + 1 == fsz) ? 1 : 0;
        } else {
            dut->s_axis_bitstream_tvalid = 0;
            dut->s_axis_bitstream_tlast = 0;
        }

        dut->m_axi_deblock_awready = (aw_q.size() < 64 && b_cnt < 64) ? 1 : 0;
        dut->m_axi_deblock_wready  = (w_in_burst || !aw_q.empty()) ? 1 : 0;
        dut->m_axi_deblock_bvalid  = (b_cnt > 0) ? 1 : 0;

        dut->m_axi_mc_arready = (mc_q.size() < 32) ? 1 : 0;
        if (!mc_q.empty()) {
            ArReq& r = mc_q.front();
            uint64_t a = r.addr + ((uint64_t)r.beat << r.size);
            if (a + 32 <= mem.size()) memcpy(dut->m_axi_mc_rdata, &mem[a], 32);
            else memset(dut->m_axi_mc_rdata, 0, 32);
            dut->m_axi_mc_rvalid = 1;
            dut->m_axi_mc_rlast  = (r.beat == r.len) ? 1 : 0;
        } else {
            dut->m_axi_mc_rvalid = 0;
            dut->m_axi_mc_rlast  = 0;
        }

        dut->m_axi_disp_arready = (disp_q.size() < 32) ? 1 : 0;
        if (!disp_q.empty()) {
            ArReq& r = disp_q.front();
            uint64_t a = r.addr + ((uint64_t)r.beat << r.size);
            if (a + 16 <= mem.size()) memcpy(dut->m_axi_disp_rdata, &mem[a], 16);
            else memset(dut->m_axi_disp_rdata, 0, 16);
            dut->m_axi_disp_rvalid = 1;
            dut->m_axi_disp_rlast  = (r.beat == r.len) ? 1 : 0;
        } else {
            dut->m_axi_disp_rvalid = 0;
            dut->m_axi_disp_rlast  = 0;
        }

        dut->clk_core = 0; dut->clk_mem = 0; dut->eval();

        if (bs_idx < fsz && dut->s_axis_bitstream_tready) {
            bs_idx++;
            last_progress_cyc = cyc;
        }

        if (dut->m_axi_deblock_awvalid && dut->m_axi_deblock_awready) {
            uint64_t a = dut->m_axi_deblock_awaddr;
            aw_q.push_back({a, dut->m_axi_deblock_awlen, dut->m_axi_deblock_awsize});
            uint64_t s = a & ~0x3FFFFFULL;
            if (!slot_seen || (frame_wbytes == 0)) { cur_slot = s; slot_seen = true; }
            last_progress_cyc = cyc;
        }
        if (dut->m_axi_deblock_wvalid && dut->m_axi_deblock_wready) {
            if (!w_in_burst && !aw_q.empty()) {
                w_cur_addr = aw_q.front().addr;
                w_cur_size = aw_q.front().size;
                aw_q.pop_front();
                w_in_burst = true;
            }
            if (w_in_burst) {
                uint16_t strb = dut->m_axi_deblock_wstrb & 0xFFFFu;
                for (int b = 0; b < 16; b++) {
                    if (((strb >> b) & 1) && (w_cur_addr + b < mem.size())) {
                        mem[w_cur_addr + b] = (uint8_t)((dut->m_axi_deblock_wdata[b >> 2] >> (8 * (b & 3))) & 0xFFu);
                    }
                }
                frame_wbytes += (uint64_t)popcount16(strb);
                w_cur_addr += (1ULL << w_cur_size);
                if (dut->m_axi_deblock_wlast) { w_in_burst = false; b_cnt++; }
                last_progress_cyc = cyc;
            }
        }
        if (dut->m_axi_deblock_bvalid && dut->m_axi_deblock_bready && b_cnt > 0) b_cnt--;

        if (dut->m_axi_mc_arvalid && dut->m_axi_mc_arready) {
            mc_q.push_back({dut->m_axi_mc_araddr, dut->m_axi_mc_arlen, dut->m_axi_mc_arsize, 0});
            last_progress_cyc = cyc;
        }
        if (dut->m_axi_mc_rvalid && dut->m_axi_mc_rready && !mc_q.empty()) {
            if (mc_q.front().beat >= mc_q.front().len) mc_q.pop_front();
            else mc_q.front().beat++;
        }

        if (cap_fp && completed_frames >= target_frames && dut->m_axis_video_tvalid && dut->m_axis_video_tready) {
            if (dut->m_axis_video_tuser) {
                if (cap_active) { printf("[CAPTURE] frame %d ended early at px=%llu lines=%llu\n", cap_done, (unsigned long long)cap_px, (unsigned long long)cap_lines); cap_done++; }
                cap_active = (cap_done < cap_want); cap_px = 0; cap_lines = 0;
                if (cap_active) { printf("[CAPTURE] SOF frame %d @ cyc=%llu\n", cap_done, (unsigned long long)cyc); fflush(stdout); }
            }
            if (cap_active) {
                uint32_t d = dut->m_axis_video_tdata;
                uint8_t px[3] = {(uint8_t)(d & 0xFF), (uint8_t)((d >> 8) & 0xFF), (uint8_t)((d >> 16) & 0xFF)};
                fwrite(px, 1, 3, cap_fp); cap_px++;
                if (dut->m_axis_video_tlast) cap_lines++;
                if (cap_px == 1920ULL * 1080ULL) { printf("[CAPTURE] frame %d complete lines=%llu @ cyc=%llu\n", cap_done, (unsigned long long)cap_lines, (unsigned long long)cyc); fflush(stdout); cap_done++; cap_active = false; }
            }
            last_progress_cyc = cyc;
        }
        if (dut->m_axi_disp_arvalid && dut->m_axi_disp_arready) {
            disp_q.push_back({dut->m_axi_disp_araddr, dut->m_axi_disp_arlen, dut->m_axi_disp_arsize, 0});
        }
        if (dut->m_axi_disp_rvalid && dut->m_axi_disp_rready && !disp_q.empty()) {
            if (disp_q.front().beat >= disp_q.front().len) disp_q.pop_front();
            else disp_q.front().beat++;
        }

        dut->clk_core = 1; dut->clk_mem = 1; dut->eval();
        cyc++;

        // Each 1080p frame writes 8160 MBs * (256B Y + 64B Cb + 64B Cr) = 3,133,440 bytes
        if (frame_wbytes >= 8160ULL * 384ULL && !w_in_burst && aw_q.empty() && b_cnt == 0) {
            printf("[VERILATOR-PUB] Frame %d committed @ cyc=%llu slot=0x%llx wbytes=%llu\n",
                   completed_frames, (unsigned long long)cyc, (unsigned long long)cur_slot,
                   (unsigned long long)frame_wbytes);
            fflush(stdout);
            for (int y = 0; y < 1080; y++) fwrite(&mem[cur_slot + (size_t)y * 1920], 1, 1920, yuv_fp);
            for (int y = 0; y < 540; y++)  fwrite(&mem[cur_slot + 0x1FE000ULL + (size_t)y * 960], 1, 960, yuv_fp);
            for (int y = 0; y < 540; y++)  fwrite(&mem[cur_slot + 0x27D800ULL + (size_t)y * 960], 1, 960, yuv_fp);
            fflush(yuv_fp);
            completed_frames++;
            frame_wbytes = 0;
            slot_seen = false;
            last_progress_cyc = cyc;
        }

        if ((cyc - last_progress_cyc) > kStallTimeoutCycles) {
            printf("[VERILATOR-PUB] STALL WATCHDOG @ cyc=%llu (bs_idx=%zu/%zu, frames=%d, frame_wbytes=%llu)\n",
                   (unsigned long long)cyc, bs_idx, fsz, completed_frames, (unsigned long long)frame_wbytes);
            break;
        }
    }

    fclose(yuv_fp);
    if (cap_fp) { fclose(cap_fp); printf("[CAPTURE] captured %d/%d frames\n", cap_done, cap_want); }
    uint32_t gstat         = read_diag(0x00);
    uint32_t cavlc_fc      = read_diag(0x04);
    uint32_t cavlc_cnt     = read_diag(0x08);
    uint32_t iqit_fc       = read_diag(0x0C);
    uint32_t iqit_cnt      = read_diag(0x10);
    uint32_t deblock_fc    = read_diag(0x14);
    uint32_t deblock_cnt   = read_diag(0x18);
    uint32_t dpb_fc        = read_diag(0x1C);
    uint32_t dpb_cnt       = read_diag(0x20);
    uint32_t outfmt_fc     = read_diag(0x24);
    uint32_t outfmt_cnt    = read_diag(0x28);
    uint32_t underrun_cnt  = read_diag(0x2C);
    uint32_t frm_cnt       = read_diag(0x30);
    uint32_t mb_cyc        = read_diag(0x34);
    uint32_t magic         = read_diag(0x3C);

    printf("[VERILATOR-PUB] Done cyc=%llu frames=%d diag_frm_cnt=%u bs_idx=%zu/%zu\n",
           (unsigned long long)cyc, completed_frames, frm_cnt, bs_idx, fsz);
    printf("[VERILATOR-DIAG] magic=0x%08X global_status=0x%08X mb_cyc=%u underrun_rep=%u\n",
           magic, gstat, mb_cyc, underrun_cnt);
    printf("[VERILATOR-DIAG] faults: cavlc=%u(%u) iqit=%u(%u) deblock=%u(%u) dpb=%u(%u) outfmt=%u(%u)\n",
           cavlc_fc, cavlc_cnt, iqit_fc, iqit_cnt, deblock_fc, deblock_cnt, dpb_fc, dpb_cnt, outfmt_fc, outfmt_cnt);
    delete dut;
    bool ok = (completed_frames == target_frames) && (cavlc_cnt == 0) && (iqit_cnt == 0) &&
              (deblock_cnt == 0) && (dpb_cnt == 0);
    return ok ? 0 : 1;
}
