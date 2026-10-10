#pragma once
// M15-D11: instrument the translation's existing portable bodies without regenerating its code.
namespace game::recomp { struct X87Ops; }
namespace native {
const game::recomp::X87Ops& portable_x87_ops();
}
