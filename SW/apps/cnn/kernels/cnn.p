// SPDX-License-Identifier: Apache-2.0
// Spatial convolution workers. In cnn.m the transfer order determines
// which pixel reaches a thread. Within that thread each of the eight
// lanes owns one output channel. All threads on a core share w. B0 and
// B1 extract signed bytes from packed words. Both contribute to the same
// channel reduction, unlike the even and odd outputs in cnn_dwp.p.
//
// The RGB worker sees all five input rows for a pair of stride-two
// windows. It can clear, accumulate and export in one launch. Streamed
// filters keep the INT32 accumulators live until the last tap. Write low
// then high halves for each pixel only after its last input read. PACK32
// reconstructs the signed bits. The schedule in cnn.m owns scaling, map
// choice and the transpose back to NHWC. Both one-map and four-map
// packed 3x3 paths now store signed bytes from SCRATCH. Keep the
// previous tile there while x holds the next inputs and sum halves.
// Never clamp partial sums or apply a second map on the PCORE port.
//
// The move, residual, pooling and detector helpers below share this image.
// Timing notes that mention 320 refer to complete detector layers.

_share vint16 yconv::w[72];
int yconv::tap;  // First weight vector of the current resident 3x3x16 tap.
vint16 yconv::x[9];
vint32 yconv::sum;
vint32 yconv::next;

// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// Reset the spatial accumulators once per tile. Later taps must add to the same
// signed sums.
_kernel_ void yconv::clearSpatial() {
    _VMASK = -1;
    sum = 0;
    next = 0;
    tap = 0;
}

// One vector holds two signed channels per output lane.
// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// One pixel per thread. Read 8 packed words for 16 input channels. Pair selection
// removes any separate unpack step.
_kernel_ void yconv::dense16() {
    int j;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[tap+j])*B0(x[0][j]);
        sum+=B1(w[tap+j])*B1(x[0][j]);
    }
    tap += 8;
}

// One vector holds two signed channels per output lane.
// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// One pixel per thread. Read 16 packed words for 32 input channels. Pair selection
// removes any separate unpack step.
_kernel_ void yconv::dense32() {
    int i,j;
#pragma unroll
    for(i=0;i<2;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
}

// One vector holds two signed channels per output lane.
// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// One pixel per thread. Read 32 packed words for 64 input channels. Pair selection
// removes any separate unpack step.
_kernel_ void yconv::dense64() {
    int i,j;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
        }
    }
}

// Gen1 320 layers 005 and 006 took 4660 and 4650 us respectively.
// All nine taps fit in 9 x 8 shared vectors for 16 input channels. The
// filter stays resident across tiles. Advance tap by eight vectors once
// per position and reset it only when starting the next spatial tile.
_kernel_ void yconv::pair16() {
    int j;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[tap+j])*B0(x[0][j]);
        sum+=B1(w[tap+j])*B1(x[0][j]);
        next+=B0(w[tap+j])*B0(x[1][j]);
        next+=B1(w[tap+j])*B1(x[1][j]);
    }
    tap += 8;
}

// Gen1 320 layer 014, 40x40x32 to 40x40x32, 4213 us.
// Each tap now needs 16 weight vectors. Nine taps would exceed w[72].
// MCORE streams one tap at a time and both pixels consume it before
// the next load replaces w. Keep both partial sums alive across loads.
_kernel_ void yconv::pair32() {
    int i,j;
#pragma unroll
    for(i=0;i<2;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
            next+=B0(w[8*i+j])*B0(x[i+2][j]);
            next+=B1(w[8*i+j])*B1(x[i+2][j]);
        }
    }
}

// Gen1 320 layer 107 took 15993 us over three submissions.
// Thread t owns row t/4 and columns 2*(t%4) and 2*(t%4)+1 of the 4x8 tile.
// Use the same filter for both pixels. Reloading it for the second pixel
// would double filter traffic. B0 and B1 still issue two separate MACs.
_kernel_ void yconv::pair64() {
    int i,j;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=B0(w[8*i+j])*B0(x[i][j]);
            sum+=B1(w[8*i+j])*B1(x[i][j]);
            next+=B0(w[8*i+j])*B0(x[i+4][j]);
            next+=B1(w[8*i+j])*B1(x[i+4][j]);
        }
    }
}

