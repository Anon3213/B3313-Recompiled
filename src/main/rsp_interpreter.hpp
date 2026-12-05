#ifndef A2AE_RSP_INTERPRETER_HPP
#define A2AE_RSP_INTERPRETER_HPP

#include "librecomp/rsp.hpp"

namespace a2ae_rsp {
    // Runs an audio task's microcode from RDRAM, where the game put it from the player's ROM (rsp_interpreter.cpp,
    // NOTES.md "Running the audio microcode from the ROM"). An RspUcodeFunc, for get_rsp_microcode. Built with
    // A2AE_RSP_CHECK and run with A2AE_RSP_CHECK=1, it runs RSPRecomp's aspMain_run beside it on copies of RDRAM and DMEM
    // and reports where the two differ.
    RspExitReason run(uint8_t* rdram, uint32_t ucode_addr);
}

#endif
