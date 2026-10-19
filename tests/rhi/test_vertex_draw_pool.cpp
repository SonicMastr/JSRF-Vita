// The VertexDrawData pool (spec M18-D4a item 1, plan Task T2a.1): the same draws as VertexDrawData::create_deferred,
// from slots reserved when the pool was made, given back by whichever thread lets go of a draw last.
#include <doctest/doctest.h>
#include <rhi/vertex_draw_pool.h>
#include <rhi/vertex_payload.h>

#include <atomic>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>
#include <vector>

namespace {

// One MAD of v3 by c[-37] (constant slot 59): a program that binds one constant row (the small class). With
// `relative` it addresses the constants relatively and binds all 192 rows (the full class).
std::shared_ptr<const rhi::VertexProgramSnapshot> program(bool relative, bool bounded = false) {
    xshader::Instruction ins;
    ins.mac = xshader::MacOp::Mad;
    ins.a.type = xshader::RegType::Input;
    ins.b.type = ins.c.type = xshader::RegType::Constant;
    ins.input_index = 3;
    ins.constant_index = -37;
    ins.output = xshader::Output::Pos;
    ins.output_mask = 15;
    ins.final = true;
    ins.relative = relative;
    xshader::VertexGlslLimits limits;
    limits.constants = 192;
    limits.relative_constants = true;
    if (bounded) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create(xshader::Program{{ins}}, limits, reason);
    REQUIRE_MESSAGE(bool(snapshot), reason);
    return snapshot;
}

rhi::VertexConstantRegisters registers() {
    rhi::VertexConstantRegisters r;
    for (size_t row = 0; row < 192; ++row) {
        const float values[4] = {float(row), float(row) + 0.25f, -float(row), 1.0f / float(row + 1)};
        REQUIRE(r.write(row, values, 1));
    }
    return r;
}

std::shared_ptr<const rhi::VertexDrawData> pooled(rhi::VertexDrawDataPool& pool,
                                                  const std::shared_ptr<const rhi::VertexProgramSnapshot>& shader,
                                                  const rhi::VertexConstantRegisters& constants) {
    std::string reason;
    auto data = pool.create_deferred(shader, constants, 640, 480, 16777215, reason, 7);
    REQUIRE_MESSAGE(bool(data), reason);
    return data;
}

// Every value a renderer or a frame record reads, compared field by field.
void check_same(const rhi::VertexDrawData& a, const rhi::VertexDrawData& b) {
    CHECK(&a.shader() == &b.shader());
    CHECK(a.width() == b.width());
    CHECK(a.height() == b.height());
    CHECK(a.depth_scale() == b.depth_scale());
    CHECK(a.constant_generation() == b.constant_generation());
    CHECK(a.lowering_pending() == b.lowering_pending());
    CHECK(&a.lowering() == &b.lowering());
    REQUIRE(a.constants().size() == b.constants().size());
    CHECK(a.constants().empty() == b.constants().empty());
    for (size_t i = 0; i < a.constants().size(); ++i)
        CHECK(std::memcmp(a.constants()[i].data(), b.constants()[i].data(), 16) == 0);
}

}  // namespace

TEST_CASE("M18-D4a: a pooled draw holds the values create_deferred gives, in both classes") {
    rhi::VertexDrawDataPool pool({4, 4});
    const rhi::VertexConstantRegisters constants = registers();
    for (const bool relative : {false, true}) {
        for (const bool bounded : {false, true}) {
            INFO("relative " << relative << ", bounded " << bounded);
            const auto shader = program(relative, bounded);
            std::string reason;
            const auto heap = rhi::VertexDrawData::create_deferred(shader, constants, 640, 480, 16777215, reason, 7);
            REQUIRE(bool(heap));
            const auto from_pool = pooled(pool, shader, constants);
            check_same(*heap, *from_pool);
            CHECK(from_pool->constants().size() == (relative ? 192u : 1u));
            // The rows are the registers' bound rows: c[-37] is slot 59.
            const size_t first = relative ? 0 : 59;
            CHECK(std::memcmp(from_pool->constants().front().data(), constants[first], 16) == 0);
            // A ConstantRows reads like the vector it replaced.
            size_t counted = 0;
            for (const auto& row : from_pool->constants()) counted += row.size();
            CHECK(counted == 4 * from_pool->constants().size());
            CHECK(from_pool->constants().data() + from_pool->constants().size() == from_pool->constants().end());
        }
    }
    CHECK(pool.stats().heap_fallbacks == 0);
}

TEST_CASE("M18-D4a: the pool refuses what create_deferred refuses, with its reasons") {
    rhi::VertexDrawDataPool pool({1, 1});
    const rhi::VertexConstantRegisters constants = registers();
    std::string reason;
    CHECK_FALSE(bool(pool.create_deferred(nullptr, constants, 640, 480, 1, reason)));
    CHECK(reason == "vertex snapshot has no program");
    CHECK_FALSE(bool(pool.create_deferred(program(false), constants, 0, 480, 1, reason)));
    CHECK(reason == "vertex snapshot has invalid target dimensions");
    CHECK_FALSE(rhi::VertexDrawData::valid_target(640, 480, std::numeric_limits<float>::infinity()));
    CHECK(rhi::VertexDrawData::valid_target(640, 480, 1));
    CHECK(pool.stats().in_use[0] == 0);
}

