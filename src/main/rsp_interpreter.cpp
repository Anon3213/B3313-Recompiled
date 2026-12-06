// The RSP's audio microcode, run from RDRAM, where the game loaded it from the player's ROM, in place of RSPRecomp's
// translation of the vanilla ROM's aspMain compiled into the program. It is an interpreter of this project's own: each
// instruction is decoded by hand when the microcode is loaded and does what RSPRecomp's output does for it (N64Recomp's
// RSPRecomp/src/rsp_recomp.cpp: the same scalar arithmetic, DMEM access, DMA and SP registers, delay slots and end of a
// task), and the vector unit is librecomp's own (rsp_vu_impl.hpp, the same functions the recompiled microcode calls),
// so the two give the same bytes. Built with A2AE_RSP_CHECK and run with A2AE_RSP_CHECK=1, every audio task is run both
// ways on copies of RDRAM and DMEM and the first byte that differs is reported, with the instruction that last wrote
// it.

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "librecomp/rsp.hpp"
// librecomp's vector unit, as the recompiled microcode includes it; its warnings are lib/'s.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-braces"
#pragma clang diagnostic ignored "-Wbitwise-op-parentheses"
#pragma clang diagnostic ignored "-Wshift-op-parentheses"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#include "librecomp/rsp_vu_impl.hpp"
#pragma clang diagnostic pop
#include "rsp_interpreter.hpp"

#ifdef A2AE_RSP_CHECK
// After the runtime's headers, as in live_recomp.cpp (Windows.h and rabbitizer both define CONST).
#include "rabbitizer.hpp"

// RSPRecomp's translation of aspMain (RecompiledFuncs/aspMain_rsp.cpp), built into the checking program alone, through
// rsp_check_recompiled.cpp, which has each of its DMAs noted here as the interpreter's are.
extern RspUcodeFunc aspMain_run;
#endif

namespace {

    // IMEM is 4 KB; the microcode is loaded at 0x080 and starts there (0x04001080), after rspboot's 128 bytes.
    constexpr uint32_t imem_size = 0x1000;
    constexpr uint32_t text_start = 0x080;
    constexpr uint32_t imem_words = imem_size / 4;

    // Every operation but the vector unit's. Those from J on have a delay slot.
    // clang-format off: grouped by kind
    enum class Op : uint8_t {
        Invalid,
        Lui, Add, Sub, Addi, And, Andi, Or, Ori, Nor, Xor, Xori,
        Sll, Sllv, Sra, Srav, Srl, Srlv, Slt, Slti, Sltu, Sltiu,
        Lw, Lh, Lhu, Lb, Lbu, Sw, Sh, Sb,
        Break, Mfc0, Mtc0, Cop2,
        J, Jal, Jr, Jalr, Beq, Bne, Bgez, Bgtz, Blez, Bltz, Bgezal, Bltzal,
    };
    // clang-format on

    struct Instr;
    // A vector unit operation, a vector load or store, or a move to or from the vector unit, with its element fixed.
    using Cop2Fn = void (*)(RSP& rsp, uint32_t* gpr, const Instr& in);

    struct Instr {
        Op op;
        uint8_t rs, rt, rd, sa;
        uint8_t vd, vs, vt, e, de;
        int8_t imm7;     // a vector load's or store's offset, sign-extended from 7 bits
        uint32_t simm;   // the 16-bit immediate sign-extended
        uint32_t uimm;   // and zero-extended
        uint32_t target; // a branch's or jump's IMEM offset
        Cop2Fn cop2;
        const char* name;
    };

    // The vector unit's operations, one function for each element as RSPRecomp's output calls each with its element as
    // a template argument.
    template <typename F, size_t... E>
    constexpr std::array<Cop2Fn, 16> by_element(std::index_sequence<E...>) {
        return { { &F::template run<static_cast<uint8_t>(E)>... } };
    }
    template <typename F>
    constexpr std::array<Cop2Fn, 16> element_table = by_element<F>(std::make_index_sequence<16>{});

    // clang-format off: tables laid out by hand
    // The macros make a struct for each operation, whose run calls the operation by its name (NAME##_), which no
    // template can.
    // NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define A2AE_COP2(NAME, CALL) \
        struct NAME##_ { \
            template <uint8_t e> static void run([[maybe_unused]] RSP& rsp, [[maybe_unused]] uint32_t* gpr, \
                [[maybe_unused]] const Instr& in) { CALL; } \
        };
    // vd, vs, vt
#define A2AE_VU(NAME) A2AE_COP2(NAME, rsp.NAME<e>(rsp.vpu.r[in.vd], rsp.vpu.r[in.vs], rsp.vpu.r[in.vt]))
    // vd[de], vt
#define A2AE_VU_DE(NAME) A2AE_COP2(NAME, rsp.NAME<e>(rsp.vpu.r[in.vd], in.de, rsp.vpu.r[in.vt]))
    // vd, the number of vs, vt
#define A2AE_VU_RND(NAME) A2AE_COP2(NAME, rsp.NAME<e>(rsp.vpu.r[in.vd], in.vs, rsp.vpu.r[in.vt]))
    // vt, offset(base)
#define A2AE_LS(NAME) A2AE_COP2(NAME, rsp.NAME<e>(rsp.vpu.r[in.vt], gpr[in.rs], in.imm7))
    // the number of vt, offset(base)
