// RSPRecomp's translation of the vanilla ROM's aspMain (RecompiledFuncs/aspMain_rsp.cpp, from aspMain.us.toml), built
// into the checking program alone (CMake A2AE_RSP_CHECK; NOTES.md, "Running the audio microcode from the ROM"), as it
// is but for its DMAs, which go through the same functions after being noted for the check (rsp_interpreter.cpp).

#include "librecomp/rsp.hpp"

void a2ae_rsp_note_dma(bool write, uint32_t mem, uint32_t dram, uint32_t length);

#undef DO_DMA_READ
#undef DO_DMA_WRITE
#define DO_DMA_READ(rd_len) \
    (a2ae_rsp_note_dma(false, dma_mem_address, dma_dram_address, (rd_len)), \
        dma_rdram_to_dmem(rdram, dma_mem_address, dma_dram_address, (rd_len)))
#define DO_DMA_WRITE(wr_len) \
    (a2ae_rsp_note_dma(true, dma_mem_address, dma_dram_address, (wr_len)), \
        dma_dmem_to_rdram(rdram, dma_mem_address, dma_dram_address, (wr_len)))

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-braces"
#pragma clang diagnostic ignored "-Wbitwise-op-parentheses"
#pragma clang diagnostic ignored "-Wshift-op-parentheses"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-label"
#include "../../RecompiledFuncs/aspMain_rsp.cpp"
#pragma clang diagnostic pop
