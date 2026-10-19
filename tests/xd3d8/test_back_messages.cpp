// The back's messages to the front (spec M18-D4.1 "Logging", D4.4; plan Task T2.6): warnings once each, in order,
// through the front; full tables drop and count; retired vertex shaders go back to the front, which frees them.
#include <doctest/doctest.h>

#include <xd3d8_back/back_messages.h>

#include <memory>
#include <string>
#include <vector>

#include "../xshader/microcode_builder.h"
#include "d3d_fixture.h"
#include "shaders.h"

using namespace xd3d8;
using detail::BackMessages;

namespace {

std::vector<std::string> drained(BackMessages& messages) {
    std::vector<std::string> lines;
    messages.drain([&lines](const BackMessages::Message& m) {
        switch (m.kind) {
            case BackMessages::Message::Kind::Warn:
                lines.push_back(std::string("warn ") + m.function + " " + std::to_string(m.value) + ": " + m.text);
                break;
            case BackMessages::Message::Kind::Info: lines.push_back(std::string("info ") + m.text); break;
            case BackMessages::Message::Kind::Retire:
                lines.push_back("retire " + std::to_string(m.retired->handle));
                break;
        }
    });
    return lines;
}

const char kSampler[] = "sampler MAGFILTER";
const char kFog[] = "render state FOGENABLE";

}  // namespace

TEST_CASE("M18-D4.1: a repeated warning posts once, and messages reach the front once each, in order") {
    BackMessages messages(64, 16);
    const detail::BackLog log = messages.log();
    log.warn_once(kSampler, 4, "texture filter drawn as LINEAR");
    log.info("d3d recorder: started");
    log.warn_once(kSampler, 4, "texture filter drawn as LINEAR");   // the same pair: nothing
    log.warn_once(kSampler, 5, "texture filter drawn as LINEAR");   // another value: a message
    log.warn_once(kFog, 1, "fog under a pixel shader is not drawn");
    const std::vector<std::string> expected = {"warn sampler MAGFILTER 4: texture filter drawn as LINEAR",
                                               "info d3d recorder: started",
                                               "warn sampler MAGFILTER 5: texture filter drawn as LINEAR",
                                               "warn render state FOGENABLE 1: fog under a pixel shader is not drawn"};
    CHECK(drained(messages) == expected);
    CHECK(drained(messages).empty());   // each once
    log.warn_once(kSampler, 4, "texture filter drawn as LINEAR");   // still remembered after the drain
    CHECK(drained(messages).empty());
    CHECK(messages.drops() == 0);
}

TEST_CASE("M18-D4.1: a full ring or a full once-set drops the message and counts it") {
    {
        BackMessages messages(64, 2);
        for (int i = 0; i < 3; ++i) messages.info("line");
        CHECK(messages.drops() == 1);
        CHECK(drained(messages).size() == 2);
        messages.info("after");   // the drain freed the ring
        CHECK(drained(messages) == std::vector<std::string>{"info after"});
    }
    {
        BackMessages messages(2, 16);
        messages.warn_once(kSampler, 1, "a");
        messages.warn_once(kSampler, 2, "b");
        messages.warn_once(kSampler, 3, "c");   // the set holds two pairs
        CHECK(messages.drops() == 1);
        CHECK(drained(messages).size() == 2);
    }
    {
        // A message longer than a slot is cut, not overrun.
        BackMessages messages(4, 4);
        messages.info(std::string(500, 'x').c_str());
        const std::vector<std::string> lines = drained(messages);
        REQUIRE(lines.size() == 1);
        CHECK(lines[0].size() == std::string("info ").size() + BackMessages::kTextBytes - 1);
    }
}

TEST_CASE("M18-D4.4: a retired shader state goes back to the front in order, and is freed there, never dropped") {
    BackMessages messages(8, 2);
    for (uint32_t handle = 1; handle <= 3; ++handle) {
        auto state = std::make_unique<detail::VertexShaderState>();
        state->handle = handle;
        messages.post_retire(std::move(state));   // the third waits: the ring holds two
    }
    CHECK(messages.drops() == 0);
    CHECK(drained(messages) == std::vector<std::string>{"retire 1", "retire 2"});
    messages.info("next");   // any post moves a waiting state into the ring first
    CHECK(drained(messages) == std::vector<std::string>{"retire 3", "info next"});
}

TEST_CASE("M18-D4.4: DeleteVertexShader retires the shader through the recorder; inline, the back frees it at once") {
    D3dFixture f;
    create_jsrf_device();
    const DWORD declaration[] = {0x20000000, 0x40320000, 0xFFFFFFFF};
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g(declaration, 3), g(program.data(), program.size()), g(&handle), 0) == kS_OK);
    REQUIRE(detail::vertex_shader(handle) != nullptr);
    D3DDevice_DeleteVertexShader(handle);
    CHECK(detail::vertex_shader(handle) == nullptr);   // the handle is gone at once, as today
}