#define A2AE_LS_T(NAME) A2AE_COP2(NAME, rsp.NAME<e>(in.vt, gpr[in.rs], in.imm7))

    A2AE_VU(VMULF) A2AE_VU(VMULU) A2AE_VU_RND(VRNDP) A2AE_VU(VMULQ) A2AE_VU(VMUDL) A2AE_VU(VMUDM) A2AE_VU(VMUDN)
    A2AE_VU(VMUDH) A2AE_VU(VMACF) A2AE_VU(VMACU) A2AE_VU_RND(VRNDN) A2AE_VU(VMADL) A2AE_VU(VMADM) A2AE_VU(VMADN)
    A2AE_VU(VMADH) A2AE_VU(VADD) A2AE_VU(VSUB) A2AE_VU(VABS) A2AE_VU(VADDC) A2AE_VU(VSUBC) A2AE_VU(VLT) A2AE_VU(VEQ)
    A2AE_VU(VNE) A2AE_VU(VGE) A2AE_VU(VCL) A2AE_VU(VCH) A2AE_VU(VCR) A2AE_VU(VMRG) A2AE_VU(VAND) A2AE_VU(VNAND)
    A2AE_VU(VOR) A2AE_VU(VNOR) A2AE_VU(VXOR) A2AE_VU(VNXOR)
    A2AE_VU_DE(VRCP) A2AE_VU_DE(VRCPL) A2AE_VU_DE(VRCPH) A2AE_VU_DE(VMOV) A2AE_VU_DE(VRSQ) A2AE_VU_DE(VRSQL)
    A2AE_VU_DE(VRSQH)
    A2AE_COP2(VSAR, rsp.VSAR<e>(rsp.vpu.r[in.vd], rsp.vpu.r[in.vs]))
    A2AE_COP2(VMACQ, rsp.VMACQ(rsp.vpu.r[in.vd]))
    A2AE_COP2(VNOP, rsp.VNOP())
    A2AE_LS(LBV) A2AE_LS(LSV) A2AE_LS(LLV) A2AE_LS(LDV) A2AE_LS(LQV) A2AE_LS(LRV) A2AE_LS(LPV) A2AE_LS(LUV)
    A2AE_LS(LHV) A2AE_LS(LFV) A2AE_LS(LWV) A2AE_LS_T(LTV)
    A2AE_LS(SBV) A2AE_LS(SSV) A2AE_LS(SLV) A2AE_LS(SDV) A2AE_LS(SQV) A2AE_LS(SRV) A2AE_LS(SPV) A2AE_LS(SUV)
    A2AE_LS(SHV) A2AE_LS(SFV) A2AE_LS(SWV) A2AE_LS_T(STV)
    A2AE_COP2(MFC2, rsp.MFC2<e>(gpr[in.rt], rsp.vpu.r[in.vs]))
    A2AE_COP2(MTC2, rsp.MTC2<e>(gpr[in.rt], rsp.vpu.r[in.vs]))
    A2AE_COP2(CFC2, rsp.CFC2(gpr[in.rt], in.rd))
    A2AE_COP2(CTC2, rsp.CTC2(gpr[in.rt], in.rd))

    // NOLINTEND(cppcoreguidelines-macro-usage)

    struct Cop2Op {
        const char* name;
        const std::array<Cop2Fn, 16>* fns;
    };

