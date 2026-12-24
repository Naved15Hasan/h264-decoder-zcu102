// ============================================================================
// VLC Tables for Module 06 CAVLC Entropy Decoder
// Sourced Mechanically from Fraunhofer JM 19.1 vlc.c (git commit 7e6fe3e)
// Cross-verified with FFmpeg h264_cavlc.c (0 differences)
// Per CAVLC-SPEC-FINAL §10: DO NOT HAND-EDIT THIS FILE
// ============================================================================

#pragma once
#include <stdint.h>

struct CoeffTokenEntry {
    uint8_t len;
    uint16_t cod;
    uint8_t total_coeff;
    uint8_t trailing_ones;
};

static const CoeffTokenEntry coeff_token_nC0[62] = {
    { 1, 1, 0, 0 },
    { 2, 1, 1, 1 },
    { 3, 1, 2, 2 },
    { 5, 3, 3, 3 },
    { 6, 3, 4, 3 },
    { 6, 4, 2, 1 },
    { 6, 5, 1, 0 },
    { 7, 4, 5, 3 },
    { 7, 5, 3, 2 },
    { 8, 4, 6, 3 },
    { 8, 5, 4, 2 },
    { 8, 6, 3, 1 },
    { 8, 7, 2, 0 },
    { 9, 4, 7, 3 },
    { 9, 5, 5, 2 },
    { 9, 6, 4, 1 },
    { 9, 7, 3, 0 },
    { 10, 4, 8, 3 },
    { 10, 5, 6, 2 },
    { 10, 6, 5, 1 },
    { 10, 7, 4, 0 },
    { 11, 4, 9, 3 },
    { 11, 5, 7, 2 },
    { 11, 6, 6, 1 },
    { 11, 7, 5, 0 },
    { 13, 8, 8, 0 },
    { 13, 9, 9, 2 },
    { 13, 10, 8, 1 },
    { 13, 11, 7, 0 },
    { 13, 12, 10, 3 },
    { 13, 13, 8, 2 },
    { 13, 14, 7, 1 },
    { 13, 15, 6, 0 },
    { 14, 8, 12, 3 },
    { 14, 9, 11, 2 },
    { 14, 10, 10, 1 },
    { 14, 11, 10, 0 },
    { 14, 12, 11, 3 },
    { 14, 13, 10, 2 },
    { 14, 14, 9, 1 },
    { 14, 15, 9, 0 },
    { 15, 1, 13, 1 },
    { 15, 8, 14, 3 },
    { 15, 9, 13, 2 },
    { 15, 10, 12, 1 },
    { 15, 11, 12, 0 },
    { 15, 12, 13, 3 },
    { 15, 13, 12, 2 },
    { 15, 14, 11, 1 },
    { 15, 15, 11, 0 },
    { 16, 4, 16, 0 },
    { 16, 5, 16, 2 },
    { 16, 6, 16, 1 },
    { 16, 7, 15, 0 },
    { 16, 8, 16, 3 },
    { 16, 9, 15, 2 },
    { 16, 10, 15, 1 },
    { 16, 11, 14, 0 },
    { 16, 12, 15, 3 },
    { 16, 13, 14, 2 },
    { 16, 14, 14, 1 },
    { 16, 15, 13, 0 },
};

static const CoeffTokenEntry coeff_token_nC2[62] = {
    { 2, 2, 1, 1 },
    { 2, 3, 0, 0 },
    { 3, 3, 2, 2 },
    { 4, 4, 4, 3 },
    { 4, 5, 3, 3 },
    { 5, 6, 5, 3 },
    { 5, 7, 2, 1 },
    { 6, 4, 7, 3 },
    { 6, 5, 4, 2 },
    { 6, 6, 4, 1 },
    { 6, 7, 2, 0 },
    { 6, 8, 6, 3 },
    { 6, 9, 3, 2 },
    { 6, 10, 3, 1 },
    { 6, 11, 1, 0 },
    { 7, 4, 8, 3 },
    { 7, 5, 5, 2 },
    { 7, 6, 5, 1 },
    { 7, 7, 3, 0 },
    { 8, 4, 5, 0 },
    { 8, 5, 6, 2 },
    { 8, 6, 6, 1 },
    { 8, 7, 4, 0 },
    { 9, 4, 9, 3 },
    { 9, 5, 7, 2 },
    { 9, 6, 7, 1 },
    { 9, 7, 6, 0 },
    { 11, 8, 11, 3 },
    { 11, 9, 9, 2 },
    { 11, 10, 9, 1 },
    { 11, 11, 8, 0 },
    { 11, 12, 10, 3 },
    { 11, 13, 8, 2 },
    { 11, 14, 8, 1 },
    { 11, 15, 7, 0 },
    { 12, 8, 11, 0 },
    { 12, 9, 11, 2 },
    { 12, 10, 11, 1 },
    { 12, 11, 10, 0 },
    { 12, 12, 12, 3 },
    { 12, 13, 10, 2 },
    { 12, 14, 10, 1 },
    { 12, 15, 9, 0 },
    { 13, 1, 15, 3 },
    { 13, 6, 14, 2 },
    { 13, 7, 14, 0 },
    { 13, 8, 14, 3 },
    { 13, 9, 13, 2 },
    { 13, 10, 13, 1 },
    { 13, 11, 13, 0 },
    { 13, 12, 13, 3 },
    { 13, 13, 12, 2 },
    { 13, 14, 12, 1 },
    { 13, 15, 12, 0 },
    { 14, 4, 16, 3 },
    { 14, 5, 16, 2 },
    { 14, 6, 16, 1 },
    { 14, 7, 16, 0 },
    { 14, 8, 15, 1 },
    { 14, 9, 15, 0 },
    { 14, 10, 15, 2 },
    { 14, 11, 14, 1 },
};

