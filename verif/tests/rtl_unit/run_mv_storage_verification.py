#!/usr/bin/env python3
"""
Adversarial Verification Suite for mv_neighbor_storage.v
Tests:
1. Exact ITU-T H.264 Section 8.4.1.3 motion vector prediction semantics.
2. Partition 1 median decoupling (p1_mv_b_16x8 = mv0_c_r, p1_mv_a_8x16 = mv0_c_r).
3. Pipeline register settling latency (mv0_c_r, mv1_c_r).
4. Steady-state timing (>= 700 cycles per MB) and stress timing.
"""

import sys
import os
import random
import subprocess
from verif_mv_storage import simulate_mv_mb_golden, pack_mv, to_signed16, to_unsigned16

def generate_mv_test_stream():
    random.seed(1337) # Pinned adversarial seed
    num_mbs = 100
    pic_width_mbs = 16

    top_line = [{'q2_mv': (0,0), 'q2_ref': 0xFFFFFFFF, 'q3_mv': (0,0), 'q3_ref': 0xFFFFFFFF} for _ in range(pic_width_mbs)]
    left_mb = {'q1_mv': (0,0), 'q1_ref': 0xFFFFFFFF, 'q3_mv': (0,0), 'q3_ref': 0xFFFFFFFF}

    # Q3 of the row above at mb_x-1, saved before that column was overwritten by the current row.
    saved_tl = {'mv': (0,0), 'ref': 0xFFFFFFFF}

    stream_data = []

    for mb_addr in range(num_mbs):
        mb_x = mb_addr % pic_width_mbs
        mb_y = mb_addr // pic_width_mbs

        if mb_addr in [5, 25]:
            is_intra = True
            is_skip = False
            part_shape = 0
            mb_type = 0
        elif mb_addr in [3, 19]:
            is_intra = False
            is_skip = True
            part_shape = 0
            mb_type = 0
        else:
            is_intra = False
            is_skip = False
            shape_choice = mb_addr % 4
            if shape_choice == 0:
                part_shape = 1 # 16x8
                mb_type = 1
            elif shape_choice == 1:
                part_shape = 2 # 8x16
                mb_type = 2
            elif shape_choice == 2:
                part_shape = 3 # 8x8
                mb_type = 3
            else:
                part_shape = 0 # 16x16
                mb_type = 0

        mvd0 = (random.randint(-50, 50), random.randint(-50, 50))
        mvd1 = (random.randint(-50, 50), random.randint(-50, 50))
        mvd2 = (random.randint(-50, 50), random.randint(-50, 50))
        mvd3 = (random.randint(-50, 50), random.randint(-50, 50))

        mb_info = {
            'mb_addr': mb_addr,
            'mb_x': mb_x,
            'mb_y': mb_y,
            'is_skip': is_skip,
            'is_intra': is_intra,
            'part_shape': part_shape,
            'mb_type': mb_type,
            'mvd0': mvd0,
            'mvd1': mvd1,
            'mvd2': mvd2,
            'mvd3': mvd3
        }

        left_q = left_mb if (mb_x > 0) else {'q1_mv': (0,0), 'q1_ref': 0xFFFFFFFF, 'q3_mv': (0,0), 'q3_ref': 0xFFFFFFFF}
        top_q = top_line[mb_x] if (mb_y > 0) else {'q2_mv': (0,0), 'q2_ref': 0xFFFFFFFF, 'q3_mv': (0,0), 'q3_ref': 0xFFFFFFFF}
        if (mb_y > 0 and mb_x > 0):
            top_q['q3_tl_mv'] = saved_tl['mv']
            top_q['q3_tl_ref'] = saved_tl['ref']
        else:
            top_q['q3_tl_mv'] = (0, 0)
            top_q['q3_tl_ref'] = 0xFFFFFFFF

        tr_q = top_line[mb_x + 1] if (mb_y > 0 and mb_x < pic_width_mbs - 1) else {'q2_mv': (0,0), 'q2_ref': 0xFFFFFFFF}

        golden_res = simulate_mv_mb_golden(mb_info, left_q, top_q, tr_q)
        saved_tl = {'mv': top_line[mb_x]['q3_mv'], 'ref': top_line[mb_x]['q3_ref']}

        if is_intra:
            left_mb = {'q1_mv': (0,0), 'q1_ref': 0xFFFFFFFF, 'q3_mv': (0,0), 'q3_ref': 0xFFFFFFFF}
            top_line[mb_x] = {'q2_mv': (0,0), 'q2_ref': 0xFFFFFFFF, 'q3_mv': (0,0), 'q3_ref': 0xFFFFFFFF}
        else:
            left_mb = {
                'q1_mv': golden_res['q1_mv'], 'q1_ref': golden_res['q1_ref'],
                'q3_mv': golden_res['q3_mv'], 'q3_ref': golden_res['q3_ref']
            }
            top_line[mb_x] = {
                'q2_mv': golden_res['q2_mv'], 'q2_ref': golden_res['q2_ref'],
                'q3_mv': golden_res['q3_mv'], 'q3_ref': golden_res['q3_ref']
            }

        mvd0_packed = pack_mv(mvd0)
        mvd1_packed = pack_mv(mvd1)
        mvd2_packed = pack_mv(mvd2)
        mvd3_packed = pack_mv(mvd3)

        field_127_96 = mvd1_packed if (part_shape != 1) else 0
        field_159_128 = mvd1_packed if (part_shape == 1) else (mvd2_packed if part_shape == 3 else 0)
        field_191_160 = mvd3_packed if (part_shape == 3) else 0

        tdata = (mb_addr & 0xFFFF)
        tdata |= ((mb_x & 0xFF) << 16)
        tdata |= ((mb_y & 0xFF) << 24)
        tdata |= ((mb_type & 0xFF) << 32)
        if is_intra:
            tdata |= (1 << 40)
        if is_skip:
            tdata |= (1 << 41)
        tdata |= (mvd0_packed << 64)
        tdata |= (field_127_96 << 96)
        tdata |= (field_159_128 << 128)
        tdata |= (field_191_160 << 160)

        stream_data.append({
            'mb_info': mb_info,
            'tdata': tdata,
            'golden_res': golden_res
        })

    return stream_data, pic_width_mbs