TEST_CASE("M18-D4a: the last owner gives a slot back; an exhausted class falls back to the heap and counts it") {
    rhi::VertexDrawDataPool pool({2, 1});
    const rhi::VertexConstantRegisters constants = registers();
    const auto small = program(false), full = program(true);
    auto a = pooled(pool, small, constants);
    auto b = pooled(pool, small, constants);
    auto copy = a;   // a second owner of the first draw
    CHECK(pool.stats().in_use[0] == 2);
    CHECK(pool.stats().peak[0] == 2);
    auto c = pooled(pool, small, constants);   // no free small slot: the heap
    CHECK(pool.stats().heap_fallbacks == 1);
    a.reset();
    CHECK(pool.stats().in_use[0] == 2);   // `copy` still holds it
    copy.reset();
    CHECK(pool.stats().in_use[0] == 1);
    CHECK(pool.stats().peak[0] == 2);     // the peak stays
    auto d = pooled(pool, small, constants);   // the returned slot is taken again
    CHECK(pool.stats().heap_fallbacks == 1);
    auto e = pooled(pool, full, constants);
    auto f = pooled(pool, full, constants);   // one full slot only
    CHECK(pool.stats().in_use[1] == 1);
    CHECK(pool.stats().heap_fallbacks == 2);
    b.reset(); c.reset(); d.reset(); e.reset(); f.reset();
    CHECK(pool.stats().in_use[0] == 0);
    CHECK(pool.stats().in_use[1] == 0);
    // A pool with no slots makes every draw on the heap, as before.
    rhi::VertexDrawDataPool none({0, 0});
    CHECK(pooled(none, small, constants)->constants().size() == 1);
    CHECK(none.stats().heap_fallbacks == 1);
}

TEST_CASE("M18-D4a: one maker and three releasing threads, 100000 draws, end with every slot free") {
    constexpr size_t kSlots = 512;
    constexpr size_t kOutstanding = 256;   // fewer than the slots, so the maker never runs out
    rhi::VertexDrawDataPool pool({kSlots, kSlots});
    const rhi::VertexConstantRegisters constants = registers();
    const auto small = program(false), full = program(true);
    std::mutex lock;
    std::deque<std::shared_ptr<const rhi::VertexDrawData>> handed;
    std::atomic<size_t> outstanding{0};
    std::atomic<bool> done{false};
    std::atomic<size_t> wrong{0};
    std::vector<std::thread> releasers;
    for (int t = 0; t < 3; ++t) {
        releasers.emplace_back([&] {
            for (;;) {
                std::shared_ptr<const rhi::VertexDrawData> draw;
                {
                    std::lock_guard<std::mutex> guard(lock);
                    if (!handed.empty()) {
                        draw = std::move(handed.front());
                        handed.pop_front();
                    }
                }
                if (!draw) {
                    if (done.load()) return;
                    std::this_thread::yield();
                    continue;
                }
                // A slot handed back while another draw still used it would show up as rows overwritten here.
                const size_t rows = draw->constants().size();
                const float expected = rows == 192 ? 0.0f : 59.0f;
                if (draw->constants()[0][0] != expected || draw->constant_generation() != 7) wrong.fetch_add(1);
                draw.reset();   // the last owner: the slot goes back from this thread
                outstanding.fetch_sub(1);
            }
        });
    }
    for (int i = 0; i < 100000; ++i) {
        while (outstanding.load() >= kOutstanding) std::this_thread::yield();
        auto draw = pooled(pool, (i % 3) ? small : full, constants);
        outstanding.fetch_add(1);
        std::lock_guard<std::mutex> guard(lock);
        handed.push_back(std::move(draw));
    }
    done = true;
    for (std::thread& t : releasers) t.join();
    CHECK(wrong.load() == 0);
    CHECK(pool.stats().heap_fallbacks == 0);
    CHECK(pool.stats().in_use[0] == 0);
    CHECK(pool.stats().in_use[1] == 0);
    CHECK(pool.stats().peak[0] <= kSlots);
}

TEST_CASE("M18-D4a: a slot holds the control block, the object and its rows, for the heap ledger") {
    CHECK(rhi::VertexDrawDataPool::slot_bytes(false) >= 32 * 16);
    CHECK(rhi::VertexDrawDataPool::slot_bytes(true) >= 192 * 16);
    CHECK(rhi::VertexDrawDataPool::slot_bytes(true) % 16 == 0);
}

TEST_CASE("M18: the constants' bound is decided when the draw is made; the consumer's decision reads it") {
    // A bounded program: resolve_lowering_proved(true) picks the bounded lowering exactly when every bound constant
    // passes xshader's magnitude bound, as before; the rows are checked once, by the maker, for a heap and a pooled draw.
    rhi::VertexDrawDataPool pool({4, 4});
    const auto shader = program(false, true);
    REQUIRE(shader->bounded_lowering());
    for (const bool huge : {false, true}) {
        INFO("constant out of bound: " << huge);
        rhi::VertexConstantRegisters constants = registers();
        if (huge) {
            const float big[4] = {std::numeric_limits<float>::max(), 0, 0, 0};   // slot 59 is c[-37], the bound row
            REQUIRE(constants.write(59, big, 1));
        }
        std::string reason;
        const auto heap = rhi::VertexDrawData::create_deferred(shader, constants, 640, 480, 16777215, reason, 7);
        REQUIRE(bool(heap));
        const auto from_pool = pooled(pool, shader, constants);
        for (const auto& draw : {heap, from_pool}) {
            REQUIRE(draw->lowering_pending());
            const xshader::VertexGlsl& chosen = draw->resolve_lowering_proved(true);
            CHECK(&chosen == (huge ? &shader->lowered() : shader->bounded_lowering()));
        }
        // An unbounded vertex verdict keeps the strict lowering whatever the constants.
        const auto again = pooled(pool, shader, constants);
        CHECK(&again->resolve_lowering_proved(false) == &shader->lowered());
    }
}
