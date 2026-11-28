/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_sdk_math.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

int main(void) {
    const float left[12]={2,0,0,5,0,3,0,6,0,0,4,7};
    const float right[12]={0,-1,0,10,1,0,0,20,0,0,1,30};
    const float expected[12]={0,-2,0,25,3,0,0,66,0,0,4,127};
    float result[12],a[12],b[12];
    gcn_sdk_matrix_concat(left,right,result);assert(!memcmp(result,expected,sizeof(result)));
    memcpy(a,left,sizeof(a));gcn_sdk_matrix_concat(a,right,a);assert(!memcmp(a,expected,sizeof(a)));
    memcpy(b,right,sizeof(b));gcn_sdk_matrix_concat(left,b,b);assert(!memcmp(b,expected,sizeof(b)));
    float vector[3]={1,2,3};
    gcn_sdk_matrix_mult_vec(result,vector,vector,1);
    assert(vector[0]==21 && vector[1]==69 && vector[2]==139);
    vector[0]=1;vector[1]=2;vector[2]=3;
    gcn_sdk_matrix_mult_vec(result,vector,vector,0);
    assert(vector[0]==-4 && vector[1]==3 && vector[2]==12);
    gcn_sdk_matrix_identity(result);gcn_sdk_matrix_concat(result,left,a);
    assert(!memcmp(a,left,sizeof(a)));
    uint32_t bits[12]={0x7fc12345,0x80000000,0x7f800000,0xff800000,1,0x00800000};
    memcpy(a,bits,sizeof(bits));gcn_sdk_matrix_copy(a,a);gcn_sdk_matrix_copy(a,b);
    assert(!memcmp(a,bits,sizeof(bits)) && !memcmp(b,bits,sizeof(bits)));
    uint32_t random=7;
    for(unsigned sample=0;sample<1000;++sample) {
        for(unsigned i=0;i<12;++i) {
            random=random*1664525u+1013904223u;a[i]=(float)((int)(random%2001)-1000)/127.f;
            random=random*1664525u+1013904223u;b[i]=(float)((int)(random%2001)-1000)/127.f;
        }
        gcn_sdk_matrix_concat(a,b,result);
        for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col) {
            double oracle=col==3?a[row*4+3]:0;
            for(unsigned k=0;k<3;++k)oracle+=(double)a[row*4+k]*b[k*4+col];
            assert(fabs((double)result[row*4+col]-oracle)<0.00005);
        }
    }
    puts("native SDK matrix HLE: affine outputs, in-place aliases, bit-preserving copy and 1000 independent arithmetic cases passed");
    return 0;
}