static const CoeffTokenEntry coeff_token_nC4[62] = {
    { 4, 8, 7, 3 },
    { 4, 9, 6, 3 },
    { 4, 10, 5, 3 },
    { 4, 11, 4, 3 },
    { 4, 12, 3, 3 },
    { 4, 13, 2, 2 },
    { 4, 14, 1, 1 },
    { 4, 15, 0, 0 },
    { 5, 8, 5, 1 },
    { 5, 9, 5, 2 },
    { 5, 10, 4, 1 },
    { 5, 11, 4, 2 },
    { 5, 12, 3, 1 },
    { 5, 13, 8, 3 },
    { 5, 14, 3, 2 },
    { 5, 15, 2, 1 },
    { 6, 8, 3, 0 },
    { 6, 9, 7, 2 },
    { 6, 10, 7, 1 },
    { 6, 11, 2, 0 },
    { 6, 12, 9, 3 },
    { 6, 13, 6, 2 },
    { 6, 14, 6, 1 },
    { 6, 15, 1, 0 },
    { 7, 8, 7, 0 },
    { 7, 9, 6, 0 },
    { 7, 10, 9, 2 },
    { 7, 11, 5, 0 },
    { 7, 12, 10, 3 },
    { 7, 13, 8, 2 },
    { 7, 14, 8, 1 },
    { 7, 15, 4, 0 },
    { 8, 8, 12, 3 },
    { 8, 9, 11, 2 },
    { 8, 10, 10, 1 },
    { 8, 11, 9, 0 },
    { 8, 12, 11, 3 },
    { 8, 13, 10, 2 },
    { 8, 14, 9, 1 },
    { 8, 15, 8, 0 },
    { 9, 7, 13, 1 },
    { 9, 8, 12, 0 },
    { 9, 9, 13, 2 },
    { 9, 10, 12, 1 },
    { 9, 11, 11, 0 },
    { 9, 12, 13, 3 },
    { 9, 13, 12, 2 },
    { 9, 14, 11, 1 },
    { 9, 15, 10, 0 },
    { 10, 1, 16, 0 },
    { 10, 2, 16, 3 },
    { 10, 3, 16, 2 },
    { 10, 4, 16, 1 },
    { 10, 5, 15, 0 },
    { 10, 6, 15, 3 },
    { 10, 7, 15, 2 },
    { 10, 8, 15, 1 },
    { 10, 9, 14, 0 },
    { 10, 10, 14, 3 },
    { 10, 11, 14, 2 },
    { 10, 12, 14, 1 },
    { 10, 13, 13, 0 },
};

static const CoeffTokenEntry coeff_token_chromaDC_yuv420[14] = {
    { 1, 1, 1, 1 },
    { 2, 1, 0, 0 },
    { 3, 1, 2, 2 },
    { 6, 2, 4, 0 },
    { 6, 3, 3, 0 },
    { 6, 4, 2, 0 },
    { 6, 5, 3, 3 },
    { 6, 6, 2, 1 },
    { 6, 7, 1, 0 },
    { 7, 0, 4, 3 },
    { 7, 2, 3, 2 },
    { 7, 3, 3, 1 },
    { 8, 2, 4, 2 },
    { 8, 3, 4, 1 },
};

struct TotalZerosEntry {
    uint8_t len;
    uint16_t cod;
    uint8_t zeros;
};

// Total zeros 16-coeff rows indexed by (total_coeff - 1) [0..14]
static const TotalZerosEntry total_zeros_16coeff_tc1[16] = {
    { 1, 1, 0 },
    { 3, 2, 2 },
    { 3, 3, 1 },
    { 4, 2, 4 },
    { 4, 3, 3 },
    { 5, 2, 6 },
    { 5, 3, 5 },
    { 6, 2, 8 },
    { 6, 3, 7 },
    { 7, 2, 10 },
    { 7, 3, 9 },
    { 8, 2, 12 },
    { 8, 3, 11 },
    { 9, 1, 15 },
    { 9, 2, 14 },
    { 9, 3, 13 },
};