def generate_tb(workdir, stream_data, pic_width_mbs, mb_interval_cycles):
    tb_code = f"""`timescale 1ns / 1ps

module tb_mv_neighbor_storage;
    reg clk;
    reg rst_n;
    reg [255:0] meta_in_tdata;
    reg         meta_in_tvalid;
    wire        meta_in_tready;
    reg [7:0]   pic_width_mbs;

    wire [255:0] mv_pred_in;
    wire [255:0] mv_pred_in_p1;
    wire [255:0] mv_pred_in_p2;
    wire [255:0] mv_pred_in_p3;

    wire [7:0]  out_part_shape;
    wire [15:0] out_nz_luma;
    wire [7:0]  out_nz_chroma;
    wire        out_is_intra;
    wire        out_is_skip;
    wire        out_is_i16;
    wire [7:0]  out_mb_type;
    wire [5:0]  out_qp;
    wire        fifo_meta_valid;

    wire [31:0] out_mv0;
    wire [31:0] out_mv1;
    wire [31:0] out_mv2;
    wire [31:0] out_mv3;

    reg fe_mb_advance;

    // Instantiate DUT
    mv_neighbor_storage u_dut (
        .clk(clk),
        .rst_n(rst_n),
        .meta_in_tdata(meta_in_tdata),
        .meta_in_tvalid(meta_in_tvalid),
        .meta_in_tready(meta_in_tready),
        .pic_width_mbs(pic_width_mbs),
        .mv_pred_in(mv_pred_in),
        .mv_pred_in_p1(mv_pred_in_p1),
        .mv_pred_in_p2(mv_pred_in_p2),
        .mv_pred_in_p3(mv_pred_in_p3),
        .out_part_shape(out_part_shape),
        .out_nz_luma(out_nz_luma),
        .out_nz_chroma(out_nz_chroma),
        .out_is_intra(out_is_intra),
        .out_is_skip(out_is_skip),
        .out_is_i16(out_is_i16),
        .out_mb_type(out_mb_type),
        .out_qp(out_qp),
        .fifo_meta_valid(fifo_meta_valid),
        .out_mv0(out_mv0),
        .out_mv1(out_mv1),
        .out_mv2(out_mv2),
        .out_mv3(out_mv3),
        .fe_mb_advance(fe_mb_advance)
    );

    always #2.777 clk = ~clk;

    integer errors;
    integer mb_count;

    reg [31:0] exp_mv0 [0:{len(stream_data)-1}];
    reg [31:0] exp_mv1 [0:{len(stream_data)-1}];
    reg [31:0] exp_mv2 [0:{len(stream_data)-1}];
    reg [31:0] exp_mv3 [0:{len(stream_data)-1}];
    reg [7:0]  exp_shape [0:{len(stream_data)-1}];

    initial begin
        clk = 0;
        rst_n = 0;
        meta_in_tdata = 0;
        meta_in_tvalid = 0;
        pic_width_mbs = 8'd{pic_width_mbs};
        fe_mb_advance = 0;
        errors = 0;
        mb_count = 0;

"""
    for i, s in enumerate(stream_data):
        gres = s['golden_res']
        tb_code += f"        exp_mv0[{i}] = 32'h{pack_mv(gres['mv0']):08x};\n"
        tb_code += f"        exp_mv1[{i}] = 32'h{pack_mv(gres['mv1']):08x};\n"
        tb_code += f"        exp_mv2[{i}] = 32'h{pack_mv(gres['mv2']):08x};\n"
        tb_code += f"        exp_mv3[{i}] = 32'h{pack_mv(gres['mv3']):08x};\n"
        tb_code += f"        exp_shape[{i}] = 8'd{s['mb_info']['part_shape']};\n"

    tb_code += f"""
        #10;
        rst_n = 0;
        #20;
        @(posedge clk);
        rst_n = 1;
        @(posedge clk);

        $display("=== STARTING MV NEIGHBOR STORAGE TEST (Interval = {mb_interval_cycles} cycles) ===");

"""

    for i, s in enumerate(stream_data):
        info = s['mb_info']
        tb_code += f"""
        // MB {i} (addr={info['mb_addr']} x={info['mb_x']} y={info['mb_y']} shape={info['part_shape']})
        meta_in_tdata = 256'h{s['tdata']:064x};
        meta_in_tvalid = 1;
        @(posedge clk);
        while (!meta_in_tready) @(posedge clk);
        meta_in_tvalid = 0;

        // Wait until fifo_meta_valid is asserted
        while (!fifo_meta_valid) @(posedge clk);

        // Wait pipeline settling latency (at least 6 clock cycles)
        repeat (6) @(posedge clk);
        #0.1;

        // Verify outputs match golden model
        if (out_part_shape !== exp_shape[{i}]) begin
            $display("ERROR: MB {i} part_shape mismatch! Got %d, exp %d", out_part_shape, exp_shape[{i}]);
            errors = errors + 1;
        end

        if (out_mv0 !== exp_mv0[{i}]) begin
            $display("ERROR: MB {i} out_mv0 MISMATCH! Got %h (x=%d y=%d), exp %h", out_mv0, $signed(out_mv0[15:0]), $signed(out_mv0[31:16]), exp_mv0[{i}]);
            errors = errors + 1;
        end

        if (out_mv1 !== exp_mv1[{i}]) begin
            $display("ERROR: MB {i} (shape={info['part_shape']}) out_mv1 MISMATCH! Got %h (x=%d y=%d), exp %h", out_mv1, $signed(out_mv1[15:0]), $signed(out_mv1[31:16]), exp_mv1[{i}]);
            errors = errors + 1;
        end

        if (out_mv2 !== exp_mv2[{i}]) begin
            $display("ERROR: MB {i} out_mv2 MISMATCH! Got %h, exp %h", out_mv2, exp_mv2[{i}]);
            errors = errors + 1;
        end

        if (out_mv3 !== exp_mv3[{i}]) begin
            $display("ERROR: MB {i} out_mv3 MISMATCH! Got %h, exp %h", out_mv3, exp_mv3[{i}]);
            errors = errors + 1;
        end

        mb_count = mb_count + 1;

        // Wait remaining macroblock processing cycles before fe_mb_advance commit
        repeat ({max(0, mb_interval_cycles - 7)}) @(posedge clk);

        // Commit macroblock cleanly on negedge
        @(negedge clk);
        fe_mb_advance = 1;
        @(negedge clk);
        fe_mb_advance = 0;
"""

    tb_code += """
        @(posedge clk);
        $display("==================================================");
        $display("Test Complete: %0d MBs checked. Errors = %0d", mb_count, errors);
        $display("==================================================");
        if (errors == 0) begin
            $display("RESULT: ALL MBs PASSED BIT-EXACT!");
        end else begin
            $display("RESULT: FAILED WITH %0d ERRORS!", errors);
        end
        $finish;
    end
endmodule
"""
    tb_path = os.path.join(workdir, f"tb_mv_storage_int{mb_interval_cycles}.v")
    with open(tb_path, "w") as f:
        f.write(tb_code)
    return tb_path

