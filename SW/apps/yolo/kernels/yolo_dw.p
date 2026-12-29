// SPDX-License-Identifier: Apache-2.0
// One vector per group of eight channels. The first k*k vectors hold
// the weights. The remaining vectors hold the input rectangle and halo.
// The largest footprint is 49 + 14*10 for 7x7 on an 8x4 output tile.
// Each of the 16 threads also uses four private vectors for transfers.
_share vint16 dw::w[189];
vint16 dw::x[4];
vint16 *dw::p;
vint32 dw::a;
vint32 dw::b;

// Gen1 320, all nine spatial depthwise layers took 6112 us.
// Save both halves of each FP32 scale before overwriting w with filters.
// The same channel serves both pixels. Duplicate its scale in the order
// dw::finish uses for a and b so PACK32 and FPU.V.MAC agree on the lane.
// Each thread keeps its own copy while the next input tile arrives.
_kernel_ void dw::scale() {
    _VMASK = -1;
    x[0]=w[0];
    x[1]=w[1];
    x[2]=w[0];
    x[3]=w[1];
}
// Gen1 320 board total for wide DW3x3 + DW7x7, 9 layers, 6112 us.
// Place the FP32 bias in the same order as the output accumulator vector. No per-
// pixel CPU conversion is needed.
_kernel_ void dw::bias() {
    _VMASK = -1;
    x[0]=w[2];
    x[1]=w[3];
    x[2]=w[2];
    x[3]=w[3];
}

// The 8-column programs map tid to (row, column pair) in a 4x4
// grid. The 5-column programs use two 5x3 planes. For t in [0,14],
// (13*t)>>6 is floor(t/5). Thread 15 repeats thread 0 and is omitted
// from the store. Initialize the input pointer once per channel group.
// Fold the filter length into the pointer offset for the shared tile.
// Layer 112, 40x40x80, took 1640 us on Gen1 at 320.
// The first nine vectors are taps. A stride-one 8x4 output needs a
// 10x6 input. Advance ten per row and two per horizontal pixel pair.
_kernel_ void dw::init_three8() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=9+r*10+c*2;
    p=&w[o];
}

// Gen1 320 board total for wide DW3x3, 8 layers, 5197 us.
// Accumulate 3x3 stride one over the shared halo. Reuse each filter vector for two
// pixels in the 8x4 tile.
_kernel_ void dw::three8() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            a+=p[10*i+j]*w[3*i+j];
            b+=p[10*i+(j+1)]*w[3*i+j];
        }
    }
}

// Gen1 320 layer 057, 10x10x128, took 320 us.
// A five-column tile plus halo has a pitch of seven. For thread t=5*r+c,
// t+2*r is the input offset 7*r+c. Add nine to step past the filter.
_kernel_ void dw::init_three5() {
    int r,t,o;
    t=tid;
    t=(t+((t+1)>>4))&15;
    r=(t*13)>>6;
    o=9+t+r*2;
    p=&w[o];
}
// Gen1 320 layer 099, 10x10x128, took 314 us.
// The two 5x3 planes start three input rows apart. Use the same tap on
// both planes at offsets j and j+21 in each seven-column input row.
// pixels in the 5x6 tile.
_kernel_ void dw::three5() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            a+=p[7*i+j]*w[3*i+j];
            b+=p[7*i+(j+21)]*w[3*i+j];
        }
    }
}

// Stride two. Adjacent output pixels start two input columns apart.
// Precompute the 3x3 stride two input pointer for a 8x4 tile. Hoist invariant index
// math out of the tap loop.
_kernel_ void dw::init_down8() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=9+r*34+c*4;
    p=&w[o];
}

// Accumulate 3x3 stride two over the shared halo. Reuse each filter vector for two
// pixels in the 8x4 tile.
_kernel_ void dw::down8() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            a+=p[17*i+j]*w[3*i+j];
            b+=p[17*i+(j+2)]*w[3*i+j];
        }
    }
}

// Precompute the 3x3 stride two input pointer for a 5x6 tile. Hoist invariant index
// math out of the tap loop.
_kernel_ void dw::init_down5() {
    int r,t,o;
    t=tid;
    t=(t+((t+1)>>4))&15;
    r=(t*13)>>6;
    o=9+t*2+r*12;
    p=&w[o];
}

// Accumulate 3x3 stride two over the shared halo. Reuse each filter vector for two
// pixels in the 5x6 tile.
_kernel_ void dw::down5() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            a+=p[11*i+j]*w[3*i+j];
            b+=p[11*i+(j+66)]*w[3*i+j];
        }
    }
}

// All 49 taps remain resident across the spatial loop.
// Precompute the 7x7 stride one input pointer for a 8x4 tile. Hoist invariant index
// math out of the tap loop.
_kernel_ void dw::init_seven8() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=49+r*14+c*2;
    p=&w[o];
}

// Accumulate 7x7 stride one over the shared halo. Reuse each filter vector for two
// pixels in the 8x4 tile.
_kernel_ void dw::seven8() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<7;i++) {
#pragma unroll
        for(j=0;j<7;j++) {
            a+=p[14*i+j]*w[7*i+j];
            b+=p[14*i+(j+1)]*w[7*i+j];
        }
    }
}

// Gen1 320 layer 101, 10x10x256, took 915 us.
// A 5x6 tile plus the three-pixel halo needs 11 columns. Advance six
// extra vectors per row beyond the five already counted by t.
_kernel_ void dw::init_seven5() {
    int r,t,o;
    t=tid;
    t=(t+((t+1)>>4))&15;
    r=(t*13)>>6;
    o=49+t+r*6;
    p=&w[o];
}

// Gen1 320 layer 101, 915 us for the whole 7x7 operation.
// Hold all 49 filter taps across tiles. The second pixel is three rows
// below the first, so each tap also reads 3 x 11 = 33 vectors ahead.
_kernel_ void dw::seven5() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<7;i++) {
#pragma unroll
        for(j=0;j<7;j++) {
            a+=p[11*i+j]*w[7*i+j];
            b+=p[11*i+(j+33)]*w[7*i+j];
        }
    }
}
// The previous tile can use x for writeback while both new sums stay
// live. Materialize both signed 32-bit results only after that store.
// Gen1 320 board total for wide DW3x3 + DW7x7, 9 layers, 6112 us.
// Extract both complete INT32 sums only after the previous tile releases the transfer
// registers.
_kernel_ void dw::finish() {
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}
