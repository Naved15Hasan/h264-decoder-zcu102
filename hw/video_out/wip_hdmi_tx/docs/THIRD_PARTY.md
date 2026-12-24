# Third-Party and Open-Source Code Survey & License Tracking

**Project**: ZCU102 PL HDMI TX, Tier 1  
**Policy**: Record license and origin of all external references before reuse. Link layer and timing logic will be custom clean-room SystemVerilog implementations; drivers and initialization sequences may reuse permissive MIT/BSD open-source code from Xilinx embeddedsw.

---

## 1. AMD / Xilinx embeddedsw Drivers

| Component / File | Local File Path | Upstream Repository / Commit | License / SPDX | Relevance to Project |
|---|---|---|---|---|
| **Video PHY Controller Driver (`xvphy`)** | `$XILINX_VITIS/data/embeddedsw/XilinxProcessorIPLib/drivers/vphy_v1_15/` (`src/xvphy.c`, `src/xvphy_hdmi.c`, `src/xvphy_gthe4.c`, `src/xvphy.h`) | [github.com/Xilinx/embeddedsw](https://github.com/Xilinx/embeddedsw) tag `xilinx_v2024.1` | **MIT** (`SPDX-License-Identifier: MIT`) | Full C driver for Video PHY Controller AXI4-Lite registers, CPLL/QPLL configuration, line rate switching, and GT reset sequencing. |
| **Silicon Labs Si5324 Driver (`si5324drv`)** | `$XILINX_VITIS/data/embeddedsw/XilinxProcessorIPLib/drivers/v_hdmitxss_v6_4/examples/xhdmi_example/si5324drv.c`, `si5324drv.h` | [github.com/Xilinx/embeddedsw](https://github.com/Xilinx/embeddedsw) tag `xilinx_v2024.1` | **MIT** (`SPDX-License-Identifier: MIT`) | Frequency calculation algorithm and register settings to configure Si5324C for 148.500 MHz from the 114.285 MHz crystal reference. |
| **TI SN65DP159 Retimer Driver (`dp159`)** | `$XILINX_VITIS/data/embeddedsw/XilinxProcessorIPLib/drivers/v_hdmitxss_v6_4/examples/xhdmi_example/dp159.c`, `dp159.h` | [github.com/Xilinx/embeddedsw](https://github.com/Xilinx/embeddedsw) tag `xilinx_v2024.1` | **MIT** (`SPDX-License-Identifier: MIT`) | Register initialization for SN65DP159 at address `0x5E`, setting retimer mode, TX voltage swing, and equalization for 1.485 Gbps. |
| **AXI IIC Master Driver (`xiic` / `xiicps`)** | `$XILINX_VITIS/data/embeddedsw/XilinxProcessorIPLib/drivers/iic_v3_11/` and `iicps_v3_19/` | [github.com/Xilinx/embeddedsw](https://github.com/Xilinx/embeddedsw) tag `xilinx_v2024.1` | **MIT** (`SPDX-License-Identifier: MIT`) | Standard bare-metal I2C communication over PL AXI IIC or PS I2C EMIO. |

---

## 2. Public TMDS & Video References (Architecture & Verification Only)

| Project / Repository | Author / Organization | URL | License | Language | Relevance |
|---|---|---|---|---|---|
| **hdl-util/hdmi** | Sameer Puri | [github.com/hdl-util/hdmi](https://github.com/hdl-util/hdmi) | **MIT** | Verilog / SystemVerilog | Clean reference implementation of DVI 1.0 TMDS encoder algorithm (`tmds_channel.sv`) and serializer. |
| **Project F (projf-explore)** | Will Green | [github.com/projf/projf-explore](https://github.com/projf/projf-explore) | **MIT** | SystemVerilog | Reference video timing generators (CEA-861 1080p60) and display test patterns. |
| **rgb2dvi** | Digilent | [github.com/Digilent/vivado-library](https://github.com/Digilent/vivado-library) | **MIT / Digilent Hardware** | VHDL | Well-known FPGA TMDS encoder implementation based on DVI 1.0 section 3.2.2. |
| **LiteVideo** | EnjoyDigital / LiteX | [github.com/enjoy-digital/litevideo](https://github.com/enjoy-digital/litevideo) | **BSD 2-Clause** | Python / Migen | Open-source core generating video stream, DVI/HDMI framing, and PHY interface. |

---

## 3. Implementation Plan Regarding IP & Code
- **Link Layer RTL (`rtl/hdmi_tx_link/`)**: Written from scratch in clean SystemVerilog based solely on the published **DVI 1.0 Specification** (Section 3.2.2) and **docs/SPEC_link_layer.md**.
- **Timing Generator & Patterns (`rtl/vtiming/`, `rtl/patterns/`)**: Written from scratch in clean SystemVerilog based on **CTA-861-D** and **docs/SPEC_video_timing.md**.
- **Software Drivers (`sw/`)**: Bare-metal application will adapt the permissive MIT-licensed `si5324drv.c` and `dp159.c` routines from AMD/Xilinx embeddedsw to initialize the hardware clocks and retimer over the PL `HDMI_CTL` I2C bus.
