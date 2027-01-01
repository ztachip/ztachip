// SPDX-License-Identifier: Apache-2.0
// Pointwise workers for point.m. A thread owns one spatial location,
// or two adjacent locations in pair16. Each of eight lanes accumulates
// a different output channel. Six private input vectors can hold 96
// signed bytes. Each packed halfword supplies two products via separate
// B0 and B1 instructions. The 128 shared weight vectors serve all threads.
//
// Dense entries start a reduction. Continuation blocks add to the live
// INT32 sum. If every block streams, point.m clears the sum explicitly.
// Writing its halves back to x is safe only after the last read of that
// block. The next block can refill x without clearing sum. For pair16,
// both pixels must be complete and ordered low, high, low, high. A
// padded 8-channel input does not have the stride of a real 16-channel
// pixel. Its partner could be another row or outside the slice.
//
// The 320 timings below include the surrounding detector transfers.

_share vint16 point::w[128];
vint16 point::x[7];
vint32 point::next;
vint32 point::sum;

// The 160-input standalone case exercises this path. No board layer used it.
// Clear once before five stream32 calls. Clearing each time drops four blocks.
_kernel_ void point::clear() {
    _VMASK = -1;
    sum = 0;
}

// A short reduction has no third input register. The streamed entries leave
// sum live across all calls, just like stream32. Zero-padded weights
// discard the unused eight inputs when the logical width is 8 mod 16.
_kernel_ void point::dense16() {
    int j;
    sum=0;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[j])*B0(x[0][j]);
        sum+=B1(w[j])*B1(x[0][j]);
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

_kernel_ void point::stream16() {
    int j;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[j])*B0(x[0][j]);
        sum+=B1(w[j])*B1(x[0][j]);
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

_kernel_ void point::stream48() {
    int i,j;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 002, 80x80x32 to 80x80x32, 2231 us.
// Reduce 16 pairs. Lane l reads the two weights at byte offset 16*p+2*l
// for input pair p within the group. The input pair is shared by all lanes.
// Unroll the fixed size so no shape decisions enter the MAC sequence.
_kernel_ void point::dense32() {
    int i,j;
    sum=0;
#pragma unroll
    for(i=0;i<2;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Streaming fallback for widths such as 160. No separate camera timing.
// point.m replaces the 32-channel weight block on each call. Only the
// partial sum survives. A sparse test with taps in the first and final
// blocks catches an accidental reset even if the last block is correct.
_kernel_ void point::stream32() {
    int i,j;
#pragma unroll
    for(i=0;i<2;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 011, 40x40x64 to 40x40x64, 1817 us.
// This also starts longer reductions. Only this first block clears sum.
// One 64-input block consumes 32 of the 128 shared weight vectors.
// The other banks can change without disturbing these first 64 channels.
_kernel_ void point::dense64() {
    int i,j;
    sum=0;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 009, 80x80x48 to 80x80x32, 2720 us.
// Check lane 3 in the 320 ZUF. The first pair of weights is (65,-88).
// Inputs (7,-83) contribute 7759. If all 46 others are -121, the raw
// sum is -19829. Folded bias, scaling and SiLU produce signed byte -119.
_kernel_ void point::dense48() {
    int i,j;
    sum=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 113, 40x40x80 to 40x40x80, 2784 us.
// Five private vectors cover 40 packed pairs. Avoid 16 dummy channels.
// For the final 16 output channels point.m assigns different pixels to
// two pairs of cores. The weight order here stays identical.
_kernel_ void point::dense80() {
    int i,j;
    sum=0;
#pragma unroll
    for(i=0;i<5;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 083, 40x40x96 to 40x40x64, 2642 us.
// All six private input vectors are live for this reduction. Overwriting
// x[0] or x[1] before its final read would change a later MAC. Wider
// layers use multiple launches and keep the partial sum in INT32.
_kernel_ void point::dense96() {
    int i,j;
    sum=0;
#pragma unroll
    for(i=0;i<6;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 021, 40x40x128 to 40x40x64, 3539 us.
// Read the second block from w[32..63]. Reuse the private x addresses
// from dense64, so MCORE can reuse its input descriptor. The two blocks
// contribute to one output and share one final scale and bias.
_kernel_ void point::block1() {
    int i,j;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*(i+4)+j])*B0(x[i][j]);
            sum+=B1(w[8*(i+4)+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 077, 40x40x192 to 40x40x64, 5243 us.
// Read w[64..95]. At 192 channels this finishes the reduction. At 384
// or 512 channels this is the last resident block. Preserve the running
// sum so each streamed block can add to it without a SCRATCH spill.
_kernel_ void point::block2() {
    int i,j;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*(i+8)+j])*B0(x[i][j]);
            sum+=B1(w[8*(i+8)+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Layer 034 with 256 inputs took 3568 us. Layer 050 with 512 took 4006 us.
// Both use w[96..127]. Layer 034 reuses that bank across pixels. Layer
// 050 reloads it five times per tile for channels 192..511. Preserve sum
// across all five calls. The layer times also include different spatial shapes.
_kernel_ void point::block3() {
    int i,j;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*(i+12)+j])*B0(x[i][j]);
            sum+=B1(w[8*(i+12)+j])*B1(x[i][j]);
        }
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
}

// Gen1 320, all 41 pointwise layers took 87081 us.
// Copy both halves of each FP32 coefficient intact before loading filters
// over w. Replicating 32 channel parameters across 16 pixels costs space
// in SCRATCH but avoids issuing a separate FPU scale for each pixel.
_kernel_ void point::expand() {
    _VMASK = -1;
    x[0]=w[0];
    x[1]=w[1];
    x[2]=w[2];
    x[3]=w[3];
}

// Two consecutive NHWC pixels, one set of 16-channel filters. Each
// iteration consumes the same packed pair in two independent sums.
// Keep both activation vectors live through j=7, then overwrite them.
// The four result vectors match the low/high layout consumed by PACK32.
// This halves input and output command counts on full tiles and gives
// the issuing CPU more time per launch. It still computes every product.
// For an odd pixel count, only the final store suppresses the padded lane.
_kernel_ void point::pair16() {
    int j;
    sum=0;
    next=0;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[j])*B0(x[0][j]);
        sum+=B1(w[j])*B1(x[0][j]);
        next+=B0(w[j])*B0(x[1][j]);
        next+=B1(w[j])*B1(x[1][j]);
    }
    x[0]=ACC_LO(sum);
    x[1]=ACC_HI(sum);
    x[2]=ACC_LO(next);
    x[3]=ACC_HI(next);
}