static const TotalZerosEntry total_zeros_16coeff_tc2[15] = {
    { 3, 3, 4 },
    { 3, 4, 3 },
    { 3, 5, 2 },
    { 3, 6, 1 },
    { 3, 7, 0 },
    { 4, 2, 8 },
    { 4, 3, 7 },
    { 4, 4, 6 },
    { 4, 5, 5 },
    { 5, 2, 10 },
    { 5, 3, 9 },
    { 6, 0, 14 },
    { 6, 1, 13 },
    { 6, 2, 12 },
    { 6, 3, 11 },
};

static const TotalZerosEntry total_zeros_16coeff_tc3[14] = {
    { 3, 3, 7 },
    { 3, 4, 6 },
    { 3, 5, 3 },
    { 3, 6, 2 },
    { 3, 7, 1 },
    { 4, 2, 8 },
    { 4, 3, 5 },
    { 4, 4, 4 },
    { 4, 5, 0 },
    { 5, 1, 12 },
    { 5, 2, 10 },
    { 5, 3, 9 },
    { 6, 0, 13 },
    { 6, 1, 11 },
};

static const TotalZerosEntry total_zeros_16coeff_tc4[13] = {
    { 3, 3, 8 },
    { 3, 4, 6 },
    { 3, 5, 5 },
    { 3, 6, 4 },
    { 3, 7, 1 },
    { 4, 2, 9 },
    { 4, 3, 7 },
    { 4, 4, 3 },
    { 4, 5, 2 },
    { 5, 0, 12 },
    { 5, 1, 11 },
    { 5, 2, 10 },
    { 5, 3, 0 },
};

static const TotalZerosEntry total_zeros_16coeff_tc5[12] = {
    { 3, 3, 7 },
    { 3, 4, 6 },
    { 3, 5, 5 },
    { 3, 6, 4 },
    { 3, 7, 3 },
    { 4, 1, 10 },
    { 4, 2, 8 },
    { 4, 3, 2 },
    { 4, 4, 1 },
    { 4, 5, 0 },
    { 5, 0, 11 },
    { 5, 1, 9 },
};

static const TotalZerosEntry total_zeros_16coeff_tc6[11] = {
    { 3, 1, 9 },
    { 3, 2, 7 },
    { 3, 3, 6 },
    { 3, 4, 5 },
    { 3, 5, 4 },
    { 3, 6, 3 },
    { 3, 7, 2 },
    { 4, 1, 8 },
    { 5, 1, 1 },
    { 6, 0, 10 },
    { 6, 1, 0 },
};

static const TotalZerosEntry total_zeros_16coeff_tc7[10] = {
    { 2, 3, 5 },
    { 3, 1, 8 },
    { 3, 2, 6 },
    { 3, 3, 4 },
    { 3, 4, 3 },
    { 3, 5, 2 },
    { 4, 1, 7 },
    { 5, 1, 1 },
    { 6, 0, 9 },
    { 6, 1, 0 },
};

static const TotalZerosEntry total_zeros_16coeff_tc8[9] = {
    { 2, 2, 5 },
    { 2, 3, 4 },
    { 3, 1, 7 },
    { 3, 2, 6 },
    { 3, 3, 3 },
    { 4, 1, 1 },
    { 5, 1, 2 },
    { 6, 0, 8 },
    { 6, 1, 0 },
};

static const TotalZerosEntry total_zeros_16coeff_tc9[8] = {
    { 2, 1, 6 },
    { 2, 2, 4 },
    { 2, 3, 3 },
    { 3, 1, 5 },
    { 4, 1, 2 },
    { 5, 1, 7 },
    { 6, 0, 1 },
    { 6, 1, 0 },
};

static const TotalZerosEntry total_zeros_16coeff_tc10[7] = {
    { 2, 1, 5 },
    { 2, 2, 4 },
    { 2, 3, 3 },
    { 3, 1, 2 },
    { 4, 1, 6 },
    { 5, 0, 1 },
    { 5, 1, 0 },
};

static const TotalZerosEntry total_zeros_16coeff_tc11[6] = {
    { 1, 1, 4 },
    { 3, 1, 2 },
    { 3, 2, 3 },
    { 3, 3, 5 },
    { 4, 0, 0 },
    { 4, 1, 1 },
};

static const TotalZerosEntry total_zeros_16coeff_tc12[5] = {
    { 1, 1, 3 },
    { 2, 1, 2 },
    { 3, 1, 4 },
    { 4, 0, 0 },
    { 4, 1, 1 },
};

