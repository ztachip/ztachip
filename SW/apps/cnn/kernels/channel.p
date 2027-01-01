// SPDX-License-Identifier: Apache-2.0
// Thread arithmetic for channel.m. gemv shares one 16-byte input strip
// with all threads. Each thread has different weights and each lane owns
// one output, so this projection can use the array with only one pixel.
// Finish the entire reduction before overwriting weights with sum halves.
//
// chan implements global means and channel gates. The narrow mean stores
// raw signed partials in 16 bits under the pixel bound in channel.m. Join
// them in 32 bits and subtract the zero point once per real sample.
// The other mean centers each sample and pads with its zero point.
// Rounding happens once after the FPU scale. Restore the lane mask before
// another worker uses it, even for a partially populated output tile.
//
// rgb receives already normalized channels. It changes their positions
// only. Lane order here is set by the SCATTER descriptor in channel.m.


// For a 1x1 spatial map, every thread owns eight *outputs*. A group
// of 16 inputs is shared by all 16 threads. Weights are private, the
// opposite of point.p. Two byte selects still take two MAC instructions.
_share vint16 gemv::input;
vint16 gemv::w[8];
vint32 gemv::sum;

_kernel_ void gemv::clear() {
    _VMASK=-1;
    sum=0;
}

_kernel_ void gemv::dot() {
    int j;
#pragma unroll
    for(j=0;j<8;j++) {
        sum+=B0(w[j])*B0(input[j]);
        sum+=B1(w[j])*B1(input[j]);
    }
}

// w dies after the last strip. Return the low half FIRST for PACK32.
// Moving this copy into each launch would extend the inner loop.
_kernel_ void gemv::finish() {
    w[0]=ACC_LO(sum);
    w[1]=ACC_HI(sum);
}

// Shared coefficients are signed zero points. In particular a sigmoid
// gate has codes -128..127 for real 0..1. Center in INT16 so a fully
// open gate multiplies by 255, not by -1. Keep products in INT32.
_share int16 chan::zx;
_share int16 chan::zg;
_share int16 chan::zy;
_share vint16 chan::factor;
vint16 chan::x[8];
vint32 chan::acc;
_kernel_ void chan::gate() {
    _VMASK=-1;
    x[0]=x[0]-zx;
    x[1]=factor-zg;
    acc=0;
    acc+=x[0]*x[1];
    x[0]=ACC_LO(acc);
    x[1]=ACC_HI(acc);
}

// Narrow maps can spend 14/16 of a core summing padding. Instead
// thread t owns pixels t, t+16, ... of the same eight channels.
// Accumulate RAW signed bytes with PAD(0). With <=4096 pixels, each
// partial is in [-32768,32512], so exporting only ACC_LO is exact.
// Subtract the zero point once per real pixel in the final INT32
// merge. Centering before the partial store could reach 65280.
_share vint16 chan::partial[16];
_share int16 chan::pixels;

_kernel_ void chan::stripe() {
    int i;
#pragma unroll
    for(i=0;i<8;i++) {
        acc+=x[i];
    }
    x[0]=ACC_LO(acc);
}

_kernel_ void chan::join() {
    int i;
    acc=0;
#pragma unroll
    for(i=0;i<16;i++) {
        acc+=partial[i];
    }
    acc-=zx*pixels;
    x[0]=ACC_LO(acc);
    x[1]=ACC_HI(acc);
}

// General path for wide maps, short reductions and cases exceeding
// the bound above. At 56x56x16 the old schedule below had only
// two threads with live vectors. On the Gen1 board this one
// reduction took 1339 of 2655 us for all ten averages. RTL measured
// 164725 of 306075 cycles. A pixel split must merge all INT32 partial
// sums before rounding once or it changes the quantized output.
// The last load pads with zx, so the average divides by the
// number of real pixels and needs no separate border correction.
_kernel_ void chan::clear() {
    _VMASK=-1;
    acc=0;
}

_kernel_ void chan::sum8() {
    int i;
#pragma unroll
    for(i=0;i<8;i++) {
        acc+=x[i];
        acc-=zx;
    }
}

_kernel_ void chan::finish() {
    x[0]=ACC_LO(acc);
    x[1]=ACC_HI(acc);
}

// Model::validate limits input/output scale to 32. The centered
// input magnitude is <=255 and a gate multiplies by at most 1. So
// the signed doubled result is at most 16320 before the +1 below.
// FPU truncates twice the scaled value. Add one on the nonnegative
// side before the arithmetic shift. Negative odd inputs already
// round down. stream.vhd saturates to signed 12-bit before lookup,
// then cnnClipTable saturates to signed INT8 on the final write.
_kernel_ void chan::round() {
    _VMASK=-1;
    x[1]=x[0]+1;
    _VMASK=LT(x[0],0);
    x[1]=x[0];
    _VMASK=-1;
    acc=0;
    acc+=x[1];
    x[0]=acc>>1;
    x[0]=x[0]+zy;
}

// SCATTER puts three normalized vectors in each thread. Consecutive
// threads own consecutive pixels. Lay out each RGB triplet in shared
// memory so CONCURRENT can drain 24 adjacent bytes per eight pixels.
// Keeping the source in private vectors avoids a second transpose.
vint16 rgb::planes[3];
_share vint16 rgb::interleaved[48];
vint16 *rgb::dst;
_kernel_ void rgb::init() {
    int i;
    i=tid*3;
    dst=&interleaved[i];
}
_kernel_ void rgb::zip() {
    _VMASK=-1;
    dst[0]=planes[0];
    dst[1]=planes[1];
    dst[2]=planes[2];
}
