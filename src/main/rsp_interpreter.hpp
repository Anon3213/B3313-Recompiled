#ifndef A2AE_RSP_INTERPRETER_HPP
#define A2AE_RSP_INTERPRETER_HPP

#include "librecomp/rsp.hpp"

namespace a2ae_rsp {
    // Runs an audio task's microcode from RDRAM, where the game put it from the player's ROM (rsp_interpreter.cpp).
    // An RspUcodeFunc, for get_rsp_microcode. Built with A2AE_RSP_CHECK and run with A2AE_RSP_CHECK=1, it runs
    // RSPRecomp's aspMain_run beside it on copies of RDRAM and DMEM and reports where the two differ.
    RspExitReason run(uint8_t* rdram, uint32_t ucode_addr);
} // namespace a2ae_rsp

#ifdef A2AE_RSP_CHECK
// Notes a DMA of the microcode's, from the interpreter and from RSPRecomp's translation (rsp_check_recompiled.cpp), so
// that the check can compare the two runs' DMAs.
void a2ae_rsp_note_dma(bool write, uint32_t mem, uint32_t dram, uint32_t length);
#endif

#endif