#define A2AE_OP(NAME, name) Cop2Op{name, &element_table<NAME##_>}

    // A vector unit operation by its function field.
    const Cop2Op* vector_op(uint32_t funct) {
        static const Cop2Op ops[] = {
            A2AE_OP(VMULF, "vmulf"), A2AE_OP(VMULU, "vmulu"), A2AE_OP(VRNDP, "vrndp"), A2AE_OP(VMULQ, "vmulq"),
            A2AE_OP(VMUDL, "vmudl"), A2AE_OP(VMUDM, "vmudm"), A2AE_OP(VMUDN, "vmudn"), A2AE_OP(VMUDH, "vmudh"),
            A2AE_OP(VMACF, "vmacf"), A2AE_OP(VMACU, "vmacu"), A2AE_OP(VRNDN, "vrndn"), A2AE_OP(VMACQ, "vmacq"),
            A2AE_OP(VMADL, "vmadl"), A2AE_OP(VMADM, "vmadm"), A2AE_OP(VMADN, "vmadn"), A2AE_OP(VMADH, "vmadh"),
            A2AE_OP(VADD, "vadd"), A2AE_OP(VSUB, "vsub"), A2AE_OP(VABS, "vabs"), A2AE_OP(VADDC, "vaddc"),
            A2AE_OP(VSUBC, "vsubc"), A2AE_OP(VSAR, "vsar"),
            A2AE_OP(VLT, "vlt"), A2AE_OP(VEQ, "veq"), A2AE_OP(VNE, "vne"), A2AE_OP(VGE, "vge"), A2AE_OP(VCL, "vcl"),
            A2AE_OP(VCH, "vch"), A2AE_OP(VCR, "vcr"), A2AE_OP(VMRG, "vmrg"), A2AE_OP(VAND, "vand"),
            A2AE_OP(VNAND, "vnand"), A2AE_OP(VOR, "vor"), A2AE_OP(VNOR, "vnor"), A2AE_OP(VXOR, "vxor"),
            A2AE_OP(VNXOR, "vnxor"),
            A2AE_OP(VRCP, "vrcp"), A2AE_OP(VRCPL, "vrcpl"), A2AE_OP(VRCPH, "vrcph"), A2AE_OP(VMOV, "vmov"),
            A2AE_OP(VRSQ, "vrsq"), A2AE_OP(VRSQL, "vrsql"), A2AE_OP(VRSQH, "vrsqh"), A2AE_OP(VNOP, "vnop"),
        };
        // Where each of ops lies in the function field's 64 values; -1 for the values the RSP leaves undefined.
        static const int8_t index[64] = {
            0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, // 0x00
            16, 17, -1, 18, 19, 20, -1, -1, -1, -1, -1, -1, -1, 21, -1, -1, // 0x10
            22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, -1, -1, // 0x20
            36, 37, 38, 39, 40, 41, 42, 43, -1, -1, -1, -1, -1, -1, -1, -1, // 0x30
        };
        return index[funct & 63] < 0 ? nullptr : &ops[index[funct & 63]];
    }

    // The vector loads and stores by their op field (LWC2 and SWC2).
    const Cop2Op* vector_load(uint32_t op) {
        static const Cop2Op ops[] = {
            A2AE_OP(LBV, "lbv"), A2AE_OP(LSV, "lsv"), A2AE_OP(LLV, "llv"), A2AE_OP(LDV, "ldv"), A2AE_OP(LQV, "lqv"),
            A2AE_OP(LRV, "lrv"), A2AE_OP(LPV, "lpv"), A2AE_OP(LUV, "luv"), A2AE_OP(LHV, "lhv"), A2AE_OP(LFV, "lfv"),
            A2AE_OP(LWV, "lwv"), A2AE_OP(LTV, "ltv"),
        };
        return op < std::size(ops) ? &ops[op] : nullptr;
    }

    const Cop2Op* vector_store(uint32_t op) {
        static const Cop2Op ops[] = {
            A2AE_OP(SBV, "sbv"), A2AE_OP(SSV, "ssv"), A2AE_OP(SLV, "slv"), A2AE_OP(SDV, "sdv"), A2AE_OP(SQV, "sqv"),
            A2AE_OP(SRV, "srv"), A2AE_OP(SPV, "spv"), A2AE_OP(SUV, "suv"), A2AE_OP(SHV, "shv"), A2AE_OP(SFV, "sfv"),
            A2AE_OP(SWV, "swv"), A2AE_OP(STV, "stv"),
        };
        return op < std::size(ops) ? &ops[op] : nullptr;
    }
    // clang-format on

    // Decodes the instruction word at IMEM offset pc. What it cannot decode is Invalid, which stops the task as
    // unsupported if it is ever run.
    Instr decode(uint32_t word, uint32_t pc) {
        Instr in{};
        in.op = Op::Invalid;
        in.name = "(invalid)";
        in.rs = (word >> 21) & 31;
        in.rt = (word >> 16) & 31;
        in.rd = (word >> 11) & 31;
        in.sa = (word >> 6) & 31;
        in.vt = in.rt;
        in.vs = in.rd;
        in.vd = in.sa;
        in.de = in.rd & 7;
        in.uimm = word & 0xFFFF;
        in.simm = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(word & 0xFFFF)));
        in.imm7 = static_cast<int8_t>(static_cast<int8_t>((word & 0x7F) << 1) >> 1);
        // As RSPRecomp's branch labels: the target in the RSP's 13-bit address space, here its offset in IMEM.
        in.target = (0x1000 + pc + 4 + (in.simm << 2)) & (imem_size - 4);
        const auto set = [&in](Op op, const char* name) {
            in.op = op;
            in.name = name;
        };
        const auto set_cop2 = [&in](const Cop2Op* op) {
            if (op != nullptr) {
                in.op = Op::Cop2;
                in.name = op->name;
                in.cop2 = (*op->fns)[in.e];
            }
        };
        switch (word >> 26) {
        case 0x00:
            switch (word & 63) {
            case 0x00: set(Op::Sll, word == 0 ? "nop" : "sll"); break;
            case 0x02: set(Op::Srl, "srl"); break;
            case 0x03: set(Op::Sra, "sra"); break;
            case 0x04: set(Op::Sllv, "sllv"); break;
            case 0x06: set(Op::Srlv, "srlv"); break;
            case 0x07: set(Op::Srav, "srav"); break;
            case 0x08: set(Op::Jr, "jr"); break;
            case 0x09: set(Op::Jalr, "jalr"); break;
            case 0x0D: set(Op::Break, "break"); break;
            case 0x20: set(Op::Add, "add"); break;
            case 0x21: set(Op::Add, "addu"); break;
            case 0x22: set(Op::Sub, "sub"); break;
            case 0x23: set(Op::Sub, "subu"); break;
            case 0x24: set(Op::And, "and"); break;
            case 0x25: set(Op::Or, "or"); break;
            case 0x26: set(Op::Xor, "xor"); break;
            case 0x27: set(Op::Nor, "nor"); break;
            case 0x2A: set(Op::Slt, "slt"); break;
            case 0x2B: set(Op::Sltu, "sltu"); break;
            default: break; // Invalid
            }
            break;
        case 0x01:
            switch (in.rt) {
            case 0x00: set(Op::Bltz, "bltz"); break;
            case 0x01: set(Op::Bgez, "bgez"); break;
            case 0x10: set(Op::Bltzal, "bltzal"); break;
            case 0x11: set(Op::Bgezal, "bgezal"); break;
            default: break; // Invalid
            }
            break;
        case 0x02:
            set(Op::J, "j");
            in.target = (word << 2) & (imem_size - 4);
            break;
        case 0x03:
            set(Op::Jal, "jal");
            in.target = (word << 2) & (imem_size - 4);
            break;
        case 0x04: set(Op::Beq, "beq"); break;
        case 0x05: set(Op::Bne, "bne"); break;
        case 0x06: set(Op::Blez, "blez"); break;
        case 0x07: set(Op::Bgtz, "bgtz"); break;
        case 0x08: set(Op::Addi, "addi"); break;
        case 0x09: set(Op::Addi, "addiu"); break;
        case 0x0A: set(Op::Slti, "slti"); break;
        case 0x0B: set(Op::Sltiu, "sltiu"); break;
        case 0x0C: set(Op::Andi, "andi"); break;
        case 0x0D: set(Op::Ori, "ori"); break;
        case 0x0E: set(Op::Xori, "xori"); break;
        case 0x0F: set(Op::Lui, "lui"); break;
        case 0x10:
            if (in.rs == 0x00) {
                set(Op::Mfc0, "mfc0");
            } else if (in.rs == 0x04) {
                set(Op::Mtc0, "mtc0");
            }
            break;
        case 0x12:
            if ((word & (1U << 25)) != 0U) {
                in.e = (word >> 21) & 15;
                set_cop2(vector_op(word & 63));
            } else {
                in.e = (word >> 7) & 15;
                static const Cop2Op mfc2{ "mfc2", &element_table<MFC2_> };
                static const Cop2Op cfc2{ "cfc2", &element_table<CFC2_> };
                static const Cop2Op mtc2{ "mtc2", &element_table<MTC2_> };
                static const Cop2Op ctc2{ "ctc2", &element_table<CTC2_> };
                switch (in.rs) {
                case 0x00: set_cop2(&mfc2); break;
                case 0x02: set_cop2(&cfc2); break;
                case 0x04: set_cop2(&mtc2); break;
                case 0x06: set_cop2(&ctc2); break;
                default: break; // Invalid
                }
            }
            break;
        case 0x20: set(Op::Lb, "lb"); break;
        case 0x21: set(Op::Lh, "lh"); break;
        case 0x23: set(Op::Lw, "lw"); break;
        case 0x24: set(Op::Lbu, "lbu"); break;
        case 0x25: set(Op::Lhu, "lhu"); break;
        case 0x28: set(Op::Sb, "sb"); break;
        case 0x29: set(Op::Sh, "sh"); break;
        case 0x2B: set(Op::Sw, "sw"); break;
        case 0x32:
            in.e = (word >> 7) & 15;
            set_cop2(vector_load(in.rd));
            break;
        case 0x3A:
            in.e = (word >> 7) & 15;
            set_cop2(vector_store(in.rd));
            break;
        default: break; // Invalid
        }
        return in;
    }

    // The microcode as loaded into IMEM, decoded. A task whose IMEM holds the same words as the last reuses it.
    struct Program {
        std::array<uint32_t, imem_words> words{};
        std::array<Instr, imem_words> code{};
        bool decoded = false;
    };

    Program program;

