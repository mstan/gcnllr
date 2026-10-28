# SPDX-License-Identifier: MIT
"""Prepare and publish one native text-layout operation within an owned call.

The maintained layout algorithm remains the reference. Private plans never
survive a caller boundary; they do not assume that guest RAM stays immutable.
"""

def compose(text,once):
    begin=text.index('static int layout(CPUState* c) {')
    stores=text.index('    for(u32 n=0;n<written;n++) mem_write16_cia',begin)
    prefix=text[begin:stores].replace('static int layout(CPUState* c)',
        'static u32 layout_prepare(CPUState* c,GcnIplLayoutPlan* plan)',1)
    prefix=once(prefix,'!span(c,c->gpr[5],2)','!layout_writable(c,c->gpr[5],2)')
    prefix=once(prefix,'!span(c,c->gpr[6],4)','!layout_writable(c,c->gpr[6],4)')
    prefix=once(prefix,'!span(c,c->gpr[5],output_size)','!layout_writable(c,c->gpr[5],output_size)')
    branch=text.index('    if(c->pc==0x81308B6Cu) {')
    check=text.index('        if(!binding(',branch)
    end=text.index(' || !layout(c)) return 0;',check)
    rejected=text[check+len('        if('):end]
    helper=r'''
#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
typedef struct {u32 cost,height,written,line;bool early_zero;u16 widths[64];} GcnIplLayoutPlan;
static CPUState* layout_owner;
static bool layout_ready;
static GcnIplLayoutPlan layout_plan;
static u64 layout_parses,layout_commits;
static void layout_plan_report(void) {
 fprintf(stderr,"[firmware-layout-plan] parses=%llu commits=%llu\n",
  (unsigned long long)layout_parses,(unsigned long long)layout_commits);
}
void gcn_ipl_font_plan_begin(CPUState* c) {
 static bool reporting;if(!reporting){atexit(layout_plan_report);reporting=true;}
 layout_owner=c;layout_ready=false;
}
void gcn_ipl_font_plan_end(CPUState* c) {
 if(layout_owner==c){layout_owner=NULL;layout_ready=false;}
}
static bool layout_writable(CPUState* c,u32 address,u32 size) {
 const u32 offset=address&0x1fffffffu;
 /* This only validates an output. Its old bytes are not an input. Actual
  * ownership preparation/journaling occurs once before its published store. */
 return c->ram && !(address&1u) && !g_ppc_guest_aliases_overlap_mem1 &&
  gcn_mem_in_mem1(address,size) && offset<=c->ram_size && size<=c->ram_size-offset;
}
static bool layout_code_ready(CPUState* c) {
 return !('''+rejected+''');
}
'''+prefix+'''
    plan->cost=256u+192u*measured+128u*breaks+24u*newlines;
    plan->height=height;plan->written=written;plan->line=line;plan->early_zero=early_zero!=0;
    memcpy(plan->widths,results,written*sizeof(*results));
    return plan->cost;
}
static u32 layout_owned_cost(CPUState* c) {
 if(layout_owner!=c){GcnIplLayoutPlan scratch;return layout_prepare(c,&scratch);}
 layout_ready=false;
 if(!layout_code_ready(c))return 0;
 ++layout_parses;const u32 cost=layout_prepare(c,&layout_plan);
 layout_ready=cost!=0;return cost;
}
#endif
'''
    text=text[:begin]+helper+'\n'+text[begin:]
    end=text.index('\nstatic void report(void)')
    commit=r'''
#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
static int layout_owned(CPUState* c) {
 if(layout_owner!=c || !layout_ready)return layout(c);
 layout_ready=false;const GcnIplLayoutPlan* p=&layout_plan;
 if(p->written) {
  u8 bytes[128];
  for(u32 n=0;n<p->written;n++){bytes[n*2]=(u8)(p->widths[n]>>8);bytes[n*2+1]=(u8)p->widths[n];}
  c->pc=0x81308B10u;
  gcn_ipl_publish(c,c->gpr[5],c->ram+(c->gpr[5]&0x1fffffffu),bytes,p->written*2u);
 }
 if(!p->early_zero && c->gpr[6])mem_write32_cia(c,c->gpr[6],p->line,0x81308E90u);
 c->cr=(c->cr&0x0FFFFFFFu)|((((!p->early_zero && c->gpr[6])?4u:2u)|(c->xer>>31))<<28);
 c->gpr[3]=p->height;c->pc=c->lr&~3u;gcn_ipl_spent+=p->cost;
 ++layout_commits;return 1;
}
#endif
'''
    text=text[:end]+commit+text[end:]
    original='        if('+rejected+' || !layout(c)) return 0;'
    planned='''#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
        if(!(layout_owner==c && layout_ready) && !layout_code_ready(c))return 0;
        if(!layout_owned(c))return 0;
#else
'''+original+'''
#endif'''
    text=once(text,original,planned)
    cost=text.index('u32 gcn_ipl_font_layout_cost(CPUState* c) {')
    # The read-only cost planner is appended last by the maintained adapter.
    old=text[cost:]
    if not old.rstrip().endswith('}'):raise ValueError('Unknown layout cost planner boundary')
    text=text[:cost]+'''#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
u32 gcn_ipl_font_layout_cost(CPUState* c){return layout_owned_cost(c);}
#else
'''+old+'\n#endif\n'
    return text
