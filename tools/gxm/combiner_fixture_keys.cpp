// Synthetic material inputs only; output is private build data.
#include "combiner_cases.h"
#include "gxm/combiner_bank.h"
#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: gxm_combiner_fixture_keys output-directory\n";
        return 2;
    }
    const std::filesystem::path directory(argv[1]);
    std::filesystem::create_directories(directory);
    auto cases = gxm_smoke::combiner_cases();
    cases.push_back(gxm_smoke::base());
    auto eight = gxm_smoke::base();
    eight.config.stage_count = 8;
    for (unsigned i = 1; i < 8; ++i) {
        eight.config.rgb_inputs[i] = eight.config.rgb_inputs[0];
        eight.config.alpha_inputs[i] = eight.config.alpha_inputs[0];
        eight.config.rgb_outputs[i] = eight.config.rgb_outputs[0];
        eight.config.alpha_outputs[i] = eight.config.alpha_outputs[0];
    }
    cases.push_back(eight);
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto draw = gxm_smoke::combiner_draw(cases[i]);
        if (!draw.program.combiners) continue;
        const auto key = rhi::gxm::combiner_key(draw);
        std::ofstream file(directory / ("fixture_" + std::to_string(i) + ".key"), std::ios::binary);
        for (uint32_t word : key) {
            const unsigned char bytes[] = {static_cast<unsigned char>(word),
                static_cast<unsigned char>(word >> 8), static_cast<unsigned char>(word >> 16),
                static_cast<unsigned char>(word >> 24)};
            file.write(reinterpret_cast<const char*>(bytes), 4);
        }
        if (!file) { std::cerr << "cannot write fixture key\n"; return 2; }
    }
    return 0;
}
