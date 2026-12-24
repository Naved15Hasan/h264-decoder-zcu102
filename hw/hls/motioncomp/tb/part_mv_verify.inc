// Module 09: 16x8 / 8x16 MV derivation vs JM mv_final. Included just before main().
// Neighbor geometry (JM get_neighbors, non-MBAFF); Qn = quadrant sampled from that MB:
//   16x8 top   : A left.Q1  B top.Q2  C topright.Q2, else D topleft.Q3
//   16x8 bottom: A left.Q3  B own top partition  C never available -> D left.Q1
//   8x16 left  : A left.Q1  B top.Q2  C top.Q3, else D topleft.Q3
//   8x16 right : A own left partition  B top.Q3  C topright.Q2, else D top.Q2
static MvPredInput build_part_input(const std::map<MbKey, MbRecord>& records, long doi, long mb_addr,
                                    McPartShape shape, int part,
                                    const MotionVector& own_mvd, int own_ref,
                                    const MotionVector& p0_mv, int p0_ref)
{
    long col = mb_addr % FRAME_MB_WIDTH, row = mb_addr / FRAME_MB_WIDTH;
    long left_addr = (col > 0) ? mb_addr - 1 : -1;
    long top_addr  = (row > 0) ? mb_addr - FRAME_MB_WIDTH : -1;
    long tr_addr   = (row > 0 && col < FRAME_MB_WIDTH - 1) ? mb_addr - FRAME_MB_WIDTH + 1 : -1;
    long tl_addr   = (row > 0 && col > 0) ? mb_addr - FRAME_MB_WIDTH - 1 : -1;
    NeighborLookupResult a{}, b{}, c{};
    a.ref = b.ref = c.ref = -1;
    if (shape == MC_PART_16x8 && part == 0) {
        a = lookup_neighbor(records, doi, left_addr, Q_TOP_RIGHT);
        b = lookup_neighbor(records, doi, top_addr, Q_BOTTOM_LEFT);
        c = lookup_neighbor(records, doi, tr_addr, Q_BOTTOM_LEFT);
        if (!c.exists) c = lookup_neighbor(records, doi, tl_addr, Q_BOTTOM_RIGHT);
    } else if (shape == MC_PART_16x8) {
        a = lookup_neighbor(records, doi, left_addr, Q_BOTTOM_RIGHT);
        b = NeighborLookupResult{true, p0_mv, p0_ref};
        c = lookup_neighbor(records, doi, left_addr, Q_TOP_RIGHT);
    } else if (part == 0) {
        a = lookup_neighbor(records, doi, left_addr, Q_TOP_RIGHT);
        b = lookup_neighbor(records, doi, top_addr, Q_BOTTOM_LEFT);
        c = lookup_neighbor(records, doi, top_addr, Q_BOTTOM_RIGHT);
        if (!c.exists) c = lookup_neighbor(records, doi, tl_addr, Q_BOTTOM_RIGHT);
    } else {
        a = NeighborLookupResult{true, p0_mv, p0_ref};
        b = lookup_neighbor(records, doi, top_addr, Q_BOTTOM_RIGHT);
        c = lookup_neighbor(records, doi, tr_addr, Q_BOTTOM_LEFT);
        if (!c.exists) c = lookup_neighbor(records, doi, top_addr, Q_BOTTOM_LEFT);
    }
    if (!b.exists && !c.exists && a.exists) { b = a; c = a; }
    MvPredInput in{};
    in.mvd = own_mvd; in.ref_current = own_ref;
    in.mv_a = a.mv; in.ref_a = a.ref;
    in.mv_b = b.mv; in.ref_b = b.ref;
    in.mv_c = c.mv; in.ref_c = c.ref;
    return in;
}

