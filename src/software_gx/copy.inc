/* SPDX-License-Identifier: GPL-3.0-or-later
 * Scalar callback adaptation of gx_raster.c's copy-then-clear operation.
 * Filtering, texel sampling, tile encoding and pixel stores remain the
 * maintained software implementation. Callbacks publish active bytes only.
 */
void gx_raster_efb_copy(const GxCpState* cp) {
    (void)cp;
    build_efb_cfg();
    const u32 copy=s_bp[0x52];
    const int left=bits(s_bp[0x49],0,10),top=bits(s_bp[0x49],10,10);
    const int width=bits(s_bp[0x4a],0,10)+1,height=bits(s_bp[0x4a],10,10)+1;
    const int right=left+width,bottom=top+height;
    const u32 address=(s_bp[0x4b]&0x1fffffu)<<5;
    const u32 stride=(s_bp[0x4d]&0x3ffu)<<5;
    const u32 low=s_bp[0x53],high=s_bp[0x54];
    const int w0=bits(low,0,6),w1=bits(low,6,6),w2=bits(low,12,6),w3=bits(low,18,6);
    const int w4=bits(high,0,6),w5=bits(high,6,6),w6=bits(high,12,6);
    const int clamp_top=bits(copy,0,1),clamp_bottom=bits(copy,1,1);
    const int half=bits(copy,9,1),depth=s_pf==PF_Z24;
    if(bits(copy,7,2)) {swgx_fail("Software copy gamma is unsupported");return;}
    if(right>(int)EFB_WIDTH || bottom>(int)EFB_HEIGHT || !stride) {
        swgx_fail("Software copy source bounds/stride");return;
    }
    if(bits(copy,14,1)) {
        const u32 scale=s_bp[0x4e]&0xffffu;
        const float yscale=bits(copy,10,1) ? (scale ? 256.f/scale:1.f):scale/256.f;
        const u32 rows=(u32)(height*yscale),row_bytes=(u32)width*2u;
        if((width&1) || !rows || stride<row_bytes || !s_cpu || !s_cpu->ram ||
           address>s_cpu->ram_size || (u64)rows*stride>s_cpu->ram_size-address) {
            swgx_fail("Software display destination bounds/layout");return;
        }
        u8* output=(u8*)calloc(rows,stride);
        if(!output) {swgx_fail("Software display allocation");return;}
        int scanY[EFB_WIDTH+2],scanU[EFB_WIDTH+2],scanV[EFB_WIDTH+2];
        for(u32 y=0;y<rows;y++) {
            int sy=top+(int)((float)y/yscale+0.5f);
            if(sy>=bottom)sy=bottom-1;
            int previous=sy-1,next=sy+1;
            if(clamp_top && previous<top)previous=top;
            if(clamp_bottom && next>=bottom)next=bottom-1;
            for(int x=0;x<width;x++)efb_copy_col(left+x,previous,sy,next,GetPixelColor,
                w0,w1,w2,w3,w4,w5,w6,scanY,scanU,scanV,x+1);
            scanY[0]=scanY[1];scanU[0]=scanU[1];scanV[0]=scanV[1];
            scanY[width+1]=scanY[width];scanU[width+1]=scanU[width];scanV[width+1]=scanV[width];
            for(int x=0;x<width;x+=2)efb_copy_pack(output+(size_t)y*stride,x,x+1,scanY,scanU,scanV);
        }
        const int ok=swgx_write(address,output,rows*stride,1,(u32)width,rows,stride);
        free(output);
        if(!ok || swgx_failed())return;
    } else {
        const u32 target=bits(copy,3,4),fmt=target/2u+(target&1u)*8u;
        const int out_w=half ? width/2:width,out_h=half ? height/2:height;
        const u32 bw=fmt==0 ? 8u:(fmt==1 || fmt==2 || fmt==7 || fmt==8 || fmt==9 || fmt==10) ? 8u:4u;
        const u32 bh=bw==8u ? (fmt==0 ? 8u:4u):4u;
        const u32 block_bytes=fmt==6 ? 64u:32u;
        const u32 tiles_x=out_w>0 ? ((u32)out_w+bw-1)/bw:0;
        const u32 rows=out_h>0 ? ((u32)out_h+bh-1)/bh:0;
        const u32 row_bytes=tiles_x*block_bytes;
        if(fmt>13 || (fmt==13 && !depth) || !rows || stride<row_bytes || !s_cpu ||
           address>s_cpu->ram_size || (u64)(rows-1)*stride+row_bytes>s_cpu->ram_size-address) {
            swgx_fail("Software texture destination format/bounds/layout");return;
        }
        u8* row=(u8*)malloc(row_bytes);
        if(!row) {swgx_fail("Software texture allocation");return;}
        for(u32 y=0;y<rows;y++) {
            for(u32 x=0;x<tiles_x;x++)efb_copy_texture_write_block(row+x*block_bytes,fmt,(int)x,(int)y,
                out_w,out_h,left,top,right,bottom,clamp_top,clamp_bottom,half,depth,
                bits(copy,15,1)&&bits(copy,16,1),w0+w1,w2+w3+w4,w5+w6,GetPixelColor);
            if(swgx_failed() || !swgx_write(address+y*stride,row,row_bytes,0,0,0,0))break;
        }
        free(row);
        if(swgx_failed())return;
    }
    if(bits(copy,11,1))efb_clear_rect();
}