#ifdef A2AE_RSP_CHECK
    void compare_decoder(const Program& loaded, uint32_t index);
    void report_decoder();
#endif

    // Loads IMEM as rspboot does, 0xF80 bytes from the task's ucode to IMEM 0x080 (the game sets the task's ucode_size,
    // which the boot microcode ignores), through the RSP's 24-bit DMA address, and decodes each word that changed since
    // the last task's: what follows the microcode in RDRAM, past its end, changes from task to task.
    const Program& load(const uint8_t* rdram, uint32_t ucode_addr) {
        const uint32_t from = ucode_addr & 0xFFFFF8;
        const bool first = !program.decoded;
        if (first) {
            // Below the microcode lies rspboot, which is never run here.
            for (uint32_t i = 0; i < text_start / 4; i++) {
                program.code[i] = Instr{};
                program.code[i].name = "(rspboot)";
            }
        }
        for (uint32_t i = text_start / 4; i < imem_words; i++) {
            // RDRAM holds each 32-bit word as the host does (MEM_W)
            const uint32_t word = *reinterpret_cast<const uint32_t*>(rdram + from + ((i * 4) - text_start));
            if (first || word != program.words[i]) {
                program.words[i] = word;
                program.code[i] = decode(word, i * 4);
#ifdef A2AE_RSP_CHECK
                compare_decoder(program, i);
#endif
            }
        }
        program.decoded = true;
#ifdef A2AE_RSP_CHECK
        if (first) {
            report_decoder();
        }
#endif
        return program;
    }

    enum class Step : uint8_t { Next, Broke, Unsupported };

#ifdef A2AE_RSP_CHECK
    // The DMAs of a run the check looks into: direction, DMEM and RDRAM addresses and length.
    struct Dma {
        bool write;
        uint32_t mem, dram, length;
        bool operator==(const Dma&) const = default;
    };
    std::vector<Dma>* dma_log = nullptr;
