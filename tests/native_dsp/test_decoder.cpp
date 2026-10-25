// SPDX-License-Identifier: MIT
// Intentionally include the complete class first, as DSPInterpreter.cpp does.
#include "Core/DSP/Interpreter/DSPInterpreter.h"
#include "Core/DSP/Interpreter/DSPIntTables.h"
#include "Core/DSP/DSPTables.h"
#include <cstdio>
#include <cstdlib>
extern "C" unsigned dsp_table_member_size();
extern "C" unsigned dsp_table_entry_size();
static void require(bool value,const char* message) {
    if(!value) {std::fprintf(stderr,"DSP decoder: %s\n",message);std::exit(1);}
}
int main() {
    using namespace DSP;
    require(dsp_table_member_size()==sizeof(Interpreter::InterpreterFunction),"include-order member ABI");
    require(dsp_table_entry_size()==sizeof(Interpreter::DecodedInterpreterOp),"include-order entry ABI");
    InitInstructionTable();Interpreter::InitInstructionTables();Interpreter::FinalizeInstructionTables();
    for(unsigned word=0;word<65536;word++) {
        const auto raw=static_cast<UDSPInstruction>(word);
        const auto& decoded=Interpreter::GetDecodedOp(raw);
        require(decoded.main==Interpreter::GetOp(raw),"main table stride/value");
        const auto extension=GetOpTemplate(raw)->extended ? Interpreter::GetExtOp(raw) : Interpreter::InterpreterFunction{};
        require(decoded.extension==extension,"extension table stride/value");
    }
    std::printf("DSP decoder: identical cross-TU ABI (%u-byte member) and all 65536 entries passed\n",dsp_table_member_size());
}
