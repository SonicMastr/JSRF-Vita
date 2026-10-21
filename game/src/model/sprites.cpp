// The emitter's particle sprites (model.h): the texture coordinates of a particle's quad (0x0005FAF0) and of its two
// triangles (0x0005FC40) for the frame of the atlas the particle is showing. The x87 runs at 53-bit precision (the CRT's
// _controlfp(_PC_53), 0x0017DB1E): a value the original keeps on the x87 stack is a double here, and a dword it stores is a
// float.
#include <cstring>

#include "game/global.h"
#include "model/emitter.h"
#include "model/model.h"

namespace game::model {
namespace {

// Where in the atlas a particle's frame is, and the size of one cell: the prelude both functions share
// (0x0005FAF0..0x0005FB91 and 0x0005FC40..0x0005FCDB).
struct AtlasCell {
    int32_t column;
    int32_t row;
    float step;
};

AtlasCell atlas_cell(const Emitter* self, int32_t particle_index) {
    const Definition& d = self->definition;
    const Particle* particle = self->particles[size_t(particle_index)].get();
    const uint16_t period = particle->frame_period;
    // A period or an atlas size of 0 counts as 1.
    const int32_t divisor = period == 0 ? 1 : int32_t(period);
    const int32_t columns = d.atlas_columns == 0 ? 1 : d.atlas_columns;
    const int32_t rows = d.atlas_rows == 0 ? 1 : d.atlas_rows;
    // FILD columns; FDIVR 1.0; FSTP dword: the cell's size as a float.
    const float step = float(double(global<float>(kOne)) / double(columns));
    const uint8_t start = self->frame_starts[size_t(particle_index)];
    uint8_t frame;
    if (period == 0) {
        frame = start;   // the frame it starts at, for good
    } else {
        // IDIV by the period, then ADD AL: only the low byte of the quotient is used.
        frame = uint8_t(particle->age / divisor + int32_t(start));
        if (d.wrap_frames != 0)
            frame = uint8_t(int32_t(frame) % rows);   // IDIV by the rows; AL = DL
        else if (int32_t(frame) >= rows)
            frame = uint8_t(rows - 1);   // CMP; JL; DEC BL; MOV AL,BL: the last row
    }
    AtlasCell cell;
    cell.row = int32_t(frame) / columns;   // IDIV by the columns: the quotient, then the remainder
    cell.column = int32_t(frame) % columns;
    cell.step = step;
    return cell;
}

void store_float(void* where, float value) {
    std::memcpy(where, &value, 4);
}

}  // namespace

void write_sprite_quad(Emitter* self, int32_t slot, int32_t particle_index) {
    const AtlasCell cell = atlas_cell(self, particle_index);
    const double u = double(cell.column) * double(cell.step);
    const double v = double(cell.row) * double(cell.step);
    // Four 20-byte vertices from the template at 0x001CAFA8 (x, y, z and a colour), with their texture coordinates at +0xC
    // and +0x10 set below.
    uint8_t* quad = xmem::host<uint8_t>(self->quad_vertices) + size_t(slot) * 0x50;
    std::memcpy(quad, xmem::host<uint8_t>(kQuadTemplate), 0x50);
    const float v_float = float(v);                                   // FST [esp+0x10]
    const double u_next = double(cell.step) + u;                      // FLD step; FADD ST(1)
    const float v_next = float(double(v_float) + double(cell.step));   // FLD [esp+0x10]; FADD step; FST
    store_float(quad + 0x00 + 0xC, float(u));
    store_float(quad + 0x00 + 0x10, v_float);
    store_float(quad + 0x14 + 0xC, float(u_next));
    store_float(quad + 0x14 + 0x10, v_float);
    store_float(quad + 0x28 + 0xC, float(u));
    store_float(quad + 0x28 + 0x10, v_next);
    store_float(quad + 0x3C + 0xC, float(u_next));
    store_float(quad + 0x3C + 0x10, v_next);
}

void write_sprite_triangles(Emitter* self, int32_t slot, int32_t particle_index) {
    const AtlasCell cell = atlas_cell(self, particle_index);
    const double u = double(cell.column) * double(cell.step);
    const double v = double(cell.row) * double(cell.step);
    // Six 24-byte vertices, texture coordinates at +0x10 and +0x14; here the V and U sums stay doubles until stored.
    uint8_t* base = xmem::host<uint8_t>(self->triangle_vertices) + size_t(slot) * 0x90;
    const float u_float = float(u), v_float = float(v);
    const float u_next = float(u + double(cell.step));   // FLD ST(2); FADD step
    const float v_next = float(double(cell.step) + v);   // FLD step; FADD ST(1)
    const float corners[6][2] = {{u_float, v_next}, {u_float, v_float}, {u_next, v_float},
                                 {u_float, v_next}, {u_next, v_float}, {u_next, v_next}};
    for (int i = 0; i < 6; ++i) {
        store_float(base + 0x18 * i + 0x10, corners[i][0]);
        store_float(base + 0x18 * i + 0x14, corners[i][1]);
    }
}

}  // namespace game::model