def run_mv_sim(workdir, tb_path, impl_dir):
    dut_v = os.path.join(impl_dir, "hw/rtl/mv_neighbor_storage.v")
    fifo_v = os.path.join(impl_dir, "hw/rtl/h264_mb_decoupling_fifo.v")
    out_bin = os.path.join(workdir, "sim_mv.vvp")

    cmd = ["iverilog", "-g2012", "-o", out_bin, tb_path, dut_v, fifo_v]
    res = subprocess.run(cmd, cwd=workdir, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if res.returncode != 0:
        print(f"Compilation FAILED:\n{res.stderr}")
        return False, -1, res.stderr

    sim_res = subprocess.run(["vvp", out_bin], cwd=workdir, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    passed = ("RESULT: ALL MBs PASSED BIT-EXACT!" in sim_res.stdout)
    errs = 0
    for line in sim_res.stdout.splitlines():
        if "Errors = " in line:
            errs = int(line.split("Errors = ")[1].strip())
    return passed, errs, sim_res.stdout

def main():
    workdir = os.path.dirname(os.path.abspath(__file__))
    impl_dir = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../.."))

    print("Generating MV test stream and golden predictions...")
    stream_data, pic_width_mbs = generate_mv_test_stream()

    intervals = [700, 100, 50, 20, 10, 6]
    results = {}

    for intv in intervals:
        print(f"\nRunning simulation for interval = {intv} cycles/MB...")
        tb_path = generate_tb(workdir, stream_data, pic_width_mbs, intv)
        passed, errs, log = run_mv_sim(workdir, tb_path, impl_dir)
        results[intv] = (passed, errs, log)
        status_str = "PASS" if passed else "FAIL"
        print(f"Interval {intv:>3} cycles/MB: {status_str} (Errors: {errs})")
        for line in log.splitlines():
            if "Test Complete" in line or "RESULT:" in line:
                print(f"  {line}")

    print("\nSummary of MV Neighbor Storage Verification:")
    for intv, (passed, errs, _) in results.items():
        print(f"  Interval {intv:>3} cycles: {'PASS (0 errors)' if passed else f'FAIL ({errs} errors)'}")
    if not all(passed for passed, _, _ in results.values()):
        sys.exit(1)

if __name__ == '__main__':
    main()