#endif

    struct Cpu {
        uint8_t* rdram;
        uint32_t r[32];
        uint32_t dma_mem_address;
        uint32_t dma_dram_address;
        RSP rsp;

        // Whether a DMA of SP_RD_LEN's or SP_WR_LEN's `length` is one the runtime's DMA copies as the RSP would: to or
        // from DMEM (SP_MEM_ADDR's bit 12 clear; IMEM is decoded once per task, and a DMA into it would not be seen), one
        // row (no count or skip, bits 12 to 31).
        [[nodiscard]] bool plain_dma(uint32_t length) const {
            return (dma_mem_address & 0x1000U) == 0 && (length & 0xFFFFF000U) == 0;
        }

        // Runs one instruction that is not a jump or branch, as RSPRecomp's output does. A jump or branch here is in a
        // delay slot, which RSPRecomp does not support either.
        Step step(const Instr& in) {
            uint32_t* const g = r;
            switch (in.op) {
            case Op::Lui: g[in.rt] = in.uimm << 16; break;
            case Op::Add: g[in.rd] = g[in.rs] + g[in.rt]; break;
            case Op::Sub: g[in.rd] = g[in.rs] - g[in.rt]; break;
            case Op::Addi: g[in.rt] = g[in.rs] + in.simm; break;
            case Op::And: g[in.rd] = g[in.rs] & g[in.rt]; break;
            case Op::Andi: g[in.rt] = g[in.rs] & in.uimm; break;
            case Op::Or: g[in.rd] = g[in.rs] | g[in.rt]; break;
            case Op::Ori: g[in.rt] = g[in.rs] | in.uimm; break;
            case Op::Nor: g[in.rd] = ~(g[in.rs] | g[in.rt]); break;
            case Op::Xor: g[in.rd] = g[in.rs] ^ g[in.rt]; break;
            case Op::Xori: g[in.rt] = g[in.rs] ^ in.uimm; break;
            case Op::Sll: g[in.rd] = g[in.rt] << in.sa; break;
            case Op::Sllv: g[in.rd] = g[in.rt] << (g[in.rs] & 31); break;
            case Op::Sra: g[in.rd] = static_cast<uint32_t>(static_cast<int32_t>(g[in.rt]) >> in.sa); break;
            case Op::Srav: g[in.rd] = static_cast<uint32_t>(static_cast<int32_t>(g[in.rt]) >> (g[in.rs] & 31)); break;
            case Op::Srl: g[in.rd] = g[in.rt] >> in.sa; break;
            case Op::Srlv: g[in.rd] = g[in.rt] >> (g[in.rs] & 31); break;
            case Op::Slt: g[in.rd] = static_cast<int32_t>(g[in.rs]) < static_cast<int32_t>(g[in.rt]) ? 1 : 0; break;
            case Op::Slti: g[in.rt] = static_cast<int32_t>(g[in.rs]) < static_cast<int32_t>(in.simm) ? 1 : 0; break;
            case Op::Sltu: g[in.rd] = g[in.rs] < g[in.rt] ? 1 : 0; break;
            // Compared unsigned with the immediate sign-extended
            case Op::Sltiu: g[in.rt] = g[in.rs] < in.simm ? 1 : 0; break;
            case Op::Lw: g[in.rt] = RSP_MEM_W_LOAD(in.simm, g[in.rs]); break;
            case Op::Lh: g[in.rt] = RSP_MEM_H_LOAD(in.simm, g[in.rs]); break;
            case Op::Lhu: g[in.rt] = RSP_MEM_HU_LOAD(in.simm, g[in.rs]); break;
            case Op::Lb: g[in.rt] = static_cast<uint32_t>(static_cast<int32_t>(RSP_MEM_B(in.simm, g[in.rs]))); break;
            case Op::Lbu: g[in.rt] = RSP_MEM_BU(in.simm, g[in.rs]); break;
            case Op::Sw: RSP_MEM_W_STORE(in.simm, g[in.rs], g[in.rt]); break;
            case Op::Sh: RSP_MEM_H_STORE(in.simm, g[in.rs], g[in.rt]); break;
            case Op::Sb: RSP_MEM_B(in.simm, g[in.rs]) = static_cast<int8_t>(g[in.rt]); break;
            case Op::Break: return Step::Broke;
            case Op::Mfc0:
                switch (in.rd) {
                case 4:  // SP_STATUS: none of its flags set
                case 5:  // SP_DMA_FULL: DMAs end at once
                case 6:  // SP_DMA_BUSY
                case 7:  // SP_SEMAPHORE: always taken
                case 11: // DPC_STATUS
                    g[in.rt] = 0;
                    break;
                default: return Step::Unsupported;
                }
                break;
            case Op::Mtc0:
                switch (in.rd) {
                case 4: // SP_STATUS and SP_SEMAPHORE: ignored, as there is no yielding
                case 7: break;
                case 0: dma_mem_address = g[in.rt]; break;  // SP_MEM_ADDR
                case 1: dma_dram_address = g[in.rt]; break; // SP_DRAM_ADDR
                case 2:                                     // SP_RD_LEN
                    if (!plain_dma(g[in.rt])) {
                        return Step::Unsupported;
                    }
#ifdef A2AE_RSP_CHECK
                    a2ae_rsp_note_dma(false, dma_mem_address, dma_dram_address, g[in.rt]);
#endif
                    dma_rdram_to_dmem(rdram, dma_mem_address, dma_dram_address, g[in.rt]);
                    break;
                case 3: // SP_WR_LEN
                    if (!plain_dma(g[in.rt])) {
                        return Step::Unsupported;
                    }
#ifdef A2AE_RSP_CHECK
                    a2ae_rsp_note_dma(true, dma_mem_address, dma_dram_address, g[in.rt]);
#endif
                    dma_dmem_to_rdram(rdram, dma_mem_address, dma_dram_address, g[in.rt]);
                    break;
                default: return Step::Unsupported;
                }
                break;
            case Op::Cop2: in.cop2(rsp, g, in); break;
            default: return Step::Unsupported;
            }
            g[0] = 0;
            return Step::Next;
        }
    };

    int complaints = 0;

    RspExitReason unsupported(const Program& loaded, uint32_t pc, const char* why) {
        if (complaints < 10) {
            complaints++;
            fprintf(stderr, "audio microcode: %s at IMEM 0x%03X: %08X (%s)\n", why, pc, loaded.words[pc / 4],
                    loaded.code[pc / 4].name);
        }
        return RspExitReason::Unsupported;
    }

    // Does nothing after each instruction; the checking build's ByteWatch notes which instruction changed a byte.
    struct NoWatch {
        void after(uint32_t, uint64_t) {}
    };

    // Decides a jump or branch before its delay slot runs, as RSPRecomp's output does: whether it is taken, and where
    // it goes into `target`. Those that link write the return address.
    bool decide_branch(const Instr& in, uint32_t* g, uint32_t pc, uint32_t& target) {
        bool taken = true;
        target = in.target;
        const uint32_t link = 0x1000 + pc + 8;
        switch (in.op) {
        case Op::J: break;
        case Op::Jal: g[31] = link; break;
        case Op::Jr: target = g[in.rs]; break;
        case Op::Jalr:
            target = g[in.rs];
            g[in.rd] = link;
            break;
        case Op::Beq: taken = g[in.rs] == g[in.rt]; break;
        case Op::Bne: taken = g[in.rs] != g[in.rt]; break;
        case Op::Bgez: taken = static_cast<int32_t>(g[in.rs]) >= 0; break;
        case Op::Bgtz: taken = static_cast<int32_t>(g[in.rs]) > 0; break;
        case Op::Blez: taken = static_cast<int32_t>(g[in.rs]) <= 0; break;
        case Op::Bltz: taken = static_cast<int32_t>(g[in.rs]) < 0; break;
        case Op::Bgezal:
            taken = static_cast<int32_t>(g[in.rs]) >= 0;
            g[31] = link;
            break;
        case Op::Bltzal:
            taken = static_cast<int32_t>(g[in.rs]) < 0;
            g[31] = link;
            break;
        default: break;
        }
        return taken;
    }

    // Runs the loaded microcode from IMEM 0x080 until a break, as RSPRecomp's aspMain_run runs: a fresh set of
    // registers and vector unit for each task with $1 at the OSTask in DMEM (0xFC0), and DMA from and to rdram.
    // Its branches are the ways a task ends (a break, IMEM overrun, an unsupported instruction, a bad jump) and the
    // delay slot, each as RSPRecomp's output has it; the steps themselves are Cpu::step and decide_branch.
    template <typename Watch>
    // NOLINTNEXTLINE(readability-function-cognitive-complexity)
    RspExitReason execute(uint8_t* rdram, const Program& loaded, Watch& watch, uint64_t& executed) {
        Cpu cpu{};
        cpu.rdram = rdram;
        cpu.r[1] = 0xFC0;
        uint32_t* const g = cpu.r;
        const Instr* const code = loaded.code.data();
        uint32_t pc = text_start;
        uint64_t n = 0;
        for (;;) {
            if (pc >= imem_size) {
                executed += n;
                return RspExitReason::ImemOverrun;
            }
            const Instr& in = code[pc / 4];
            n++;
            if (in.op < Op::J) {
                const Step step = cpu.step(in);
                watch.after(pc, n);
                if (step != Step::Next) {
                    executed += n;
                    return step == Step::Broke ? RspExitReason::Broke
                                               : unsupported(loaded, pc, "unsupported instruction");
                }
                pc += 4;
                continue;
            }
            // A jump or branch; a branch not taken goes on to its delay slot as to any instruction.
            uint32_t target = 0;
            const bool taken = decide_branch(in, g, pc, target);
            g[0] = 0;
            watch.after(pc, n);
            if (!taken) {
                pc += 4;
                continue;
            }
            const uint32_t slot_pc = pc + 4;
            if (slot_pc >= imem_size) {
                executed += n;
                return RspExitReason::ImemOverrun;
            }
            n++;
            const Step step = cpu.step(code[slot_pc / 4]);
            watch.after(slot_pc, n);
            if (step != Step::Next) {
                executed += n;
                return step == Step::Broke ? RspExitReason::Broke
                                           : unsupported(loaded, slot_pc, "unsupported instruction in a delay slot");
            }
            if (in.op == Op::Jr || in.op == Op::Jalr) {
                // RSPRecomp's do_indirect_jump: (jump_target | 0x1000) & 0x1FFF, any instruction of IMEM here
                const uint32_t imem = ((target | 0x1000) & 0x1FFF) - 0x1000;
                if (imem & 3) {
                    executed += n;
                    if (complaints < 10) {
                        complaints++;
                        fprintf(stderr, "audio microcode: jump to 0x%08X from IMEM 0x%03X\n", target, pc);
                    }
                    return RspExitReason::UnhandledJumpTarget;
                }
                target = imem;
            }
            pc = target;
        }
    }

    // The interpreter's time, for the log every 5 s: tasks, the time each took to load and run, and instructions run.
    struct Timing {
        uint64_t tasks = 0;
        uint64_t instructions = 0;
        double total_us = 0;
        double longest_us = 0;
        std::chrono::steady_clock::time_point since;
    } timing;

    RspExitReason interpret(uint8_t* rdram, uint32_t ucode_addr) {
        const auto start = std::chrono::steady_clock::now();
        if (timing.tasks == 0 && timing.since == std::chrono::steady_clock::time_point{}) {
            timing.since = start;
        }
        NoWatch watch;
        uint64_t executed = 0;
        const RspExitReason reason = execute(rdram, load(rdram, ucode_addr), watch, executed);
        const auto end = std::chrono::steady_clock::now();
        const double took = std::chrono::duration<double, std::micro>(end - start).count();
        timing.tasks++;
        timing.instructions += executed;
        timing.total_us += took;
        timing.longest_us = std::max(took, timing.longest_us);
        const double seconds = std::chrono::duration<double>(end - timing.since).count();
        if (seconds >= 5) {
            printf("audio microcode interpreter: %" PRIu64 " tasks in %.1f s, %.0f us a task on average, "
                   "longest %.0f us, %" PRIu64 " instructions a task, %.3f of a core\n",
                   timing.tasks, seconds, timing.total_us / static_cast<double>(timing.tasks), timing.longest_us,
                   timing.instructions / timing.tasks, timing.total_us / 1e6 / seconds);
            fflush(stdout);
            timing = Timing{};
            timing.since = end;
        }
        return reason;
    }