// Packed widths such as 48 use streamed blocks of 16, with no tap offset.
// Gen1 320 board total for Conv3x3, 28 layers / 54 calls, 154854 us.
// Advance a reduction by 16 channels when a full filter cannot remain resident.
_kernel_ void yconv::stream16() {
    int j;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[j])*B0(x[0][j]);
        sum+=B1(w[j])*B1(x[0][j]);
    }
}

// The two vertically adjacent outputs read rows 0..2 and 2..4.
// Words 1..2 carry the left pixel and 4..6 the center/right pair.
// Gen1 320 board total for RGB layer 000, 4 calls, 7676 us.
// All 27 input bytes per output are already here. Reset and export
// within this one launch. The streamed kernels need their accumulators
// between taps, so they still call clearSpatial and finishSpatial.
// Read every input in x[0..4] before overwriting x[0..3]. The pair is
// vertical. Keep low then high halves for row 0, then the same for row 1.
// The one-curve and four-curve stems use this same accumulator order.
_kernel_ void yconv::rgb() {
    int i;
    _VMASK = -1;
    sum = 0;
    next = 0;
#pragma unroll
    for(i=0;i<3;i++) {
        sum+=B0(w[6*i+0])*B1(x[i][1]);
        sum+=B1(w[6*i+0])*B0(x[i][2]);
        sum+=B0(w[6*i+1])*B1(x[i][2]);
        sum+=B0(w[6*i+2])*B0(x[i][4]);
        sum+=B1(w[6*i+2])*B1(x[i][4]);
        sum+=B0(w[6*i+3])*B0(x[i][5]);
        sum+=B0(w[6*i+4])*B1(x[i][5]);
        sum+=B1(w[6*i+4])*B0(x[i][6]);
        sum+=B0(w[6*i+5])*B1(x[i][6]);
        next+=B0(w[6*i+0])*B1(x[i+2][1]);
        next+=B1(w[6*i+0])*B0(x[i+2][2]);
        next+=B0(w[6*i+1])*B1(x[i+2][2]);
        next+=B0(w[6*i+2])*B0(x[i+2][4]);
        next+=B1(w[6*i+2])*B1(x[i+2][4]);
        next+=B0(w[6*i+3])*B0(x[i+2][5]);
        next+=B0(w[6*i+4])*B1(x[i+2][5]);
        next+=B1(w[6*i+4])*B0(x[i+2][6]);
        next+=B0(w[6*i+5])*B1(x[i+2][6]);
    }
    x[0] = ACC_LO(sum);
    x[1] = ACC_HI(sum);
    x[2] = ACC_LO(next);
    x[3] = ACC_HI(next);
}

// Generic unpacked filters outside the packed and pointwise paths.
// Generic fallback. Use the original single-byte filter order when packed dispatch is
// ineligible.
_kernel_ void yconv::plain8() {
    int j;
#pragma unroll
    for(j=0;j<8;j++) sum+=w[j]*x[0][j];
}

// Generic fallback. Depthwise has no reduction across channels.
_kernel_ void yconv::depth() {
    sum += w[0] * x[0];
}

// Duplicate each FP32 pair for the second pixel. The MCORE gather
// selects either two or four vectors from each plane.
// Gen1 320, 28 dense 3x3 layers took 154854 us in total.
// Expand each FP32 scale and bias in the order used by PACK32. A single
// mapped vector MAC can then handle both spatial sums with one curve.
_kernel_ void yconv::expand() {
    _VMASK = -1;
    x[0]=w[0];
    x[1]=w[1];
    x[2]=w[0];
    x[3]=w[1];
    x[4]=w[2];
    x[5]=w[3];
    x[6]=w[2];
    x[7]=w[3];
}

