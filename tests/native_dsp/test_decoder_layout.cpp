// SPDX-License-Identifier: MIT
// Intentionally include the table first, as DSPIntTables.cpp does.
#include "Core/DSP/Interpreter/DSPIntTables.h"
extern "C" unsigned dsp_table_member_size() {
    return sizeof(DSP::Interpreter::InterpreterFunction);
}
extern "C" unsigned dsp_table_entry_size() {
    return sizeof(DSP::Interpreter::DecodedInterpreterOp);
}