#ifdef A2AE_RSP_CHECK

    // rabbitizer's name for an instruction, with the pseudo-instructions it may choose put back, against ours.
    bool names_match(const std::string& theirs, const std::string& ours) {
        if (theirs == ours) {
            return true;
        }
        if (theirs == "nop") {
            return ours == "sll";
        }
        if (theirs == "move") {
            return ours == "or" || ours == "addu" || ours == "add";
        }
        if (theirs == "b" || theirs == "beqz") {
            return ours == "beq";
        }
        if (theirs == "bnez") {
            return ours == "bne";
        }
        if (theirs == "negu") {
            return ours == "subu";
        }
        if (theirs == "not") {
            return ours == "nor";
        }
        if (theirs == "bal") {
            return ours == "bgezal";
        }
        return false;
    }

    // Each word decoded is decoded again with rabbitizer, as RSPRecomp decodes, and the two compared: the instruction,
    // the vector registers, the element and offset, and a branch's target. Words past the microcode's end are whatever
    // followed it in RDRAM.
    struct DecoderTotals {
        uint64_t compared = 0;
        uint64_t differ = 0;
        uint64_t left_out = 0;       // words rabbitizer calls invalid
        uint32_t lowest = imem_size; // the lowest IMEM offset where the two differed
    } decoder;

    void compare_decoder(const Program& loaded, uint32_t index) {
        using Operand = rabbitizer::OperandType;
        const uint32_t pc = index * 4;
        const Instr& in = loaded.code[index];
        const rabbitizer::InstructionRsp theirs(loaded.words[index], 0x1000 + pc);
        const std::string name = theirs.getOpcodeName();
        std::string why;
        if (!theirs.isValid()) {
            // rabbitizer refuses an instruction whose unused fields aren't zero, which the RSP ignores (and ours, as
            // RSPRecomp never sees such a word: it is past the microcode's code, whatever followed it in RDRAM)
            decoder.left_out++;
            return;
        }
        if (in.op == Op::Invalid) {
            why = "valid";
        } else if (!names_match(name, in.name)) {
            why = "name";
        } else if (in.op == Op::Cop2) {
            int element = -1;
            if (theirs.hasOperand(Operand::rsp_vt_elementhigh)) {
                element = theirs.GetRsp_elementhigh();
            } else if (theirs.hasOperand(Operand::rsp_vt_elementlow) || theirs.hasOperand(Operand::rsp_vs_index)) {
                element = theirs.GetRsp_elementlow();
            }
            if (element >= 0 && std::cmp_not_equal(element, in.e)) {
                why = "element";
            }
            if (static_cast<int>(theirs.GetRsp_vd()) != in.vd || static_cast<int>(theirs.GetRsp_vs()) != in.vs ||
                static_cast<int>(theirs.GetRsp_vt()) != in.vt) {
                why = "vector register";
            }
            if ((theirs.GetRsp_de() & 7) != in.de) {
                why = "de";
            }
            if (static_cast<int8_t>(static_cast<int8_t>(theirs.Get_immediate() << 1) >> 1) != in.imm7) {
                why = "offset";
            }
        } else if ((theirs.isBranch() || theirs.isJumpWithAddress()) &&
                   ((theirs.getBranchVramGeneric() & (imem_size - 4)) != in.target)) {
            why = "target";
        }

        decoder.compared++;
        if (!why.empty()) {
            decoder.differ++;
            decoder.lowest = std::min(pc, decoder.lowest);
            if (decoder.differ <= 8) {
                printf("rsp check: decoder: IMEM 0x%03X %08X: ours %s, rabbitizer %s (%s)\n", pc, loaded.words[index],
                       in.name, theirs.disassemble(0).c_str(), why.c_str());
            }
        }
    }

    void report_decoder() {
        printf("rsp check: decoder: %" PRIu64 " words compared with rabbitizer, %" PRIu64 " differ, the lowest at IMEM "
               "0x%03X; %" PRIu64 " left out as words rabbitizer calls invalid\n",
               decoder.compared, decoder.differ, decoder.lowest, decoder.left_out);
        fflush(stdout);
    }

    constexpr size_t dmem_size = 0x1000; // librecomp's dmem, declared without its size

    // What an RSP DMA can reach: 24 bits of address and one more DMA's 4 KB past them.
    constexpr size_t checked_bytes = 0x1000000 + 0x2000;

    struct Copies {
        std::vector<uint8_t> before = std::vector<uint8_t>(checked_bytes); // RDRAM as the task found it
        std::vector<uint8_t> recompiled = std::vector<uint8_t>(checked_bytes);
        std::vector<uint8_t> interpreted = std::vector<uint8_t>(checked_bytes);
        std::array<uint8_t, dmem_size> dmem_before{}, dmem_recompiled{}, dmem_interpreted{};
        std::vector<uint8_t> data_before, data_recompiled, data_interpreted;
    };

    struct Totals {
        uint64_t tasks = 0;
        uint64_t differed = 0;
        uint64_t reported = 0;
        std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
    } totals;

    // Each range of bytes where a and b differ (ranges less than 8 bytes apart joined), the first 12 of them.
    void print_ranges(const uint8_t* a, const uint8_t* b, size_t size, const char* where, uint32_t base) {
        size_t count = 0;
        size_t shown = 0;
        for (size_t i = 0; i < size;) {
            if (a[i] == b[i]) {
                i++;
                continue;
            }
            size_t end = i;
            while (end < size && (a[end] != b[end] || (end + 8 < size && memcmp(a + end, b + end, 8) != 0))) {
                end++;
            }
            for (size_t k = i; k < end; k++) {
                count += static_cast<size_t>(a[k] != b[k]);
            }
            if (shown++ < 12) {
                printf("rsp check:   %s differs over 0x%08X-0x%08X (by host words)\n", where,
                       base + static_cast<uint32_t>(i), base + static_cast<uint32_t>(end - 1));
            }
            i = end;
        }
        printf("rsp check:   %s: %zu bytes differ in %zu ranges\n", where, count, shown);
    }

    // Notes the last instruction that changed one byte.
    struct ByteWatch {
        const uint8_t* where = nullptr;
        uint8_t last = 0;
        bool changed = false;
        uint32_t pc = 0;
        uint64_t at = 0;
        void after(uint32_t at_pc, uint64_t count) {
            if (*where != last) {
                last = *where;
                changed = true;
                pc = at_pc;
                at = count;
            }
        }
    };

    bool checking() {
        static const bool on = [] {
            const char* value = getenv("A2AE_RSP_CHECK");
            const bool set = value != nullptr && strcmp(value, "1") == 0;
            if (set) {
                printf("rsp check: every audio task runs recompiled and interpreted on copies of RDRAM, DMEM and "
                       "its data, and the two are compared byte for byte\n");
                fflush(stdout);
            }
            return set;
        }();
        return on;
    }

    // Has the compiler take the copy just made as memory it no longer knows the contents of. The game's thread goes on
    // writing RDRAM while a task runs, as it does beside a console's RSP, so the copy must be RDRAM read once. Without
    // this, LLVM turns a later copy of the copy into another read of RDRAM itself (its memcpy forwarding, which a data
    // race allows), as it did when the two copies were taken one after the other: the two ways then ran on RDRAM read
    // at different times, and about every other task "differed" while neither way did anything wrong.
    void taken(const void* copy) {
        // An empty statement that may read the copy and change any memory: what the compiler must assume, not code.
        asm volatile("" : : "r"(copy) : "memory"); // NOLINT(portability-no-assembler)
    }

    // Puts DMEM and the task's data back as they were before the task, and has DMA use the data copy given.
    void restore(const Copies& c, std::vector<uint8_t>& data) {
        memcpy(dmem, c.dmem_before.data(), dmem_size);
        data = c.data_before;
        if (ultramodern::rsp::submitted_data.size != 0) {
            ultramodern::rsp::submitted_data.bytes = data.data();
        }
    }

    // The first DMA in which two runs differ, if any.
    void print_first_dma_difference(const std::vector<Dma>& recompiled, const std::vector<Dma>& interpreted) {
        printf("rsp check:   %zu DMAs recompiled, %zu interpreted\n", recompiled.size(), interpreted.size());
        for (size_t i = 0; i < std::max(recompiled.size(), interpreted.size()); i++) {
            const Dma none{};
            const Dma& a = i < recompiled.size() ? recompiled[i] : none;
            const Dma& b = i < interpreted.size() ? interpreted[i] : none;
            if (!(a == b)) {
                printf("rsp check:   DMA %zu: recompiled %s DMEM 0x%03X RDRAM 0x%06X length 0x%X, "
                       "interpreted %s DMEM 0x%03X RDRAM 0x%06X length 0x%X\n",
                       i, a.write ? "write" : "read", a.mem, a.dram, a.length, b.write ? "write" : "read", b.mem,
                       b.dram, b.length);
                return;
            }
        }
    }

    // The first byte in which two runs differ: in RDRAM, DMEM or the task's data (place names which), and its value in
    // each.
    struct Difference {
        const char* place = nullptr;
        size_t offset = 0;
        uint8_t want = 0;
        uint8_t got = 0;
    };

    // Runs the interpreter again on the copies, watching the byte that differed, and says which instruction last
    // changed it. RDRAM and DMEM hold each word as the host does: the byte at address a is at a ^ 3.
    void report_byte_difference(Copies& c, const Difference& d, RspExitReason recompiled, RspExitReason interpreted) {
        memcpy(c.interpreted.data(), c.before.data(), checked_bytes);
        restore(c, c.data_interpreted);
        const uint8_t* where = c.data_interpreted.data() + d.offset;
        if (strcmp(d.place, "RDRAM") == 0) {
            where = c.interpreted.data() + d.offset;
        } else if (strcmp(d.place, "DMEM") == 0) {
            where = dmem + d.offset;
        }
        ByteWatch watch{ where, *where };
        uint64_t executed = 0;
        execute(c.interpreted.data(), program, watch, executed);
        const uint32_t address =
            static_cast<uint32_t>(d.offset ^ 3) | (strcmp(d.place, "RDRAM") == 0 ? 0x80000000U : 0);
        printf(
            "rsp check: task %" PRIu64 " differs at %s 0x%08X: recompiled %02X, interpreter %02X (ended %d and %d)\n",
            totals.tasks, d.place, address, d.want, d.got, static_cast<int>(recompiled), static_cast<int>(interpreted));
        if (watch.changed) {
            const uint32_t word = program.words[watch.pc / 4];
            const rabbitizer::InstructionRsp instr(word, 0x1000 + watch.pc);
            printf("rsp check:   the interpreter last changed it at IMEM 0x%03X, instruction %" PRIu64 " of %" PRIu64
                   ": %08X %s\n",
                   watch.pc, watch.at, executed, word, instr.disassemble(0).c_str());
        } else {
            printf("rsp check:   the interpreter never changed it (%" PRIu64 " instructions)\n", executed);
        }
    }

    // Runs the task both ways on copies of RDRAM, DMEM and the task's data taken once, compares, and reports the first
    // difference with the instruction that last changed it. Then runs the recompiled microcode on the real RDRAM, so
    // that the game hears the reference.
    RspExitReason run_checked(uint8_t* rdram, uint32_t ucode_addr) {
        static Copies c;
        ultramodern::rsp::SubmittedData& submitted = ultramodern::rsp::submitted_data;
        uint8_t* const submitted_bytes = submitted.bytes;
        memcpy(c.dmem_before.data(), dmem, dmem_size);
        c.data_before.assign(submitted_bytes, submitted_bytes + submitted.size);
        memcpy(c.before.data(), rdram, checked_bytes);
        taken(c.before.data());

        memcpy(c.recompiled.data(), c.before.data(), checked_bytes);
        restore(c, c.data_recompiled);
        std::vector<Dma> dmas_recompiled;
        std::vector<Dma> dmas_interpreted;
        dma_log = &dmas_recompiled;
        const RspExitReason recompiled = aspMain_run(c.recompiled.data(), ucode_addr);
        dma_log = nullptr;
        memcpy(c.dmem_recompiled.data(), dmem, dmem_size);

        memcpy(c.interpreted.data(), c.before.data(), checked_bytes);
        restore(c, c.data_interpreted);
        dma_log = &dmas_interpreted;
        const RspExitReason interpreted = interpret(c.interpreted.data(), ucode_addr);
        dma_log = nullptr;
        memcpy(c.dmem_interpreted.data(), dmem, dmem_size);

        totals.tasks++;
        Difference d{};
        const auto first_difference = [&d](const uint8_t* a, const uint8_t* b, size_t size, const char* where) {
            if (d.place != nullptr || size == 0 || memcmp(a, b, size) == 0) {
                return;
            }
            for (size_t i = 0; i < size; i++) {
                if (a[i] != b[i]) {
                    d = { where, i, a[i], b[i] };
                    return;
                }
            }
        };
        first_difference(c.recompiled.data(), c.interpreted.data(), checked_bytes, "RDRAM");
        first_difference(c.dmem_recompiled.data(), c.dmem_interpreted.data(), dmem_size, "DMEM");
        first_difference(c.data_recompiled.data(), c.data_interpreted.data(), c.data_before.size(), "the task's data");
        if (d.place != nullptr || recompiled != interpreted) {
            totals.differed++;
            if (totals.reported < 20) {
                totals.reported++;
                if (d.place == nullptr) {
                    printf("rsp check: task %" PRIu64 " ended differently: recompiled %d, interpreter %d\n",
                           totals.tasks, static_cast<int>(recompiled), static_cast<int>(interpreted));
                } else {
                    report_byte_difference(c, d, recompiled, interpreted);
                }
                // For the first three, every range that differs and the first DMA that differs (the run watching the
                // byte left the same RDRAM in c.interpreted)
                if (totals.reported <= 3) {
                    print_ranges(c.recompiled.data(), c.interpreted.data(), checked_bytes, "RDRAM", 0x80000000U);
                    print_ranges(c.dmem_recompiled.data(), c.dmem_interpreted.data(), dmem_size, "DMEM", 0);
                    print_first_dma_difference(dmas_recompiled, dmas_interpreted);
                }
                fflush(stdout);
            }
        }
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(now - totals.since).count() >= 5) {
            printf("rsp check: %" PRIu64 " audio tasks compared, %" PRIu64 " differed\n", totals.tasks,
                   totals.differed);
            report_decoder();
            totals.since = now;
        }

        // The task as the game runs it, on the real RDRAM and data
        memcpy(dmem, c.dmem_before.data(), dmem_size);
        submitted.bytes = submitted_bytes;
        return aspMain_run(rdram, ucode_addr);
    }

#endif

} // namespace

#ifdef A2AE_RSP_CHECK
void a2ae_rsp_note_dma(bool write, uint32_t mem, uint32_t dram, uint32_t length) {
    if (dma_log != nullptr) {
        dma_log->push_back({ write, mem, dram, length });
    }
}
#endif

RspExitReason a2ae_rsp::run(uint8_t* rdram, uint32_t ucode_addr) {
#ifdef A2AE_RSP_CHECK
    if (checking()) {
        return run_checked(rdram, ucode_addr);
    }
#endif
    return interpret(rdram, ucode_addr);
}
