#ifndef H264_HLS_COMPAT_H
#define H264_HLS_COMPAT_H

// csim/HLS portability shim for hls::stream, following the pattern
// used by intra_pred.h / motion_comp.h:
// under real Vitis HLS (__VITIS_HLS__ defined) this pulls in the real
// hls::stream/ap_int headers; otherwise it substitutes a std::queue-backed
// stand-in so the module can be built and tested with host g++.
//
// NOTE: if your project already has its own hls_compat.h, use that one
// instead and treat this file as disposable — this is a
// minimal stand-in with the behavior these modules
// rely on. Mismatched or missing
// hls_compat.h is one of the likely causes of "everything undeclared"
// errors if h264_common_types.h can't find it on the include path.

#if defined(__VITIS_HLS__)
  #include <hls_stream.h>
  #include <ap_int.h>
#else
  #include <queue>
  #include <cassert>
  #include <cstddef>
  #include <cstdint>

  namespace hls {
  template <typename T>
  class stream {
   public:
    stream() {}
    explicit stream(const char*) {}

    void write(const T &val) { q_.push(val); }

    T read() {
      assert(!q_.empty() && "hls::stream read() on empty stream (csim stand-in)");
      T val = q_.front();
      q_.pop();
      return val;
    }

    bool read_nb(T &val) {
      if (q_.empty()) return false;
      val = q_.front();
      q_.pop();
      return true;
    }

    bool empty() const { return q_.empty(); }
    size_t size() const { return q_.size(); }

   private:
    std::queue<T> q_;
  };
  }  // namespace hls
#endif

#endif  // H264_HLS_COMPAT_H