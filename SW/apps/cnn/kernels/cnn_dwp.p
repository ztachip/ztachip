// SPDX-License-Identifier: Apache-2.0
// Packed depthwise workers for cnn_dwp.m. One thread owns a pixel of
// a 4x4 tile. Each lane owns two adjacent channels. B0 and B1 select
// different channels here, so keep two independent sums. The input tile
// has up to 10x10 locations including the halo. Stride advances window
// origins, while adjacent taps remain one input sample apart.
//
// The temporary coefficients in w must be expanded before the filters
// replace them. finish exports both sums for PACK32. MCORE reloads the
// two mapped values into x before pack joins their low bytes. Preserve
// the unsigned low byte when forming the final 16-bit word.

_share vint16 dw::w[49];
_share vint16 dw::tile[100];
vint16 dw::x[4];
vint16 *dw::p;
vint32 dw::a;
vint32 dw::b;

// Gen1 320 board total for packed DW3x3, layers 023/036/094/118, 2523 us.
// Keep private scale bits before the coefficient buffer becomes the shared filter
// cache.
_kernel_ void dw::scale() {
    _VMASK = -1;
    x[0]=w[0];
    x[1]=w[1];
    x[2]=w[2];
    x[3]=w[3];
}
// Gen1 320 board total for packed DW3x3, layers 023/036/094/118, 2523 us.
// Place the FP32 bias in the same order as the output accumulator vector. No per-
// pixel CPU conversion is needed.
_kernel_ void dw::bias() {
    _VMASK = -1;
    x[0]=w[4];
    x[1]=w[5];
    x[2]=w[6];
    x[3]=w[7];
}
// Gen1 320 layer 118, stride one, took 722 us.
// The 4x4 tile uses a 6x6 input with halo. The origin depends only on
// the thread, so retain its pointer when MCORE refills the shared tile.
_kernel_ void dw::step1() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=r*6+c;
    p=&tile[o];
}
// Gen1 320 layer 023, stride two, took 829 us.
// Four stride-two outputs need 3*2+3 = 9 inputs. A step in output
// coordinates therefore advances 18 vectors vertically or 2 horizontally.
_kernel_ void dw::step2() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=r*18+c*2;
    p=&tile[o];
}
// Compute the 7x7 window origin once. The spatial offset repeats for every 4x4 tile.
_kernel_ void dw::step7() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=r*10+c;
    p=&tile[o];
}
// Gen1 320 layer 118, 722 us for the whole layer.
// One packed word represents two different channels. Each needs its own
// sum, scale and bias. Adding both products would mix two output filters.
_kernel_ void dw::three() {
    int i,j;
    vint16 v;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            v=p[6*i+j];
            a+=B0(v)*B0(w[3*i+j]);
            b+=B1(v)*B1(w[3*i+j]);
        }
    }
}
// Gen1 320 stride-two layers 023, 036 and 094 took 829, 621 and 351 us.
// Stride changes the window origin, but adjacent taps remain one input
// apart. Keep the nine-column pitch when walking the shared input.
_kernel_ void dw::down() {
    int i,j;
    vint16 v;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            v=p[9*i+j];
            a+=B0(v)*B0(w[3*i+j]);
            b+=B1(v)*B1(w[3*i+j]);
        }
    }
}
// Experimental 7x7 specialization. The measured detector chooses the wider, unpacked
// spatial tile for this shape.
_kernel_ void dw::seven() {
    int i,j;
    vint16 v;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<7;i++) {
#pragma unroll
        for(j=0;j<7;j++) {
            v=p[10*i+j];
            a+=B0(v)*B0(w[7*i+j]);
            b+=B1(v)*B1(w[7*i+j]);
        }
    }
}
// Gen1 320 board total for packed DW3x3, layers 023/036/094/118, 2523 us.
// Extract both complete INT32 sums only after the previous tile releases the transfer
// registers.
_kernel_ void dw::finish() {
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

// Gen1 320 packed depthwise total, 2523 us including conversion and store.
// The SPU already clipped both channels. A signed low byte of -1 must
// contribute 255. Adding -1 to the shifted high byte would borrow one
// from the next channel. Fix only negative low bytes, then reset the
// lane mask before assembling all eight pairs for a 128-bit store.
_kernel_ void dw::pack() {
    vint32 t;
    _VMASK=LT(x[0],0);
    x[0]=x[0]+256;
    _VMASK=-1;
    t=x[1]*256;
    t+=x[0];
    x[0]=ACC_LO(t);
}
