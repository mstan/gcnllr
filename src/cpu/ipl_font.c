/* SPDX-License-Identifier: MIT */
#include "cpu/ipl_font.h"
#include "cpu/aot_module.h"
#include "cpu/fifo_submit.h"
#include "memory/memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u8 glyph_code[264],encoding_code[8],quad_code[148];
static int glyph_bound,encoding_bound,quad_bound;
static u8 layout_code[832],line_code[256],font_getter_code[8];
static int layout_bound,line_bound,font_getter_bound;
static u8 placement_code[280];static int placement_bound;
static u64 glyph_calls,encoding_calls,quad_calls,layout_calls,placement_calls;
static u16 half(const u8* p) {return (u16)((u16)p[0]<<8|p[1]);}
static u32 word(const u8* p) {return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static const u8* span(CPUState* c,u32 address,u32 size) {
    u32 available;
    if ((address&1u) || !gcn_mem_in_mem1(address,size)) return NULL;
    const u8* p=gcn_mem_resolve(c,address,&available);
    return p && available>=size ? p : NULL;
}
static int binding(CPUState* c,u32 pc,u8* identity,u32 size,u64 hash,int* bound) {
    const u8* code=span(c,pc,size);
    if (!code) return 0;
    if (*bound) return !memcmp(code,identity,size);
    if (gcn_aot_fnv1a64(code,size)!=hash) return 0;
    memcpy(identity,code,size);*bound=1;return 1;
}
static int overlaps(u32 a,u32 n,u32 b,u32 m) {
    a&=0x1FFFFFFFu;b&=0x1FFFFFFFu;
    return (u64)a+n>b && (u64)b+m>a;
}
static int placement(CPUState* c) {
    const u32 sp=c->gpr[1],size=c->gpr[5],glyph=c->gpr[6];
    const u8* font=span(c,0x8145F200u,34),*page_data=span(c,c->gpr[13]-31960u,8);
    if(c->exception || c->halted || !font || !page_data || (sp&7u) ||
       !gcn_mem_in_mem1(sp-88u,96) || size>1024 || glyph>65535 ||
       overlaps(sp-88u,96,0x8145F200u,80) || overlaps(sp-88u,96,c->gpr[13]-31968u,24)) return 0;
    const u32 per_page=word(page_data),columns=half(font+26),width=half(font+16),height=half(font+18);
    const u32 atlas_width=half(font+30),atlas_height=half(font+32);
    if(!per_page || per_page>65535 || !columns || !height || !atlas_width || !atlas_height) return 0;
    const u32 page=glyph/per_page;
    if(page!=word(page_data+4)) return 0; // Page initialization stays native SDK code.
    const u32 local=glyph%per_page,col=local%columns,row=local/columns;
    const u64 right=(u64)(col+1u)*width,bottom=(u64)(row+1u)*height;
    const u64 ascent=(u64)half(font+8)*size*16u,descent=(u64)half(font+10)*size*16u;
    if(right>65535 || bottom>65535 || ascent>0x7FFFFFFFu || descent>0x7FFFFFFFu) return 0;
    const u32 x=c->gpr[3]&65535u,y=c->gpr[4]&65535u;
    const u32 registers[11]={y,(u32)((bottom<<14)/atlas_height),
        (u32)((right<<14)/atlas_width),(u32)(((u64)row*height<<14)/atlas_height),
        (u32)(((u64)col*width<<14)/atlas_width),y+(u32)descent/height,
        y-(u32)ascent/height,x+size*16u,page,x,0x8145F200u};
    mem_write32(c,sp+4,c->lr);mem_write32(c,sp-88u,sp);
    for(unsigned n=21;n<32;n++) mem_write32(c,sp-44u+(n-21u)*4u,c->gpr[n]);
    for(unsigned n=21;n<32;n++) c->gpr[n]=registers[n-21u];
    c->gpr[1]=sp-88u;c->pc=0x8130958Cu;c->cycles+=393u;
    c->cr=(c->cr&0x0FFFFFFFu)|((2u|(c->xer>>31))<<28);
    return 1;
}
int gcn_ipl_font_glyph(CPUState* c) {
    const u32 sp=c->gpr[1],address=c->gpr[13]-31828u;
    const u8* encoding=span(c,address,2);
    if (c->exception || c->halted || !encoding || (sp&7u) ||
        !gcn_mem_in_mem1(sp-24u,32) || overlaps(sp-24u,32,address,2)) return 0;
    const s32 character=(s32)c->gpr[3];
    u32 glyph=0,cycles=21,compare=32;u32 table=0;s32 compared=character;int clear_carry=0;
    if (half(encoding)!=2) {
        if (character>32) {
            compare=255;cycles=23;
            if (character<=255) glyph=(u32)character-32u;
        }
    } else {
        cycles=27;compare=223;
        if (character>=32 && character<=223) {
            table=0x813A4EF8u+((u32)character-32u)*2u;
        } else if (character>0x889E && character<=0xFFFF) {
            const s32 column=(character&255)-64;
            glyph=(u32)(((character>>8)-136)*188+column-(column>=64)+702);
            cycles=37u+(column>=64);compare=64;compared=column;clear_carry=1;
        } else if (character>=0x8140 && character<0x879E) {
            const s32 column=(character&255)-64;
            const s32 index=((character>>8)-129)*188+column-(column>=64);
            if (index<0) return 0;
            table=0x813A5078u+(u32)index*2u;cycles=44u+(column>=64);compare=64;compared=column;clear_carry=1;
        } else if (character>=0x879E && character<=0x889E) {
            cycles=29;compare=0x879E;
        } else return 0;
    }
    if (table) {
        const u8* entry=span(c,table,2);
        if (!entry || overlaps(sp-24u,32,table,2)) return 0;
        glyph=half(entry);
    }
    /* These routines expose a glyph index and preserve the caller's ABI.
     * Stack spills and temporary registers belong to the replaced call. */
    c->gpr[3]=glyph;c->cycles+=cycles;c->pc=c->lr&~3u;
    const u32 relation=compared<(s32)compare ? 8u : compared==(s32)compare ? 2u : 4u;
    c->cr=(c->cr&0x0FFFFFFFu)|((relation|(c->xer>>31))<<28);
    if (clear_carry) c->xer&=~0x20000000u;
    return 1;
}
int gcn_ipl_font_quad(CPUState* c) {
    const u32 sp=c->gpr[1];
    const u8* stack=span(c,sp,96);
    const u8* colors=span(c,c->gpr[13]-31952u,8);
    if (c->exception || c->halted || !stack || !colors || (sp&7u) || !c->external_write) return 0;
    const u16 vertices[4][5]={
        {c->gpr[30],c->gpr[27],0,c->gpr[25],c->gpr[24]},
        {c->gpr[28],c->gpr[27],0,c->gpr[23],c->gpr[24]},
        {c->gpr[28],c->gpr[26],0,c->gpr[23],c->gpr[22]},
        {c->gpr[30],c->gpr[26],0,c->gpr[25],c->gpr[22]}};
    u8 fifo[56];
    for (unsigned v=0;v<4;v++) {
        u8* p=fifo+v*14;
        for (unsigned n=0;n<3;n++) {p[n*2]=vertices[v][n]>>8;p[n*2+1]=vertices[v][n];}
        memcpy(p+6,colors+(v>=2 ? 4:0),4);
        for (unsigned n=3;n<5;n++) {p[n*2+4]=vertices[v][n]>>8;p[n*2+5]=vertices[v][n];}
    }
    /* GP is a byte stream. Whole-word submissions preserve every gather burst,
     * FIFO byte, CP effect and draw while avoiding per-component bus helpers. */
    if(!gcn_fifo_try_submit(c,fifo,sizeof(fifo)))
        for (unsigned n=0;n<sizeof(fifo);n+=4) c->external_write(c,0xCC008000u,word(fifo+n),4);
    for (unsigned n=21;n<32;n++) c->gpr[n]=word(stack+44+(n-21)*4);
    c->gpr[0]=word(stack+92);c->lr=c->gpr[0];c->gpr[1]=sp+88u;
    c->pc=c->lr&~3u;c->cycles+=48;
    return 1;
}
static int layout(CPUState* c) {
    const u32 sp=c->gpr[1],style_address=c->gpr[3],text_address=c->gpr[4];
    const u8* style=span(c,style_address,28),*font=span(c,0x8145F200u,20);
    const u8* pointer=span(c,c->gpr[13]-31964u,4),*encoding=span(c,c->gpr[13]-31828u,2);
    const u8* lines=span(c,sp+8u,4);
    if(c->exception || c->halted || !style || !font || !pointer || !encoding || half(encoding)==2 ||
        !lines || (s32)word(lines)<0 || (s32)c->gpr[10]<0 || (sp&7u) || !gcn_mem_in_mem1(sp-200u,208)) return 0;
    const u32 widths_address=word(pointer),size=half(style+26),height_denominator=half(font+18),width_denominator=half(font+16);
    const u8* widths=span(c,widths_address,224);
    if(!widths || !height_denominator || !width_denominator ||
        !span(c,c->gpr[5],2) || (c->gpr[6] && !span(c,c->gpr[6],4))) return 0;
    u32 available;const u8* text=gcn_mem_resolve(c,text_address,&available);
    if(!text || !available || !gcn_mem_in_mem1(text_address,available)) return 0;
    const u32 cap=available<1024 ? available:1024,limit=c->gpr[10],max_lines=word(lines);
    const s32 spacing=(s16)half(style+22),advance=spacing*16,line_advance=(s16)half(style+24)*16;
    const u32 maximum=half(style+8);
    const u64 ascent=(u64)half(font+8)*size*16u,descent=(u64)half(font+10)*size*16u;
    if(ascent>0x7FFFFFFFu || descent>0x7FFFFFFFu) return 0;
    u32 height=(u32)ascent/height_denominator+(u32)descent/height_denominator;
    u16 results[64];u32 written=0,line=0,x=0,count=0,position=0,measured=0,breaks=0,newlines=0;
    int early_zero=0,stopped=0;
    while(position<cap && text[position]) {
        const u32 character=text[position++],glyph=character>32 ? character-32u:0;
        int next_line=0;u32 delta=0;
        if(character==10) {++newlines;next_line=c->gpr[8]!=0;}
        else {
            const u64 product=(u64)size*widths[glyph]*16u;
            if(product>0x7FFFFFFFu) return 0;
            ++measured;delta=(u32)product/width_denominator+(u32)advance;
            const u32 next=(x+delta)&65535u;
            const s32 check=spacing>0 ? (s32)(next-(u32)advance):(s32)next;
            if(check>(s32)maximum) {
                next_line=c->gpr[7]!=0;
                if(next_line) {
                    if(position==cap) return 0;
                    if(text[position]==10) ++position;
                }
                stopped=c->gpr[9]!=0;
            }
        }
        if(next_line) {
            results[line]=(u16)(x ? x-(u32)advance:0);written=line+1u;
            ++line;++breaks;x=0;
            height=line>=64 ? 0:height+(u32)line_advance;
            if(!height) {early_zero=1;stopped=1;break;}
        }
        if(stopped || (max_lines && line>=max_lines)) {stopped=1;break;}
        if(character!=10) {x=(x+delta)&65535u;++count;}
        if(limit && count>=limit) {stopped=1;break;}
    }
    if(position==cap && !stopped) return 0;
    if(!early_zero) {
        if(max_lines && line>=max_lines) {--line;height-=(u32)line_advance;}
        else {results[line]=(u16)(x ? x-(u32)advance:0);written=line+1u;}
    }
    const u32 output_size=written*2u;
    if(!span(c,c->gpr[5],output_size)) return 0;
    const u32 input_address[]={style_address,text_address,widths_address,0x8145F200u,c->gpr[13]-31964u,c->gpr[13]-31828u};
    const u32 input_size[]={28,position+1u,224,20,4,2};
    for(unsigned n=0;n<6;n++) if(overlaps(sp-200u,208,input_address[n],input_size[n]) ||
        overlaps(c->gpr[5],output_size,input_address[n],input_size[n]) ||
        (c->gpr[6] && overlaps(c->gpr[6],4,input_address[n],input_size[n]))) return 0;
    if(overlaps(sp-200u,208,c->gpr[5],output_size) || (c->gpr[6] && overlaps(sp-200u,208,c->gpr[6],4))) return 0;
    for(u32 n=0;n<written;n++) mem_write16_cia(c,c->gpr[5]+n*2u,results[n],0x81308B10u);
    if(!early_zero && c->gpr[6]) mem_write32_cia(c,c->gpr[6],line,0x81308E90u);
    c->cr=(c->cr&0x0FFFFFFFu)|((((!early_zero && c->gpr[6]) ? 4u:2u)|(c->xer>>31))<<28);
    c->gpr[3]=height;c->pc=c->lr&~3u;
    /* HLE charges a bounded operation estimate. Internal instruction timing,
     * stack spills and per-character intermediate widths are not outputs. */
    c->cycles+=256u+192u*measured+128u*breaks+24u*newlines;return 1;
}
static void report(void) {
    fprintf(stderr,"[native-ipl-font] glyphs=%llu encodings=%llu quads=%llu layouts=%llu placements=%llu\n",
        (unsigned long long)glyph_calls,(unsigned long long)encoding_calls,(unsigned long long)quad_calls,(unsigned long long)layout_calls,(unsigned long long)placement_calls);
}
int gcn_ipl_font(CPUState* c) {
    if(c->pc==0x81309474u) {
        if(!binding(c,c->pc,placement_code,sizeof(placement_code),0xFFC9062EED4FA154ull,&placement_bound) || !placement(c)) return 0;
        if(!(glyph_calls+encoding_calls+quad_calls+layout_calls+placement_calls)) atexit(report);
        ++placement_calls;return 1;
    }
    if(c->pc==0x81308B6Cu) {
        if(!binding(c,c->pc,layout_code,sizeof(layout_code),0x7C8EB5B0A5A97925ull,&layout_bound) ||
            !binding(c,0x81308A6Cu,line_code,sizeof(line_code),0x9369F64DF6810AEAull,&line_bound) ||
            !binding(c,0x813012F0u,font_getter_code,sizeof(font_getter_code),0xE208E3EA1F5E7552ull,&font_getter_bound) ||
            !binding(c,0x8130B3E4u,encoding_code,sizeof(encoding_code),0xEE258AEDE8A8B4A7ull,&encoding_bound) ||
            !binding(c,0x813096F4u,glyph_code,sizeof(glyph_code),0xE96F6068C5628FEEull,&glyph_bound) || !layout(c)) return 0;
        if(!(glyph_calls+encoding_calls+quad_calls+layout_calls+placement_calls)) atexit(report);
        ++layout_calls;return 1;
    }
    if (c->pc==0x813095A8u) {
        if (!binding(c,c->pc,quad_code,sizeof(quad_code),0x7D49348A9762AC56ull,&quad_bound) ||
            !gcn_ipl_font_quad(c)) return 0;
        if (!(glyph_calls+encoding_calls+quad_calls+layout_calls+placement_calls)) atexit(report);
        ++quad_calls;return 1;
    }
    const int glyph=c->pc==0x813096F4u;
    if (!glyph && c->pc!=0x8130B3E4u) return 0;
    if (!binding(c,0x8130B3E4u,encoding_code,sizeof(encoding_code),0xEE258AEDE8A8B4A7ull,&encoding_bound)) return 0;
    if (glyph) {
        if (!binding(c,0x813096F4u,glyph_code,sizeof(glyph_code),0xE96F6068C5628FEEull,&glyph_bound) ||
            !gcn_ipl_font_glyph(c)) return 0;
    } else {
        const u8* value=span(c,c->gpr[13]-31828u,2);
        if (!value || c->exception || c->halted) return 0;
        c->gpr[3]=half(value);c->cycles+=2;c->pc=c->lr&~3u;
    }
    if (!(glyph_calls+encoding_calls+quad_calls+layout_calls+placement_calls)) atexit(report);
    if (glyph) ++glyph_calls;else ++encoding_calls;
    return 1;
}
