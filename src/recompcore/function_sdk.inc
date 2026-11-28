/* SPDX-License-Identifier: MIT
 * Standard SDK matrix calls run as one native operation. Guest memory and
 * earned device time remain owned by the normal function-native machine.
 */
static bool function_sdk_read(GcnNativeMachine* m,u32 address,float* out,u32 count) {
    const u8* bytes=function_ram(m,address&0x1fffffffu,count*4u);
    if(!bytes || (address&3u))return false;
    for(u32 i=0;i<count;++i) {
        const u32 bits=dr_native_read_be(bytes+i*4u,4);
        memcpy(out+i,&bits,sizeof(bits));
    }
    return true;
}
void gcn_native_function_sdk(DrNativeCpu* native,GcnSdkMatrixOperation operation,u32 entry) {
    GcnNativeMachine* m=native->host;
    const u32 cycles[]={11,13,51,21,21};
    if(operation<GCN_SDK_MTX_IDENTITY || operation>GCN_SDK_MTX_MULT_VEC_SR || native->gqr[0])
        function_unsupported(native,entry,(u32)operation);
    if(native->work>=native->deadline)function_service(native,entry);
    if(native->resume)return;
    float a[12],b[12],result[12];
    u32 output=native->gpr[3],count=12;
    switch(operation) {
    case GCN_SDK_MTX_IDENTITY:gcn_sdk_matrix_identity(result);break;
    case GCN_SDK_MTX_COPY:
        if(!function_sdk_read(m,native->gpr[3],a,12))function_unsupported(native,entry,native->gpr[3]);
        gcn_sdk_matrix_copy(a,result);output=native->gpr[4];break;
    case GCN_SDK_MTX_CONCAT:
        if(!function_sdk_read(m,native->gpr[3],a,12) || !function_sdk_read(m,native->gpr[4],b,12))
            function_unsupported(native,entry,native->gpr[3]);
        gcn_sdk_matrix_concat(a,b,result);output=native->gpr[5];break;
    case GCN_SDK_MTX_MULT_VEC:case GCN_SDK_MTX_MULT_VEC_SR:
        if(!function_sdk_read(m,native->gpr[3],a,12) || !function_sdk_read(m,native->gpr[4],b,3))
            function_unsupported(native,entry,native->gpr[3]);
        gcn_sdk_matrix_mult_vec(a,b,result,operation==GCN_SDK_MTX_MULT_VEC);
        output=native->gpr[5];count=3;break;
    }
    if((output&3u) || native->work>UINT64_MAX-cycles[operation-1])function_unsupported(native,entry,output);
    // Charge the complete call in the existing native work coordinate.
    // Plain RAM does not introduce a device barrier; the normal deadline or
    // actual I/O observer commits earned time. No intermediate register
    // replay, guest stack saves, or instruction dispatch is retained.
    native->work+=cycles[operation-1];
    u8 bytes[48];
    for(u32 i=0;i<count;++i) {
        u32 bits;memcpy(&bits,result+i,sizeof(bits));dr_native_write_be(bytes+i*4u,4,bits);
    }
    if(!host_write_ram(m,output&0x1fffffffu,bytes,count*4u))function_unsupported(native,entry,output);
    ++m->function_sdk_calls[operation-1];
    if(native->work>=native->deadline)function_service(native,native->lr&~3u);
}
