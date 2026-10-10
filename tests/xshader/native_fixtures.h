#pragma once
// Hand-assembled synthetic programs, never game microcode (AGENTS rule 3).
#include "instruction_builder.h"
#include "microcode_builder.h"

namespace xshader_test {
inline std::vector<xshader::Program> native_fixtures() {
    using namespace xshader;
    using namespace ops;
    std::vector<Program> cases;
    cases.push_back(Program{{mac_out(MacOp::Mov, Output::Pos, ops::kXYZW, v(0))}});
    for (MacOp op : {MacOp::Mul, MacOp::Add, MacOp::Mad, MacOp::Dp3, MacOp::Dph, MacOp::Dp4, MacOp::Dst,
                     MacOp::Min, MacOp::Max, MacOp::Slt, MacOp::Sge}) {
        cases.push_back(Program{{mac_out(op, Output::Pos, ops::kXYZW, v(0), c(0), r(12))}});
    }
    for (IluOp op : {IluOp::Mov, IluOp::Rcp, IluOp::Rcc, IluOp::Rsq, IluOp::Exp, IluOp::Log, IluOp::Lit})
        cases.push_back(Program{{ilu_out(op, Output::T0, ops::kXYZW, neg(v(0, "wzyx")))}});
    // Old r1 reads in both units; a paired MAC writing r1 is dropped.
    auto paired = mac(MacOp::Mad, 1, ops::kXYZW, r(1, "wzyx"), c(1), r(1));
    paired.ilu = IluOp::Mov; paired.ilu_temp_mask = ops::kXYZW;
    paired.output = Output::D0; paired.output_mask = ops::kXYZW;
    cases.push_back(Program{{mac(MacOp::Mov, 1, ops::kXYZW, v(0)), paired,
                             mac_out(MacOp::Mov, Output::Pos, ops::kXYZW, r(1))}});
    // ARL and paired relative ILU use the old a0 before the new ARL commits.
    auto address = arl(v(0, "xxxx"));
    address.ilu = IluOp::Mov; address.c = c(0); address.relative = true;
    address.output = Output::T1; address.output_mask = kX;
    address.output_from_ilu = true;
    cases.push_back(Program{{arl(v(0, "yyyy")), address,
                            relative(mac_out(MacOp::Mov, Output::Pos, ops::kXYZW, c(0)))}});
    cases.push_back(Program{{mac_out(MacOp::Mov, Output::Pos, kY | kW, neg(v(0, "zxwy"))),
                             ilu_out(IluOp::Mov, Output::Fog, kW, r(12, "yyyy")),
                             mac_out(MacOp::Mov, Output::D1, kX | kZ, r(12)),
                             mac_out(MacOp::Mov, Output::T3, kY, r(12))}});
    Program logo; std::string reason;
    const auto words = vs144_like_program();
    if (!decode(words.data(), words.size(), logo, reason)) return {};
    cases.push_back(std::move(logo));
    return cases;
}
} // namespace xshader_test