// Partition 0's neighbor value for partition 1 is taken from JM's mv_final (golden), so each
// partition is tested in isolation.
static void verify_partitions_mv(const std::map<MbKey, MbRecord>& records)
{
    long tot[2][2] = {{0, 0}, {0, 0}}, bad[2][2] = {{0, 0}, {0, 0}};
    long dir_hit[2][2] = {{0, 0}, {0, 0}}, plain_wrong[2][2] = {{0, 0}, {0, 0}};
    long skipped = 0;
    int printed = 0;
    const char* shape_name[2] = {"16x8", "8x16"};
    for (const auto& kv : records) {
        const MbKey& key = kv.first;
        const auto& sl = kv.second.stage_lines;
        auto it_c = sl.find("post_cavlc"), it_m = sl.find("post_mv");
        if (it_c == sl.end() || it_m == sl.end()) continue;
        auto name = tinyjson::get_string(it_c->second, "mb_type_name");
        if (!name) continue;
        McPartShape shape = MC_PART_16x8;
        int si = 0;
        if (*name == "P_L0_L0_16x8")      { shape = MC_PART_16x8; si = 0; }
        else if (*name == "P_L0_L0_8x16") { shape = MC_PART_8x16; si = 1; }
        else continue;
        auto mvd = tinyjson::get_flat_nested_int_array(it_c->second, "mvd_l0");
        auto mvf = tinyjson::get_flat_nested_int_array(it_m->second, "mv_final");
        auto rf  = tinyjson::get_flat_nested_int_array(it_m->second, "ref_idx_final");
        if (!mvd || mvd->size() != 8 || !mvf || mvf->size() != 16 || !rf || rf->size() != 8) { skipped++; continue; }
        const int q[2] = { (int)Q_TOP_LEFT, (shape == MC_PART_16x8) ? (int)Q_BOTTOM_LEFT : (int)Q_TOP_RIGHT };
        MotionVector want0 = mv_at_quadrant_list0(*mvf, q[0]);
        int ref0 = ref_at_quadrant_list0(*rf, q[0]);
        MvPredInput in0 = build_part_input(records, key.decode_order_idx, key.mb_addr, shape, 0,
                                          mvd_at_quadrant(*mvd, q[0]), ref_at_quadrant_list0(*rf, q[0]),
                                          want0, ref0);
        MvPredInput in1 = build_part_input(records, key.decode_order_idx, key.mb_addr, shape, 1,
                                          mvd_at_quadrant(*mvd, q[1]), ref_at_quadrant_list0(*rf, q[1]),
                                          want0, ref0);
        MotionVector want[2] = { mv_at_quadrant_list0(*mvf, q[0]), mv_at_quadrant_list0(*mvf, q[1]) };

        McMbMeta meta{0u, (uint32_t)key.mb_addr};
        static const uint8_t dummy_luma[MC_LUMA_TILE][MC_LUMA_TILE] = {0};
        static const uint8_t dummy_cu[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        static const uint8_t dummy_cv[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
        uint32_t frame_num_out;
        uint16_t mb_addr_out;
        bool is_intra_out;
        MotionVector got[2] = {{0, 0}, {0, 0}};

        // TOP-LEVEL CALL PATH for 16x8 / 8x16 partitions
        motion_comp_mb16x16_top(meta, in0, in1, shape, false, true, true,
                                 dummy_luma, dummy_cu, dummy_cv,
                                 pred_y, pred_u, pred_v,
                                 frame_num_out, mb_addr_out, is_intra_out, got[0], got[1]);

        for (int p = 0; p < 2; p++) {
            const MvPredInput& in = (p == 0) ? in0 : in1;
            MotionVector plain = ReconstructMv(in);
            bool dir = (shape == MC_PART_16x8) ? (p == 0 ? in.ref_b == in.ref_current : in.ref_a == in.ref_current)
                                               : (p == 0 ? in.ref_a == in.ref_current : in.ref_c == in.ref_current);
            tot[si][p]++;
            if (dir) dir_hit[si][p]++;
            if (plain.mvx != want[p].mvx || plain.mvy != want[p].mvy) plain_wrong[si][p]++;
            if (got[p].mvx != want[p].mvx || got[p].mvy != want[p].mvy) {
                bad[si][p]++;
                if (printed < 20) {
                    std::cerr << "[PART MISMATCH] doi=" << key.decode_order_idx << " mb=" << key.mb_addr
                              << " " << shape_name[si] << " part=" << p
                              << " got=(" << got[p].mvx << "," << got[p].mvy << ") want=(" << want[p].mvx << "," << want[p].mvy << ")"
                              << " mvd=(" << in.mvd.mvx << "," << in.mvd.mvy << ") cur_ref=" << in.ref_current
                              << " A=(" << in.mv_a.mvx << "," << in.mv_a.mvy << ")/ref" << in.ref_a
                              << " B=(" << in.mv_b.mvx << "," << in.mv_b.mvy << ")/ref" << in.ref_b
                              << " C=(" << in.mv_c.mvx << "," << in.mv_c.mvy << ")/ref" << in.ref_c << "\n";
                    printed++;
                }
            }
        }
    }
    std::cerr << "\n========================================================\n";
    std::cerr << "PARTITION MV (ReconstructMvPart vs JM mv_final, 16x8 / 8x16)\n";
    std::cerr << "========================================================\n";
    for (int s = 0; s < 2; s++)
        for (int p = 0; p < 2; p++)
            std::cerr << shape_name[s] << " part " << p << ": tests=" << tot[s][p]
                      << " mismatches=" << bad[s][p]
                      << " directional-rule-applies=" << dir_hit[s][p]
                      << " plain-rule-would-be-wrong=" << plain_wrong[s][p] << "\n";
    std::cerr << "skipped (bad trace shape): " << skipped << "\n";
    std::cerr << "========================================================\n\n";
}