static const TotalZerosEntry total_zeros_16coeff_tc13[4] = {
    { 1, 1, 2 },
    { 2, 1, 3 },
    { 3, 0, 0 },
    { 3, 1, 1 },
};

static const TotalZerosEntry total_zeros_16coeff_tc14[3] = {
    { 1, 1, 2 },
    { 2, 0, 0 },
    { 2, 1, 1 },
};

static const TotalZerosEntry total_zeros_16coeff_tc15[2] = {
    { 1, 0, 0 },
    { 1, 1, 1 },
};

struct TotalZerosTablePtr {
    const TotalZerosEntry *table;
    uint8_t count;
};

static const TotalZerosTablePtr total_zeros_16coeff_lut[15] = {
    { total_zeros_16coeff_tc1, 16 },
    { total_zeros_16coeff_tc2, 15 },
    { total_zeros_16coeff_tc3, 14 },
    { total_zeros_16coeff_tc4, 13 },
    { total_zeros_16coeff_tc5, 12 },
    { total_zeros_16coeff_tc6, 11 },
    { total_zeros_16coeff_tc7, 10 },
    { total_zeros_16coeff_tc8, 9 },
    { total_zeros_16coeff_tc9, 8 },
    { total_zeros_16coeff_tc10, 7 },
    { total_zeros_16coeff_tc11, 6 },
    { total_zeros_16coeff_tc12, 5 },
    { total_zeros_16coeff_tc13, 4 },
    { total_zeros_16coeff_tc14, 3 },
    { total_zeros_16coeff_tc15, 2 },
};

static const TotalZerosEntry total_zeros_chromaDC_tc1[4] = {
    { 1, 1, 0 },
    { 2, 1, 1 },
    { 3, 0, 3 },
    { 3, 1, 2 },
};

static const TotalZerosEntry total_zeros_chromaDC_tc2[3] = {
    { 1, 1, 0 },
    { 2, 0, 2 },
    { 2, 1, 1 },
};

static const TotalZerosEntry total_zeros_chromaDC_tc3[2] = {
    { 1, 0, 1 },
    { 1, 1, 0 },
};

static const TotalZerosTablePtr total_zeros_chromaDC_lut[3] = {
    { total_zeros_chromaDC_tc1, 4 },
    { total_zeros_chromaDC_tc2, 3 },
    { total_zeros_chromaDC_tc3, 2 },
};

struct RunBeforeEntry {
    uint8_t len;
    uint16_t cod;
    uint8_t run;
};

static const RunBeforeEntry run_before_zl1[2] = {
    { 1, 0, 1 },
    { 1, 1, 0 },
};

static const RunBeforeEntry run_before_zl2[3] = {
    { 1, 1, 0 },
    { 2, 0, 2 },
    { 2, 1, 1 },
};

static const RunBeforeEntry run_before_zl3[4] = {
    { 2, 0, 3 },
    { 2, 1, 2 },
    { 2, 2, 1 },
    { 2, 3, 0 },
};

static const RunBeforeEntry run_before_zl4[5] = {
    { 2, 1, 2 },
    { 2, 2, 1 },
    { 2, 3, 0 },
    { 3, 0, 4 },
    { 3, 1, 3 },
};

static const RunBeforeEntry run_before_zl5[6] = {
    { 2, 2, 1 },
    { 2, 3, 0 },
    { 3, 0, 5 },
    { 3, 1, 4 },
    { 3, 2, 3 },
    { 3, 3, 2 },
};

static const RunBeforeEntry run_before_zl6[7] = {
    { 2, 3, 0 },
    { 3, 0, 1 },
    { 3, 1, 2 },
    { 3, 2, 4 },
    { 3, 3, 3 },
    { 3, 4, 6 },
    { 3, 5, 5 },
};

static const RunBeforeEntry run_before_zl7[15] = {
    { 3, 1, 6 },
    { 3, 2, 5 },
    { 3, 3, 4 },
    { 3, 4, 3 },
    { 3, 5, 2 },
    { 3, 6, 1 },
    { 3, 7, 0 },
    { 4, 1, 7 },
    { 5, 1, 8 },
    { 6, 1, 9 },
    { 7, 1, 10 },
    { 8, 1, 11 },
    { 9, 1, 12 },
    { 10, 1, 13 },
    { 11, 1, 14 },
};

struct RunBeforeTablePtr {
    const RunBeforeEntry *table;
    uint8_t count;
};

static const RunBeforeTablePtr run_before_lut[7] = {
    { run_before_zl1, 2 },
    { run_before_zl2, 3 },
    { run_before_zl3, 4 },
    { run_before_zl4, 5 },
    { run_before_zl5, 6 },
    { run_before_zl6, 7 },
    { run_before_zl7, 15 },
};
