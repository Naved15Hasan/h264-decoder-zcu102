#include <iostream>
#include <cstdint>
#include <ap_int.h>

inline uint8_t normalize_slice_type(uint32_t raw_slice_type) {
    return (raw_slice_type >= 5) ? (raw_slice_type - 5) : raw_slice_type;
}

int main() {
    uint32_t raw_st_vals[] = {10, 15, 295, 300};
    for(auto raw_st : raw_st_vals) {
        ap_uint<32> st = raw_st;
        ap_uint<32> old_out = (st >= 5) ? (ap_uint<32>)(st - 5) : st;
        ap_uint<3> old_st_mod = (st >= 5) ? (ap_uint<3>)(st - 5) : (ap_uint<3>)st;

        ap_uint<32> new_out = normalize_slice_type(st);
        ap_uint<3> new_st_mod = normalize_slice_type(st);

        std::cout << "st=" << st << ":\n";
        std::cout << "  old_out=" << old_out << ", new_out=" << new_out << "\n";
        std::cout << "  old_st_mod=" << old_st_mod << ", new_st_mod=" << new_st_mod << "\n";
    }
    return 0;
}
