// SPDX-License-Identifier: Apache-2.0
// One thread per query. Each core produces eight keys or value channels.
_share vint16 score::key[32];
vint16 score::q[4];
vint16 score::out[2];
vint32 score::sum;
_share int16 score::zero;
// Gen1 320 layer 055, 3415 us including both heads.
// Center in INT16 because two signed bytes can differ by 255. A common
// key zero point cancels when the FPU subtracts the row maximum.
_kernel_ void score::center() {
    _VMASK=-1;
    q[0]=q[0]-zero;
    q[1]=q[1]-zero;
    q[2]=q[2]-zero;
    q[3]=q[3]-zero;
}
// Gen1 320 layer 055, 3415 us including both heads.
// A thread owns a query. A lane owns a key. Reuse each scalar Q value
// across eight lanes and share each K vector across the ten queries.
_kernel_ void score::dot() {
    int i,j;
    _VMASK=-1;
    sum=0;
#pragma unroll
    for(i=0;i<4;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=key[8*i+j]*q[i][j];
        }
    }
    out[0]=ACC_LO(sum);
    out[1]=ACC_HI(sum);
}

// Hold all 100 original values for a group of 8 channels. The weights
// arrive in 56 and 48 element transfers. Four final lanes have zero weight.
_share vint16 value::v[104];
vint16 value::p[7];
vint32 value::sum;
vint32 value::mass;
// Gen1 320 layer 055, 3415 us including both heads.
// For each query accumulate sum = sum(w*V) and mass = sum(w). Reuse
// the same rounded weights so a constant V survives normalization.
_kernel_ void value::first() {
    int i,j;
    _VMASK=-1;
    sum=0;
    mass=0;
#pragma unroll
    for(i=0;i<7;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=v[8*i+j]*p[i][j];
        }
        mass+=p[i];
    }
}
// Gen1 320 layer 055, 3415 us including both heads.
// Seven private vectors held weights 0..55. Refill six for 56..103.
// The last four weights are zero. Keep both running sums across the refill.
_kernel_ void value::last() {
    int i,j;
#pragma unroll
    for(i=0;i<6;i++) {
#pragma unroll
        for(j=0;j<8;j++) {
            sum+=v[8*(i+7)+j]*p[i][j];
        }
        mass+=p[i];
    }
    p[0]=ACC_LO(sum);
    p[1]=ACC_HI(sum);
}
// Gen1 320 layer 055, 3415 us including both heads.
// At equal scores mass reaches 100*32767 = 3276700. Even the worst
// signed numerator fits INT32. One reciprocal serves all 64 V channels.
_kernel_ void value::reduce() {
    int i;
    // Reduce the eight partial weight sums. Sign-extending a negative
    // low half subtracts 65536, so add one to its high half first.
    p[2]=ACC_LO(mass);
    p[3]=ACC_HI(mass);
    _VMASK=LT(p[2],0);
    p[3]=p[3]+1;
    _VMASK=-1;
    mass=0;
#pragma unroll
    for(i=0;i<8;i++) mass+=p[3][i];
    mass=mass<<16;
#pragma unroll
    for(i=0;i<8;i++) mass+=p[2][i];
    p[2]=ACC_LO(mass);
    p[3]=ACC_HI(mass);
}

// Same tie handling as yround, after truncation of twice the scaled value.
_share int16 store::zero;
vint16 store::v;
vint16 store::adj;
vint32 store::half;
// Gen1 320 layer 055, 3415 us including both heads.
// The FPU truncated twice the scaled value. For +/-1.5 we get +/-3.
// Add one only for nonnegative lanes before shifting to produce +/-2.
_kernel_ void store::round() {
    _VMASK=-1;
    adj=v+1;
    _VMASK=LT(v,0);
    adj=v;
    _VMASK=-1;
    half=0;
    half+=adj;
    v=half>>1;
    v=v+zero;
}
