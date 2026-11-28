/* SPDX-License-Identifier: MIT
 * Host-native GameCube SDK affine matrix operations. Inputs and outputs are
 * host float arrays; the function-native machine owns guest-memory barriers.
 * Inputs are copied before stores, including in-place concatenation.
 */
#ifndef GCNLLR_NATIVE_SDK_MATH_H
#define GCNLLR_NATIVE_SDK_MATH_H
#include <math.h>
#include <string.h>

typedef enum {
    GCN_SDK_MTX_IDENTITY=1,GCN_SDK_MTX_COPY,GCN_SDK_MTX_CONCAT,
    GCN_SDK_MTX_MULT_VEC,GCN_SDK_MTX_MULT_VEC_SR,
} GcnSdkMatrixOperation;

static inline void gcn_sdk_matrix_identity(float out[12]) {
    const float identity[12]={1,0,0,0,0,1,0,0,0,0,1,0};
    memcpy(out,identity,sizeof(identity));
}
static inline void gcn_sdk_matrix_copy(const float in[12],float out[12]) {
    memmove(out,in,12*sizeof(float));
}
static inline void gcn_sdk_matrix_concat(const float left[12],const float right[12],float out[12]) {
    float a[12],b[12],result[12];
    memcpy(a,left,sizeof(a));memcpy(b,right,sizeof(b));
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col) {
        float value=a[row*4]*b[col];
        value=fmaf(a[row*4+1],b[4+col],value);
        value=fmaf(a[row*4+2],b[8+col],value);
        // Preserve the paired-single accumulation order, including +0 in
        // rotation columns and the affine translation's final fused add.
        result[row*4+col]=fmaf(col==3?1.f:0.f,a[row*4+3],value);
    }
    memcpy(out,result,sizeof(result));
}
static inline void gcn_sdk_matrix_mult_vec(const float matrix[12],const float vector[3],
                                           float out[3],int translate) {
    float a[12],v[3],result[3];
    memcpy(a,matrix,sizeof(a));memcpy(v,vector,sizeof(v));
    for(unsigned row=0;row<3;++row) {
        // The paired SDK computes x/z and y/translation separately, then
        // sums the two single-precision lanes.
        const float x=fmaf(a[row*4+2],v[2],a[row*4]*v[0]);
        const float y=translate ? fmaf(a[row*4+3],1.f,a[row*4+1]*v[1]) : a[row*4+1]*v[1];
        result[row]=x+y;
    }
    memcpy(out,result,sizeof(result));
}
#endif
