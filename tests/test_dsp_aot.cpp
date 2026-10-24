// SPDX-License-Identifier: MIT
#include "Core/DSP/Aot/Aot.h"
#include "Core/DSP/DSPCore.h"
#include "Core/DSP/DSPTables.h"
#include "Core/DSP/Interpreter/DSPInterpreter.h"
#include "Core/DSP/Interpreter/DSPIntTables.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace DSP::Aot { Catalog GetFixtureCatalog(); }
extern volatile int g_dsp_int_pending;
using namespace DSP;
static void require(bool ok,const char* message,unsigned pc=0) {
  if(!ok){std::fprintf(stderr,"DSP AOT %s at %04x\n",message,pc);std::exit(1);}
}
static void seed(SDSP& s,unsigned pc,unsigned seed) {
  s.r={};s.pc=pc;s.control_reg=0;s.exceptions=0;
  s.external_interrupt_waiting=false;
  for(unsigned i=0;i<4;i++) {
    s.r.ar[i]=(seed+i*17)&0xff;s.r.ix[i]=i+1;s.r.wr[i]=0xffff;
  }
  s.r.sr=SR_INT_ENABLE|SR_EXT_INT_ENABLE|(seed&0xff);
  s.r.cr=0;s.r.prod.val=seed*0x12345ull;
  for(unsigned i=0;i<2;i++) {
    s.r.ac[i].val=(seed*0x11223344ull+i)&0x7fffffffffull;
    s.r.ax[i].val=seed*0x12345u+i;
  }
  std::memset(s.reg_stack_ptrs,0,sizeof(s.reg_stack_ptrs));
  std::memset(s.reg_stacks,0,sizeof(s.reg_stacks));
  for(unsigned i=0;i<DSP_DRAM_SIZE;i++)s.dram[i]=u16(i*29+seed);
  s.IFXRegsMutable().fill(0);
  s.SetMailboxRaw(Mailbox::CPU,0x80001234);s.SetMailboxRaw(Mailbox::DSP,0x80005678);
}
static void equal(const SDSP& a,const SDSP& b,unsigned pc) {
  require(!std::memcmp(&a.r,&b.r,sizeof(a.r)),"register mismatch",pc);
  require(a.pc==b.pc && a.control_reg==b.control_reg && a.exceptions==b.exceptions,"control mismatch",pc);
  require(!std::memcmp(a.reg_stack_ptrs,b.reg_stack_ptrs,sizeof(a.reg_stack_ptrs)) &&
          !std::memcmp(a.reg_stacks,b.reg_stacks,sizeof(a.reg_stacks)),"stack mismatch",pc);
  require(!std::memcmp(a.dram,b.dram,DSP_DRAM_BYTE_SIZE),"DRAM mismatch",pc);
  require(!std::memcmp(a.iram,b.iram,DSP_IRAM_BYTE_SIZE),"IRAM mismatch",pc);
  require(a.IFXRegs()==b.IFXRegs(),"IFX mismatch",pc);
  require(a.PeekMailbox(Mailbox::CPU)==b.PeekMailbox(Mailbox::CPU) &&
          a.PeekMailbox(Mailbox::DSP)==b.PeekMailbox(Mailbox::DSP),"mailbox mismatch",pc);
  require(a.GetStepCounter()==b.GetStepCounter(),"retired count mismatch",pc);
}
int main() {
  InitInstructionTable();
  const auto catalog=Aot::GetFixtureCatalog();
  require(catalog.count==2,"fixture catalog");
  DSPInitOptions left_opts,right_opts;
  left_opts.core_type=right_opts.core_type=DSPInitOptions::CoreType::Interpreter;
  std::copy_n(catalog.images[0].words,DSP_IROM_SIZE,left_opts.irom_contents.begin());
  right_opts.irom_contents=left_opts.irom_contents;
  DSPCore left,right;
  Interpreter::FinalizeInstructionTables();
  require(left.Initialize(left_opts)&&right.Initialize(right_opts),"initialization");
  auto& a=left.DSPState();auto& b=right.DSPState();
  std::fill_n(a.iram,DSP_IRAM_SIZE,0);std::fill_n(b.iram,DSP_IRAM_SIZE,0);
  a.GetAnalyzer().Analyze(a);b.GetAnalyzer().Analyze(b);
  {
    Aot::Engine native(left,catalog,true);
    for(unsigned offset=0;offset<1512;offset+=2) {
      unsigned pc=0x8000+offset;
      seed(a,pc,offset+7);seed(b,pc,offset+7);
      g_dsp_int_pending=0;native.RunCycles(1);int interrupt=g_dsp_int_pending;
      g_dsp_int_pending=0;right.GetInterpreter().Step();
      require(interrupt==g_dsp_int_pending,"interrupt mismatch",pc);equal(a,b,pc);
    }
    for(int budget:{1,7,8,9,16,17,200,216,511}) {
      seed(a,0x8f00,42);seed(b,0x8f00,42);
      require(native.RunCycles(budget)==right.RunCycles(budget),"budget return");equal(a,b,0x8f00);
    }
    // Exceptions must be delivered once, before selecting the native vector body.
    seed(a,0x8f00,42);seed(b,0x8f00,42);
    a.exceptions=b.exceptions=(1<<3)|(1<<4);
    native.RunCycles(1);right.GetInterpreter().Step();equal(a,b,0x8f00);
    seed(a,0x8f00,42);seed(b,0x8f00,42);
    a.control_reg=b.control_reg=CR_HALT;
    native.StepOnce();right.GetInterpreter().Step();equal(a,b,0x8f00);
    // A CPU request asserted while the microcode masks external interrupts
    // remains pending until it unmasks them. It must then vector exactly
    // once, without requiring another CPU CSR write (JAudio command queue).
    seed(a,0,42);seed(b,0,42);
    a.r.sr&=~SR_EXT_INT_ENABLE;b.r.sr&=~SR_EXT_INT_ENABLE;
    a.control_reg=b.control_reg=CR_EXTERNAL_INT;
    native.RunCycles(1);right.GetInterpreter().Step();equal(a,b,0);
    require(a.pc==1 && (a.control_reg&CR_EXTERNAL_INT),"masked external request was lost");
    a.r.sr|=SR_EXT_INT_ENABLE;b.r.sr|=SR_EXT_INT_ENABLE;
    native.RunCycles(1);right.GetInterpreter().Step();equal(a,b,1);
    require(a.pc==0x000f && !(a.control_reg&CR_EXTERNAL_INT) &&
            !(a.r.sr&SR_EXT_INT_ENABLE) && a.r.st[0]==1,"unmasked external request not delivered");
    const auto call_stack=a.reg_stack_ptrs[0];
    native.RunCycles(1);right.GetInterpreter().Step();equal(a,b,0x000f);
    require(a.pc==0x0010 && a.reg_stack_ptrs[0]==call_stack,"external request delivered twice");
    require(left.GetInterpreter().InterpretedInstructions()==0,"unexpected interpreted instruction");
    require(native.GetStats().native>756 && native.GetStats().misses==0,"native execution counters");
    for(unsigned offset=0;offset<1512;offset+=2) {
      a.pc=0x8000+offset;
      require(native.SkipKnownInstruction(),"static skip binding",a.pc);
      require(a.pc==0x8000+offset+GetOpTemplate(a.irom[offset])->size,"static skip size",a.pc);
    }
  }
  // A changed image cannot execute old bodies, even at a previously covered PC.
  seed(a,0,1);a.iram[0]=4;
  {
    Aot::Engine strict(left,catalog,true);
    const auto count=a.GetStepCounter();strict.RunCycles(1);
    require(strict.GetStats().failed&&strict.GetStats().misses==1,"strict miss");
    require(a.GetStepCounter()==count && left.GetInterpreter().InterpretedInstructions()==0,"strict interpreted");
  }
  {
    Aot::Engine development(left,catalog,false);
    development.RunCycles(1);
    require(development.GetStats().misses==1 && left.GetInterpreter().InterpretedInstructions()==1,"development fallback");
    a.iram[0]=0;development.BindIRAM();a.pc=0;development.RunCycles(1);
    require(development.GetStats().native==1 && left.GetInterpreter().InterpretedInstructions()==1,"rebind native");
  }
  // Hashes are only a fast filter: full-word equality remains mandatory.
  {
    auto corrupt=catalog.images[1];u16 bad[DSP_IRAM_SIZE]{};bad[17]=1;corrupt.words=bad;
    Aot::Engine collision(left,{&corrupt,1},true);a.pc=0;collision.RunCycles(1);
    require(collision.GetStats().rejected==1 && collision.GetStats().failed,"collision rejection");
  }
  left.Shutdown();right.Shutdown();
  std::puts("DSP AOT: 756 opcode/extension cases, budgets, exceptions, strict/development misses and image rebinding passed");
}
