// The Direct3D recorder's packets through the ring (spec M18-D4.2, plan Task T2.3): every packet type is staged with
// its views copied into its own payload, read back with every field, and its owned objects destroyed once.
#include <doctest/doctest.h>

#include <xd3d8_back/packets.h>

#include <cstring>
#include <memory>
#include <vector>

using namespace xd3d8;
using namespace xd3d8::detail;

namespace {

// Stages `packet`, publishes, and returns the consumer's view of it (the caller releases the ring).
template <typename P>
P& round_trip(PacketRing& ring, P packet) {
    REQUIRE(stage_packet(ring, std::move(packet)));
    ring.publish();
    const PacketHeader* header = ring.peek();
    REQUIRE(header);
    REQUIRE(header->type == uint16_t(P::kType));
    return *static_cast<P*>(PacketRing::body(header));
}

// A view's bytes were copied: equal to the original, at another address, inside the packet's own payload.
void check_staged(const View& staged, const std::vector<uint8_t>& original, const void* body, uint32_t packet_bytes) {
    REQUIRE(staged.size == original.size());
    CHECK(staged.bytes != original.data());
    CHECK(std::memcmp(staged.bytes, original.data(), original.size()) == 0);
    const auto* start = static_cast<const uint8_t*>(body);
    CHECK(staged.bytes >= start);
    CHECK(staged.bytes + staged.size <= start - sizeof(PacketHeader) + packet_bytes);
}

std::vector<uint8_t> bytes(size_t n, uint8_t seed) {
    std::vector<uint8_t> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = uint8_t(seed + i * 3);
    return out;
}

}  // namespace

TEST_CASE("M18-D4.2: a draw packet's vertices and indices are staged into its payload, every field kept") {
    PacketRing ring(1u << 16);
    const std::vector<uint8_t> vertices = bytes(3 * 36, 1), indices = bytes(12, 9);
    VertexShaderState shader;
    DrawPacket p;
    p.program = &shader;
    p.fvf.stride = 36;
    p.fvf.diffuse = 12;
    p.vertex_shader = 0x142;
    p.pipeline.blend_enable = true;
    p.pixel_key.alpha_test = rhi::CompareFunc::Greater;
    p.prim = rhi::Prim::TriangleStrip;
    p.conversion = PrimConversion::FanToTriangles;
    p.stride = 36;
    p.vertex_count = 3;
    p.vertices = View{vertices.data(), uint32_t(vertices.size())};
    p.indexed = true;
    p.indices = View{indices.data(), uint32_t(indices.size())};
    p.index_count = 6;
    p.smallest = 4;
    p.count = 6;
    p.target = ClipTarget{640, 480, 16777215.0f};
    p.gpu = true;
    p.pass_without_depth = true;
    p.binds.bound = 0x5;
    p.binds.feedback_stage = 2;
    p.binds.stages[0] = DrawStage{7, 0, 0};
    p.binds.stages[2] = DrawStage{9, 256, 128};
    const size_t expected_bytes = staged_bytes(p);
    DrawPacket& got = round_trip(ring, p);
    const PacketHeader* header = ring.peek();
    CHECK(header->bytes == expected_bytes);
    CHECK(got.program == &shader);
    CHECK(got.fvf.stride == 36);
    CHECK(got.fvf.diffuse == 12);
    CHECK(got.vertex_shader == 0x142u);
    CHECK(got.pipeline == p.pipeline);
    CHECK(got.pixel_key == p.pixel_key);
    CHECK(got.prim == rhi::Prim::TriangleStrip);
    CHECK(got.conversion == PrimConversion::FanToTriangles);
    CHECK(got.stride == 36);
    CHECK(got.vertex_count == 3);
    check_staged(got.vertices, vertices, &got, header->bytes);
    CHECK(got.indexed);
    check_staged(got.indices, indices, &got, header->bytes);
    CHECK(got.index_count == 6);
    CHECK(got.smallest == 4);
    CHECK(got.count == 6);
    CHECK(got.target.width == 640.0f);
    CHECK(got.target.zscale == 16777215.0f);
    CHECK(got.gpu);
    CHECK(got.pass_without_depth);
    CHECK(got.binds.bound == 0x5);
    CHECK(got.binds.feedback_stage == 2);
    CHECK(got.binds.stages[2].texture == 9u);
    CHECK(got.binds.stages[2].target_width == 256u);
    ring.release();
    CHECK(ring.empty());
}

