# Third-party notices

This repository does not contain the JM reference software, FFmpeg or any vendor IP.
Some of its code is derived from, or was checked against, the sources below.

## H.264/AVC JM reference software 19.1

These files contain tables or routines taken from JM 19.1 or written to follow it, as
their own comments state:

- `hw/hls/cavlc/src/vlc_tables.h`, `hw/hls/cavlc/src/vlc_tables_2d.h`, `hw/hls/cavlc/src/module06_cavlc.cpp`
- `hw/hls/iqit/src/module07_iq_it.cpp`
- `hw/hls/deblock/src/deblock_types.h`
- `hw/hls/motioncomp/src/motion_comp.cpp` (motion-vector prediction, "mirrors" the JM routine)

The notices shipped with JM 19.1 are reproduced below without changes.

### COPYRIGHT_ISO_IEC.txt

```text
/**********************************************************************
 * Software Copyright Licensing Disclaimer
 *
 * This software module was originally developed by contributors to the
 * course of the development of ISO/IEC 14496-10 for reference purposes
 * and its performance may not have been optimized.  This software
 * module is an implementation of one or more tools as specified by
 * ISO/IEC 14496-10.  ISO/IEC gives users free license to this software
 * module or modifications thereof. Those intending to use this software
 * module in products are advised that its use may infringe existing
 * patents.  ISO/IEC have no liability for use of this software module
 * or modifications thereof.  The original contributors retain full
 * rights to modify and use the code for their own purposes, and to
 * assign or donate the code to third-parties.
 *
 * This copyright notice must be included in all copies or derivative
 * works.  Copyright (c) ISO/IEC 2004, 2005, 2006, 2007, 2008.
 **********************************************************************/
```

### COPYRIGHT_ITU.txt

```text
/*
***********************************************************************
* COPYRIGHT AND WARRANTY INFORMATION
*
* Copyright 2001, International Telecommunications Union, Geneva
*
* DISCLAIMER OF WARRANTY
*
* These software programs are available to the user without any
* license fee or royalty on an "as is" basis. The ITU disclaims
* any and all warranties, whether express, implied, or
* statutory, including any implied warranties of merchantability
* or of fitness for a particular purpose.  In no event shall the
* contributor or the ITU be liable for any incidental, punitive, or
* consequential damages of any kind whatsoever arising from the
* use of these programs.
*
* This disclaimer of warranty extends to the user of these programs
* and user's customers, employees, agents, transferees, successors,
* and assigns.
*
* The ITU does not represent or warrant that the programs furnished
* hereunder are free of infringement of any third-party patents.
* Commercial implementations of ITU-T Recommendations, including
* shareware, may be subject to royalty fees to patent holders.
* Information regarding the ITU-T patent policy is available from
* the ITU Web site at http://www.itu.int.
*
* THIS IS NOT A GRANT OF PATENT RIGHTS - SEE THE ITU-T PATENT POLICY.
************************************************************************
*/

```

### disclaimer.txt

```text
/*
 * Disclaimer of Warranty
 *
 * These software programs are available to the user without any
 * license fee or royalty on an "as is" basis. The ITU-T
 * disclaims any and all warranties, whether express, implied, or
 * statutory, including any implied warranties of merchantability
 * or of fitness for a particular purpose.  In no event shall the
 * copyright-holder be liable for any incidental, punitive, or
 * consequential damages of any kind whatsoever arising from the
 * use of these programs.
 *
 * This disclaimer of warranty extends to the user of these programs
 * and user's customers, employees, agents, transferees, successors,
 * and assigns.
 *
 * The ITU-T does not represent or warrant that the programs furnished
 * hereunder are free of infringement of any third-party patents.
 * Commercial implementations of ITU-T standards, including shareware,
 * may be subject to royalty fees to patent holders.  Information
 * regarding the ITU patent policy is available from the ITU
 * Web site at http://www.itu.int.
 *
 */

```

## AMD/Xilinx embeddedsw drivers (MIT)

`sw/board_deploy_kit/src/zcu102_hdmi_bringup.c` contains code ported from these embeddedsw
drivers, or written to match them, as its comments state. Their copyright lines are:

```text
si5324drv.c
  Copyright (C) 2016 - 2020 Xilinx, Inc.  All rights reserved.
dp159.c
  Copyright (C) 2014 - 2020 Xilinx, Inc.  All rights reserved.
xvphy.c
  Copyright (C) 2015 - 2022 Xilinx, Inc.  All rights reserved.
  Copyright (C) 2022 - 2024 Advanced Micro Devices, Inc. All Rights Reserved.
xiic_l.c
  Copyright (C) 2002 - 2021 Xilinx, Inc.  All rights reserved.
```

```text
Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

## HDMI transmitter references

See `hw/video_out/wip_hdmi_tx/docs/THIRD_PARTY.md`. It lists the AMD/Xilinx embeddedsw
drivers (MIT) and the public TMDS projects that were consulted. The bare-metal
application it mentions (`sw/`) is not included here.

## External dependencies (not included)

- [u-dma-buf](https://github.com/ikwzm/udmabuf) by Ichiro Kawazome: Linux kernel module that provides
  the DMA buffer used by the player. Get it, and its licence, from upstream.
- AMD Vivado and Vitis HLS 2024.1, and the AMD IP they generate.

The files in `reports/` were produced by AMD Vivado and keep its copyright header.
