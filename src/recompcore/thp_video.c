/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_thp_video.h"
#include <limits.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

struct GcnThpVideo {
    struct jpeg_decompress_struct codec;
    struct jpeg_error_mgr errors;
    jmp_buf failure;
    uint8_t* jpeg;
    size_t capacity;
};

static void jpeg_failed(j_common_ptr codec) {
    GcnThpVideo* video=codec->client_data;
    longjmp(video->failure,1);
}

static void jpeg_message(j_common_ptr codec,int level) {
    if(level<0)jpeg_failed(codec);
}

void gcn_thp_video_close(GcnThpVideo* video) {
    if(!video)return;
    jpeg_destroy_decompress(&video->codec);
    free(video->jpeg);
    free(video);
}

static bool create_decoder(GcnThpVideo* video) {
    if(setjmp(video->failure))return false;
    jpeg_create_decompress(&video->codec);
    return true;
}

GcnThpVideo* gcn_thp_video_open(void) {
    GcnThpVideo* video=calloc(1,sizeof(*video));
    if(!video)return NULL;
    video->codec.err=jpeg_std_error(&video->errors);
    video->codec.client_data=video;
    video->errors.error_exit=jpeg_failed;
    video->errors.emit_message=jpeg_message;
    if(!create_decoder(video)) {
        gcn_thp_video_close(video);
        return NULL;
    }
    return video;
}

/* THP stores a baseline JPEG scan without byte stuffing. The title's
 * single-scan, no-restart packets end in EOI followed by word padding. */
static size_t make_jpeg(GcnThpVideo* video,const uint8_t* source,size_t size) {
    if(size<6 || size>SIZE_MAX/2u || size>ULONG_MAX/2u ||
       source[0]!=0xff || source[1]!=0xd8)return 0;
    size_t scan=2;
    unsigned marker=0;
    while(size-scan>=4 && source[scan]==0xff) {
        marker=source[scan+1];
        if(marker==0xdd || marker==0xd9)return 0;
        const unsigned length=(unsigned)source[scan+2]*256u+source[scan+3];
        if(length<2 || length>size-scan-2)return 0;
        scan+=2+length;
        if(marker==0xda)break;
    }
    size_t end=size;
    while(end>scan && source[end-1]==0 && size-end<3)--end;
    if(marker!=0xda || end-scan<2 || source[end-2]!=0xff || source[end-1]!=0xd9)
        return 0;
    if(size*2>video->capacity) {
        void* resized=realloc(video->jpeg,size*2);
        if(!resized)return 0;
        video->jpeg=resized;
        video->capacity=size*2;
    }
    memcpy(video->jpeg,source,scan);
    uint8_t* dest=video->jpeg+scan;
    for(size_t i=scan;i<end-2;i++) {
        const uint8_t byte=source[i];
        *dest++=byte;
        if(byte==0xff)*dest++=0;
    }
    *dest++=0xff;
    *dest++=0xd9;
    return (size_t)(dest-video->jpeg);
}

static uint8_t* write_i8_tiles(uint8_t* out,JSAMPARRAY rows,unsigned width,unsigned height) {
    for(unsigned y=0;y<height;y+=4) {
        for(unsigned x=0;x<width;x+=8) {
            memcpy(out,rows[y]+x,8);
            memcpy(out+8,rows[y+1]+x,8);
            memcpy(out+16,rows[y+2]+x,8);
            memcpy(out+24,rows[y+3]+x,8);
            out+=32;
        }
    }
    return out;
}

bool gcn_thp_video_decode(GcnThpVideo* video,const uint8_t* source,uint32_t bytes,
                          GcnThpPlane plane,void* user) {
    if(!video || !source || !plane)return false;
    const size_t size=make_jpeg(video,source,bytes);
    if(!size)return false;
    struct jpeg_decompress_struct* codec=&video->codec;
    if(setjmp(video->failure)) {
        jpeg_abort_decompress(codec);
        return false;
    }
    jpeg_mem_src(codec,video->jpeg,(unsigned long)size);
    if(jpeg_read_header(codec,TRUE)!=JPEG_HEADER_OK ||
       codec->data_precision!=8 || codec->progressive_mode ||
       codec->jpeg_color_space!=JCS_YCbCr || codec->num_components!=3 ||
       codec->image_width%16 || codec->image_height%16 ||
       (uint64_t)codec->image_width*codec->image_height>UINT32_MAX) {
        jpeg_abort_decompress(codec);
        return false;
    }

    uint8_t* destinations[3];
    JSAMPARRAY rows[3];
    unsigned widths[3];
    for(unsigned i=0;i<3;i++) {
        const unsigned shift=i!=0;
        const int sampling=i==0 ? 2 : 1;
        if(codec->comp_info[i].h_samp_factor!=sampling ||
           codec->comp_info[i].v_samp_factor!=sampling) {
            jpeg_abort_decompress(codec);
            return false;
        }
        widths[i]=codec->image_width>>shift;
        destinations[i]=plane(user,i,widths[i]*(codec->image_height>>shift));
        if(!destinations[i]) {
            jpeg_abort_decompress(codec);
            return false;
        }
        rows[i]=codec->mem->alloc_sarray((j_common_ptr)codec,JPOOL_IMAGE,widths[i],16u>>shift);
    }
    codec->raw_data_out=TRUE;
    if(!jpeg_start_decompress(codec)) {
        jpeg_abort_decompress(codec);
        return false;
    }
    while(codec->output_scanline<codec->output_height) {
        if(jpeg_read_raw_data(codec,rows,16)!=16) {
            jpeg_abort_decompress(codec);
            return false;
        }
        for(unsigned i=0;i<3;i++)
            destinations[i]=write_i8_tiles(destinations[i],rows[i],widths[i],i==0 ? 16u : 8u);
    }
    return jpeg_finish_decompress(codec)!=0;
}