TEST_CASE("M18-D4.2: snapshot, immediate and vertex-constant packets stage their views") {
    PacketRing ring(1u << 16);
    {
        const std::vector<uint8_t> shadow = bytes(kSnapshotBytes, 5);
        SnapshotPacket p;
        p.generation = 42;
        p.host_inputs = 0x13;
        p.bytes = View{shadow.data(), uint32_t(shadow.size())};
        SnapshotPacket& got = round_trip(ring, p);
        CHECK(got.generation == 42);
        CHECK(got.host_inputs == 0x13u);
        check_staged(got.bytes, shadow, &got, ring.peek()->bytes);
        ring.release();
    }
    {
        std::vector<ImmediateVertex> v(5);
        v[3].position[0] = 99.5f;
        std::vector<uint8_t> raw(reinterpret_cast<const uint8_t*>(v.data()),
                                 reinterpret_cast<const uint8_t*>(v.data()) + v.size() * sizeof(ImmediateVertex));
        ImmediatePacket p;
        p.vertices = View{raw.data(), uint32_t(raw.size())};
        p.vertex_count = 5;
        p.count = 3;
        p.prim = rhi::Prim::TriangleList;
        p.conversion = PrimConversion::QuadListToTriangles;
        ImmediatePacket& got = round_trip(ring, p);
        check_staged(got.vertices, raw, &got, ring.peek()->bytes);
        ImmediateVertex fourth;
        std::memcpy(&fourth, got.vertices.bytes + 3 * sizeof(ImmediateVertex), sizeof fourth);
        CHECK(fourth.position[0] == 99.5f);
        CHECK(got.conversion == PrimConversion::QuadListToTriangles);
        ring.release();
    }
    {
        const std::vector<uint8_t> rows = bytes(3 * 16, 77);
        VertexConstantsPacket p;
        p.first = 59;
        p.count = 3;
        p.rows = View{rows.data(), uint32_t(rows.size())};
        VertexConstantsPacket& got = round_trip(ring, p);
        CHECK(got.first == 59u);
        CHECK(got.count == 3u);
        check_staged(got.rows, rows, &got, ring.peek()->bytes);
        ring.release();
    }
    CHECK(ring.empty());
}

TEST_CASE("M18-D4.2: frame, texture and setter packets keep every value") {
    PacketRing ring(1u << 16);
    OpenFramePacket open;
    open.frame_number = 17;
    CHECK(round_trip(ring, open).frame_number == 17u);
    ring.release();
    BeginPassPacket pass;
    pass.target = rhi::Target{3, 4};
    CHECK(round_trip(ring, pass).target == rhi::Target{3, 4});
    ring.release();
    round_trip(ring, EndPassPacket{});
    ring.release();
    ClearPacket clear;
    clear.op.depth = true;
    clear.op.z = 0.25f;
    CHECK(round_trip(ring, clear).op.z == 0.25f);
    ring.release();
    PresentPacket present;
    present.frame_number = 17;
    CHECK(round_trip(ring, present).frame_number == 17u);
    ring.release();
    TextureCreatePacket create;
    create.id = 5;
    create.desc = rhi::TextureDesc{rhi::TextureFormat::BC1, 64, 32, 3};
    const TextureCreatePacket& got_create = round_trip(ring, create);
    CHECK(got_create.id == 5u);
    CHECK(got_create.desc.height == 32u);
    CHECK(got_create.desc.mip_levels == 3u);
    ring.release();
    TextureDestroyPacket destroy;
    destroy.id = 5;
    CHECK(round_trip(ring, destroy).id == 5u);
    ring.release();
    TransformPacket transform;
    transform.state = 6;
    transform.matrix.m[3][2] = -4.5f;
    const TransformPacket& got_transform = round_trip(ring, transform);
    CHECK(got_transform.state == 6u);
    CHECK(got_transform.matrix.m[3][2] == -4.5f);
    ring.release();
    MaterialPacket material;
    material.material.Power = 2.0f;
    CHECK(round_trip(ring, material).material.Power == 2.0f);
    ring.release();
    LightPacket light;
    light.index = 2;
    light.light.Range = 10.0f;
    CHECK(round_trip(ring, light).light.Range == 10.0f);
    ring.release();
    LightEnablePacket enable;
    enable.index = 2;
    enable.enabled = true;
    CHECK(round_trip(ring, enable).enabled);
    ring.release();
    ViewportPacket viewport;
    viewport.viewport = D3DVIEWPORT8{1, 2, 3, 4, 0.5f, 0.75f};
    CHECK(round_trip(ring, viewport).viewport.MaxZ == 0.75f);
    ring.release();
    DeviceParamsPacket params;
    params.multisample_type = 0x1021;
    CHECK(round_trip(ring, params).multisample_type == 0x1021u);
    ring.release();
    ViewportConstantsPacket constants;
    constants.zscale = 65535.0f;
    CHECK(round_trip(ring, constants).zscale == 65535.0f);
    ring.release();
    CHECK(ring.empty());
    CHECK(ring.produced() == 14);
}

TEST_CASE("M18-D4.2: the owning packets give up what they own exactly once, when the consumer destroys them") {
    PacketRing ring(1u << 16);
    int freed_levels = 0;
    {
        TextureUploadPacket upload;
        upload.id = 8;
        upload.mip = 1;
        upload.pixels = std::shared_ptr<const std::vector<uint8_t>>(new std::vector<uint8_t>(16, 3),
                                                                    [&freed_levels](const std::vector<uint8_t>* p) {
                                                                        ++freed_levels;
                                                                        delete p;
                                                                    });
        TextureUploadPacket& got = round_trip(ring, std::move(upload));
        CHECK(got.id == 8u);
        CHECK(got.mip == 1u);
        REQUIRE(bool(got.pixels));
        CHECK((*got.pixels)[15] == 3);
        CHECK(freed_levels == 0);
        got.~TextureUploadPacket();
        ring.release();
    }
    CHECK(freed_levels == 1);
    {
        auto state = std::make_unique<VertexShaderState>();
        state->handle = 0x1235;
        const VertexShaderState* address = state.get();
        RetirePacket retire;
        retire.state = std::move(state);
        RetirePacket& got = round_trip(ring, std::move(retire));
        REQUIRE(bool(got.state));
        CHECK(got.state.get() == address);
        CHECK(got.state->handle == 0x1235u);
        got.~RetirePacket();   // frees the shader's state
        ring.release();
    }
    CHECK(ring.empty());
}
