// SPDX-License-Identifier: Apache-2.0
// Depthwise workers for cnn_dw.m. A vector is eight independent channels
// at one pixel. The same lane selects the input, weight and output for
// every tap. Never reduce across channels. Shared w contains k*k filter
// vectors followed by the input rectangle. The largest uses 49+14*10
// vectors. The setup entry derives a private pointer from tid, halo pitch
// and stride. A new tile can reuse that pointer if its geometry is fixed.
//
// Keep the two pixel sums independent. The MAC exports low then high
// halves of a followed by the halves of b. The stride-two 5x5 entries
// have only a. Compact tiles store one plane of threads at a time, while
// 8-wide tiles interleave the two pixels of each thread. The coefficient
// and result transfers must use exactly the same thread and pixel count.
//
// The FPU applies the output map in SCRATCH. No previous result is live
// in w. The next halo may replace the old one after its last MAC. This
// leaves x free for the new sums without an extra finish launch.

_share vint16 dw::w[189];
vint16 dw::x[4];
vint16 *dw::p;
vint32 dw::a;
vint32 dw::b;

// The converter supplies one FP32 scale and one FP32 bias per
// output channel. The eight lanes hold different channels. Broadcast
// their two 16-bit halves to all spatial threads, then duplicate for
// the second pixel of a pair. The transfer exports only the first two
// vectors when multi=1. Both tables follow the same order as PACK32.
// This setup runs once per channel group, before filters overwrite w.
_kernel_ void dw::scale() {
    _VMASK = -1;
    x[0]=w[0];
    x[1]=w[1];
    x[2]=w[0];
    x[3]=w[1];
}
// Preserve both FP32 halves. The offline bias includes zero-point
// compensation, so even a convolution without a learned bias may need it.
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
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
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
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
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
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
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
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

// 5x5 uses a 12-wide input for adjacent output pairs at stride one.
// At stride two one 4x4 output uses an 11-wide input, so each row of
// threads advances 22 vectors and each column advances two. Both layouts
// reserve the first 25 vectors for weights. Never reuse the 3x3 offsets.
_kernel_ void dw::init_five() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=25+r*12+c*2;
    p=&w[o];
}

// Keep (j+1) together. With 12*i+j+1 the second pixel used the
// wrong tap in Gen1 Verilator. The two-corner fixture fails at pixel 1.
_kernel_ void dw::five() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<5;i++) {
#pragma unroll
        for(j=0;j<5;j++) {
            a+=p[12*i+j]*w[5*i+j];
            b+=p[12*i+(j+1)]*w[5*i+j];
        }
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

_kernel_ void dw::init_five_down() {
    int r,c,o;
    r=tid>>2;
    c=tid&3;
    o=25+r*22+c*2;
    p=&w[o];
}

_kernel_ void dw::five_down() {
    int i,j;
    a=0;
#pragma unroll
    for(i=0;i<5;i++) {
#pragma unroll
        for(j=0;j<5;j++) a+=p[11*i+j]*w[5*i+j];
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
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
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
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
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

// These compact entries run with exactly 14 active threads. Each thread
// holds one channel vector for each of two pixels, except for 5x5 down.
// For the 14x2 case a thread owns the same column in adjacent rows.
// The pitch is 14+4=18 and the shared footprint is 25+18*6=133.
// Keep the constant j+offset grouped. The kernel compiler unrolls both
// loops so each tap can be addressed relative to p without index math.
_kernel_ void dw::init_flat5() {
    int o;
    o=25+tid;
    p=&w[o];
}

_kernel_ void dw::flat5() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<5;i++) {
#pragma unroll
        for(j=0;j<5;j++) {
            a+=p[18*i+j]*w[5*i+j];
            b+=p[18*i+(j+18)]*w[5*i+j];
        }
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

// The seven-column entries map t=7*r+c for t in [0,13]. In this range
// (19*t)>>7 gives floor(t/7). First address = taps + stride *
// (t + (pitch-7)*r). When there are two planes, the other pixel sits
// two output rows below this one. Advance 2*stride*pitch input vectors.
// A 5x5 stride-two 7x4 tile would need 25+17*11=212 vectors. Use
// 7x2 instead (25+17*7=144) and never export the unused second sum.
_kernel_ void dw::init_short_down5() {
    int r,t,o;
    t=tid;
    r=(t*19)>>7;
    o=25+t*2+r*20;
    p=&w[o];
}

_kernel_ void dw::short_down5() {
    int i,j;
    a=0;
#pragma unroll
    for(i=0;i<5;i++) {
#pragma unroll
        for(j=0;j<5;j++) {
            a+=p[17*i+j]*w[5*i+j];
        }
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
}

// 5x5 stride one, pitch 11. Plane B starts 22 vectors later.
_kernel_ void dw::init_short5() {
    int r,t,o;
    t=tid;
    r=(t*19)>>7;
    o=25+t+r*4;
    p=&w[o];
}

_kernel_ void dw::short5() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<5;i++) {
#pragma unroll
        for(j=0;j<5;j++) {
            a+=p[11*i+j]*w[5*i+j];
            b+=p[11*i+(j+22)]*w[5*i+j];
        }
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

// 3x3 stride two, pitch 15. Plane B starts 60 vectors later.
_kernel_ void dw::init_short_down3() {
    int r,t,o;
    t=tid;
    r=(t*19)>>7;
    o=9+t*2+r*16;
    p=&w[o];
}

_kernel_ void dw::short_down3() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            a+=p[15*i+j]*w[3*i+j];
            b+=p[15*i+(j+60)]*w[3*i+j];
        }
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}

// 3x3 stride one, pitch 9. Plane B starts 18 vectors later.
_kernel_ void dw::init_short3() {
    int r,t,o;
    t=tid;
    r=(t*19)>>7;
    o=9+t+r*2;
    p=&w[o];
}

_kernel_ void dw::short3() {
    int i,j;
    a=0;
    b=0;
#pragma unroll
    for(i=0;i<3;i++) {
#pragma unroll
        for(j=0;j<3;j++) {
            a+=p[9*i+j]*w[3*i+j];
            b+=p[9*i+(j+18)]*w[3*i+j];
        }
    }
    x[0]=ACC_LO(a);
    x[1]=ACC_HI(a);
    x[2]=ACC_LO(b);
    x[3]=ACC_HI(b);
}