// x is dead after the final tap. Reuse its first four vectors for the
// two halves of each sum. RGB does this inline.
// Gen1 320, all dense 3x3 layers took 154854 us. Export both halves.
// PACK32 rebuilds the signed INT32 sum in SCRATCH. The converter folded
// the input zero point into bias, so accumulate raw signed bytes here.
_kernel_ void yconv::finishSpatial() {
    x[0] = ACC_LO(sum);
    x[1] = ACC_HI(sum);
    x[2] = ACC_LO(next);
    x[3] = ACC_HI(next);
}

// The other operators only need a single accumulator.
// Initialize the one-result fallback before its first tap.
_kernel_ void yconv::clear() {
    _VMASK = -1;
    sum = 0;
}

// Expose the final fallback accumulator for the same scale and SPU path.
_kernel_ void yconv::finish() {
    x[0] = ACC_LO(sum);
    x[1] = ACC_HI(sum);
}

// MCORE uses this aligned staging area for channel gathers and scatters.
_share int16 ymove::buf[1024];
// Gen1 320 board total for 14 concat 5191 us, 18 split 2181 us, value 64 us.
// Reserve local vectors for MCORE routing. Data movement needs no arithmetic loop.
_kernel_ void ymove::reserve() {
    buf[0]=0;
}

// Split the two Q15 factors into integer and fractional parts. The two
// contributions are rounded only once, after the full signed accumulation.
_share int16 yadd::coeff[8];
vint16 yadd::a;
vint16 yadd::b;
vint16 yadd::z;
vint32 yadd::acc;
// Gen1 320 board total for 10 residual adds, 2654 us.
// Combine residuals in one pass. Keep the fractional carry until both signed branches
// have contributed.
_kernel_ void yadd::run() {
    _VMASK=-1;
    a=a-coeff[0];
    b=b-coeff[1];
    acc=0;
    acc+=a*coeff[2];
    acc+=b*coeff[3];
    acc=acc<<15;
    acc+=a*coeff[4];
    acc+=b*coeff[5];
    acc+=coeff[7];
    z=acc>>15;
    z=z+coeff[6];
}

// Separable 5x5 maximum, one vector of eight channels per thread.
vint16 ypool::v[5];
// Gen1 320, three pool layers took 911 us in total.
// Each lane can choose a different winner. Restore the full mask after
// each comparison so losing a tap never excludes a later, larger sample.
_kernel_ void ypool::max5() {
    int i;
    _VMASK=-1;
#pragma unroll
    for(i=1;i<5;i++) {
        _VMASK=LT(v[0],v[i]);
        v[0]=v[i];
        _VMASK=-1;
    }
}

// Reduce 64 logits to eight lane maxima. The CPU can skip the block
// when all eight maxima are at or below its integer rejection threshold.
vint16 yscan::v[8];
// Gen1 320 board total for class scan + box decode, 2184 us.
// Keep independent lane maxima. A surviving lane triggers an exact scalar rescan.
_kernel_ void yscan::max8() {
    int i;
    _VMASK=-1;
#pragma unroll
    for(i=1;i<8;i++) {
        _VMASK=LT(v[0],v[i]);
        v[0]=v[i];
        _VMASK=-1;
    }
}

// FPU truncates twice the scaled BF16 value towards zero. Rounding
// away from zero on a tie requires +1 only on the nonnegative side.
_share int16 yround::zero;
vint16 yround::v;
vint16 yround::adjusted;
vint32 yround::half;
// BF16 fallback. Apply the final zero point after signed rounding.
_kernel_ void yround::run() {
    _VMASK=-1;
    adjusted=v+1;
    _VMASK=LT(v,0);
    adjusted=v;
    _VMASK=-1;
    half=0;
    half+=adjusted;
    v=half>>1;
    v=v+zero;
}

vint16 yqkv::v[2];
vint32 yqkv::wide;
// BF16 fallback. Preserve the sign through the FPU input conversion.
_kernel_ void yqkv::extend() {
    _VMASK=-1;
    wide=0;
    wide+=v[0];
    v[1]=ACC_HI(wide);
}
