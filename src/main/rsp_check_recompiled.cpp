// RSPRecomp's translation of the vanilla ROM's aspMain (RecompiledFuncs/aspMain_rsp.cpp, from aspMain.us.toml), built
// into the checking program alone (CMake A2AE_RSP_CHECK), as it is but for its DMAs, which go through the same
// functions after being noted for the check (rsp_interpreter.cpp).

#include "librecomp/rsp.hpp"
#include "rsp_interpreter.hpp"

// The translation's own DMA macros, each with the DMA noted first. They must stay macros: the translated code names
// its locals (dma_mem_address, dma_dram_address) and rdram in them.
// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#undef DO_DMA_READ
#undef DO_DMA_WRITE
#define DO_DMA_READ(rd_len)                                                                                            \
    (a2ae_rsp_note_dma(false, dma_mem_address, dma_dram_address, (rd_len)),                                            \
     dma_rdram_to_dmem(rdram, dma_mem_address, dma_dram_address, (rd_len)))
#define DO_DMA_WRITE(wr_len)                                                                                           \
    (a2ae_rsp_note_dma(true, dma_mem_address, dma_dram_address, (wr_len)),                                             \
     dma_dmem_to_rdram(rdram, dma_mem_address, dma_dram_address, (wr_len)))
// NOLINTEND(cppcoreguidelines-macro-usage)

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-braces"
#pragma clang diagnostic ignored "-Wbitwise-op-parentheses"
#pragma clang diagnostic ignored "-Wshift-op-parentheses"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-label"
// The translation is a .cpp file of RSPRecomp's output, compiled here so that the macros above apply to it.
#include "../../RecompiledFuncs/aspMain_rsp.cpp" // NOLINT(bugprone-suspicious-include)
#pragma clang diagnostic pop
