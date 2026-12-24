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

def median3_signed(a, b, c):
    vals = sorted([a, b, c])
    return vals[1]

def to_signed16(val):
    val = val & 0xFFFF
    if val >= 0x8000:
        return val - 0x10000
    return val

def to_unsigned16(val):
    return val & 0xFFFF

def simulate_mv_mb_golden(mb_info, left_q, top_q, tr_q):
    mb_x = mb_info['mb_x']
    mb_y = mb_info['mb_y']
    is_skip = mb_info['is_skip']
    is_intra = mb_info['is_intra']
    part_shape = mb_info['part_shape'] # 0=16x16/skip, 1=16x8, 2=8x16, 3=8x8

    a_avail = (mb_x > 0)
    b_avail = (mb_y > 0)
    tr_avail = (mb_y > 0) and (mb_x < 15) # 16 width in test
    tl_avail = (mb_y > 0) and (mb_x > 0)

    if is_intra:
        return {
            'mv0': (0, 0), 'mv1': (0, 0), 'mv2': (0, 0), 'mv3': (0, 0),
            'q1_mv': (0, 0), 'q2_mv': (0, 0), 'q3_mv': (0, 0),
            'q1_ref': 0xFFFFFFFF, 'q2_ref': 0xFFFFFFFF, 'q3_ref': 0xFFFFFFFF
        }

    # Partition 0 Neighbors
    p0_mv_a = left_q['q1_mv'] if a_avail else (0, 0)
    p0_ref_a = left_q['q1_ref'] if a_avail else 0xFFFFFFFF

    p0_mv_b = top_q['q2_mv'] if b_avail else (0, 0)
    p0_ref_b = top_q['q2_ref'] if b_avail else 0xFFFFFFFF

    # C neighbor:
    # For 8x16 and 8x8: C is top.Q3 (or topleft.Q3 if top unavailable)
    # For 16x16 and 16x8: C is topright.Q2 (or topleft.Q3)
    if part_shape in [2, 3]:
        if b_avail:
            p0_mv_c_pre = top_q['q3_mv']
            p0_ref_c_pre = top_q['q3_ref']
        elif tl_avail:
            p0_mv_c_pre = top_q['q3_tl_mv']
            p0_ref_c_pre = top_q['q3_tl_ref']
        else:
            p0_mv_c_pre = (0, 0)
            p0_ref_c_pre = 0xFFFFFFFF
    else:
        if tr_avail:
            p0_mv_c_pre = tr_q['q2_mv']
            p0_ref_c_pre = tr_q['q2_ref']
        elif tl_avail:
            p0_mv_c_pre = top_q['q3_tl_mv']
            p0_ref_c_pre = top_q['q3_tl_ref']
        else:
            p0_mv_c_pre = (0, 0)
            p0_ref_c_pre = 0xFFFFFFFF

    p0_b_exists = b_avail
    p0_c_exists = (b_avail or tl_avail) if (part_shape in [2, 3]) else (tr_avail or tl_avail)
    p0_a_exists = a_avail

    if not p0_b_exists and not p0_c_exists and p0_a_exists:
        p0_mv_b_eff = p0_mv_a
        p0_ref_b_eff = p0_ref_a
        p0_mv_c_eff = p0_mv_a
        p0_ref_c_eff = p0_ref_a
    else:
        p0_mv_b_eff = p0_mv_b
        p0_ref_b_eff = p0_ref_b
        p0_mv_c_eff = p0_mv_c_pre
        p0_ref_c_eff = p0_ref_c_pre

    p0_match_cnt = (1 if p0_ref_a == 0 else 0) + (1 if p0_ref_b_eff == 0 else 0) + (1 if p0_ref_c_eff == 0 else 0)
    if p0_ref_a == 0:
        p0_single = p0_mv_a
    elif p0_ref_b_eff == 0:
        p0_single = p0_mv_b_eff
    else:
        p0_single = p0_mv_c_eff

    p0_med_x = median3_signed(p0_mv_a[0], p0_mv_b_eff[0], p0_mv_c_eff[0])
    p0_med_y = median3_signed(p0_mv_a[1], p0_mv_b_eff[1], p0_mv_c_eff[1])

    if part_shape == 1 and p0_ref_b_eff == 0:
        p0_pred = p0_mv_b_eff
    elif part_shape == 2 and p0_ref_a == 0:
        p0_pred = p0_mv_a
    elif p0_match_cnt == 1:
        p0_pred = p0_single
    else:
        p0_pred = (p0_med_x, p0_med_y)

    p0_skip_zero = (not a_avail or not b_avail) or (p0_ref_a == 0 and p0_mv_a == (0,0)) or (p0_ref_b_eff == 0 and p0_mv_b_eff == (0,0))

    if is_skip:
        mv0 = (0, 0) if p0_skip_zero else p0_pred
    else:
        mv0 = (p0_pred[0] + mb_info['mvd0'][0], p0_pred[1] + mb_info['mvd0'][1])

    # Partition 1 Neighbors
    if part_shape == 1: # 16x8
        p1_mv_a = left_q['q3_mv'] if a_avail else (0, 0)
        p1_ref_a = left_q['q3_ref'] if a_avail else 0xFFFFFFFF
        p1_mv_b = mv0 # own mv0
        p1_ref_b = 0
        p1_mv_c = left_q['q1_mv'] if a_avail else (0, 0)
        p1_ref_c = left_q['q1_ref'] if a_avail else 0xFFFFFFFF
    else: # 8x16 or 8x8
        p1_mv_a = mv0 # own mv0
        p1_ref_a = 0
        p1_mv_b = top_q['q3_mv'] if b_avail else (0, 0)
        p1_ref_b = top_q['q3_ref'] if b_avail else 0xFFFFFFFF
        if tr_avail:
            p1_mv_c = tr_q['q2_mv']
            p1_ref_c = tr_q['q2_ref']
        elif b_avail:
            p1_mv_c = top_q['q2_mv']
            p1_ref_c = top_q['q2_ref']
        else:
            p1_mv_c = (0, 0)
            p1_ref_c = 0xFFFFFFFF

    p1_match_cnt = (1 if p1_ref_a == 0 else 0) + (1 if p1_ref_b == 0 else 0) + (1 if p1_ref_c == 0 else 0)
    if p1_ref_a == 0:
        p1_single = p1_mv_a
    elif p1_ref_b == 0:
        p1_single = p1_mv_b
    else:
        p1_single = p1_mv_c

    p1_med_x = median3_signed(p1_mv_a[0], p1_mv_b[0], p1_mv_c[0])
    p1_med_y = median3_signed(p1_mv_a[1], p1_mv_b[1], p1_mv_c[1])

    if part_shape == 1 and p1_ref_a == 0:
        p1_pred = p1_mv_a
    elif part_shape == 2 and p1_ref_c == 0:
        p1_pred = p1_mv_c
    elif p1_match_cnt == 1:
        p1_pred = p1_single
    else:
        p1_pred = (p1_med_x, p1_med_y)

    if part_shape != 0:
        mv1 = (p1_pred[0] + mb_info['mvd1'][0], p1_pred[1] + mb_info['mvd1'][1])
    else:
        mv1 = mv0

    # Partition 2 Neighbors (8x8 Q2)
    p2_mv_a = left_q['q3_mv'] if a_avail else (0, 0)
    p2_ref_a = left_q['q3_ref'] if a_avail else 0xFFFFFFFF
    p2_mv_b = mv0
    p2_ref_b = 0
    p2_mv_c = mv1
    p2_ref_c = 0

    p2_match_cnt = (1 if p2_ref_a == 0 else 0) + (1 if p2_ref_b == 0 else 0) + (1 if p2_ref_c == 0 else 0)
    p2_single = p2_mv_a if p2_ref_a == 0 else (p2_mv_b if p2_ref_b == 0 else p2_mv_c)
    p2_med_x = median3_signed(p2_mv_a[0], p2_mv_b[0], p2_mv_c[0])
    p2_med_y = median3_signed(p2_mv_a[1], p2_mv_b[1], p2_mv_c[1])

    p2_pred = p2_single if p2_match_cnt == 1 else (p2_med_x, p2_med_y)
    if part_shape == 3:
        mv2 = (p2_pred[0] + mb_info['mvd2'][0], p2_pred[1] + mb_info['mvd2'][1])
    elif part_shape == 1:
        mv2 = mv1
    else:
        mv2 = mv0

    # Partition 3 Neighbors (8x8 Q3)
    p3_mv_a = mv2
    p3_ref_a = 0
    p3_mv_b = mv1
    p3_ref_b = 0
    p3_mv_c = mv0
    p3_ref_c = 0
    p3_med_x = median3_signed(p3_mv_a[0], p3_mv_b[0], p3_mv_c[0])
    p3_med_y = median3_signed(p3_mv_a[1], p3_mv_b[1], p3_mv_c[1])
    p3_pred = (p3_med_x, p3_med_y)

    if part_shape == 3:
        mv3 = (p3_pred[0] + mb_info['mvd3'][0], p3_pred[1] + mb_info['mvd3'][1])
    elif part_shape == 1:
        mv3 = mv1
    elif part_shape == 2:
        mv3 = mv1
    else:
        mv3 = mv0

    # Quadrant commit MVs
    if part_shape == 3:
        q1_mv = mv1
        q2_mv = mv2
        q3_mv = mv3
    elif part_shape == 1:
        q1_mv = mv0
        q2_mv = mv1
        q3_mv = mv1
    elif part_shape == 2:
        q1_mv = mv1
        q2_mv = mv0
        q3_mv = mv1
    else:
        q1_mv = mv0
        q2_mv = mv0
        q3_mv = mv0

    return {
        'mv0': mv0, 'mv1': mv1, 'mv2': mv2, 'mv3': mv3,
        'q1_mv': q1_mv, 'q2_mv': q2_mv, 'q3_mv': q3_mv,
        'q1_ref': 0, 'q2_ref': 0, 'q3_ref': 0
    }

def pack_mv(mv):
    x = to_unsigned16(mv[0])
    y = to_unsigned16(mv[1])
    return (y << 16) | x
