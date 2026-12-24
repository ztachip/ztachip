// SPDX-License-Identifier: Apache-2.0
// A thread adds four vectors, each with eight signed INT16 lanes.
vint16 vadd::x[4];
vint16 vadd::y[4];
vint16 vadd::z[4];

_kernel_ void vadd::add() {
    _VMASK = -1;       // Enable every lane.
    z[0] = x[0] + y[0];
    z[1] = x[1] + y[1];
    z[2] = x[2] + y[2];
    z[3] = x[3] + y[3];
}
