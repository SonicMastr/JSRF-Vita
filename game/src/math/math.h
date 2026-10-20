#pragma once
// The game's math library (spec M10 §4): the functions at 0x0014B7A0-0x0014CDB0, around the RNG. Vectors are
// game::Vector3 (three packed floats). Most functions are __fastcall: ECX and EDX carry the first two pointer or
// integer parameters (an output first), and floats go on the stack; each declaration names the convention.
//
// Many functions leave their result in a game global before returning it: 0x00264BB4 for most (the float or integer
// result, then FLD of it for a float), 0x00264B80 for the geometry ones. The decompiled functions store it there too,
// because A/B compares the globals (spec M10-D6).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::math {

constexpr xmem::GuestAddr kResult = 0x00264BB4;           // the result dword most functions store, then return
constexpr xmem::GuestAddr kGeometryResult = 0x00264B80;   // the same for the plane and triangle functions
constexpr xmem::GuestAddr kAngleTable = 0x00264BA4;       // the address of the 4,096 (sin, cos) pairs
constexpr xmem::GuestAddr kTableExtra = 0x00264BD4;       // a dword 0x0014CAA0 clears and 0x0014CAF0 saves

// --- Vectors (Task 4) ---
void add(Vector3* out, const Vector3* a, const Vector3* b);           // 0x0014C300, fastcall: a + b
void add_in_place(Vector3* a, const Vector3* b);                      // 0x0014C340, fastcall: a += b
void scale(Vector3* out, const Vector3* v, float s);                  // 0x0014C370, fastcall: v * s
void cross(Vector3* out, const Vector3* a, const Vector3* b);         // 0x0014C3B0, fastcall: a x b
void normalize(Vector3* out, const Vector3* v);                       // 0x0014C410, fastcall (rsqrt estimate)
float normalize_and_length(Vector3* out, const Vector3* v);           // 0x0014C460, fastcall: returns |v|
void subtract(Vector3* out, const Vector3* a, const Vector3* b);      // 0x0014C4C0, fastcall: a - b
void subtract_in_place(Vector3* a, const Vector3* b);                 // 0x0014C500, fastcall: a -= b
float distance(const Vector3* a, const Vector3* b);                   // 0x0014C530, fastcall
float distance_squared(const Vector3* a, const Vector3* b);           // 0x0014C580, fastcall
void normalize_to(Vector3* out, const Vector3* v, float length);      // 0x0014C5C0, fastcall (rsqrt estimate)
float length(const Vector3* v);                                       // 0x0014C6B0, fastcall
float length_squared(const Vector3* v);                               // 0x0014C6F0, fastcall
void add_scaled_in_place(Vector3* a, const Vector3* v, float s);      // 0x0014C730, fastcall: a += v * s
double dot(const Vector3* a, const Vector3* b);                       // 0x0014C800, fastcall: x87, unrounded
void lerp(Vector3* out, const Vector3* a, const Vector3* b, float t);  // 0x0014C8B0, fastcall: (b - a) * t + a
float horizontal_distance(const Vector3* a, const Vector3* b);        // 0x0014CB60, fastcall: in x and z
float horizontal_distance_squared(const Vector3* a, const Vector3* b);   // 0x0014CBA0, fastcall
void rotate_y(Vector3* out, const Vector3* v, int32_t angle);         // 0x0014CCF0, fastcall: about Y, binary angle
void negate(Vector3* out, const Vector3* v);                          // 0x0014CD50, fastcall: sign bits flipped

// --- Scalars and conversions (Task 5) ---
int32_t round_float(float f);                               // 0x0014C690, cdecl: CVTSS2SI
int32_t truncate_float(float f);                            // 0x0014C6A0, cdecl: CVTTSS2SI
float absolute(float f);                                    // 0x0014C7F0, cdecl: FABS
float square_root(float f);                                 // 0x0014C820, cdecl: SQRTSS
float reciprocal(float f);                                  // 0x00186A90, cdecl: RCPSS (spec M10-D1's estimate)
int32_t max_int(int32_t a, int32_t b);                      // 0x0014C840, fastcall: signed
float max_float(float a, float b);                          // 0x0014C850, cdecl: x87 FCOM, FCMOVNE
float min_float(float a, float b);                          // 0x0014C870, cdecl: x87 FCOM, FCMOVE
double lerp_scalar(float a, float b, float t);              // 0x0014C890, cdecl: x87, unrounded
uint32_t lerp_color(uint32_t from, uint32_t to, float t);   // 0x0014CBD0, fastcall: 0x00RRGGBB
int32_t clamp_int(int32_t high, int32_t low, int32_t value);     // 0x0014CC60, fastcall: signed
uint32_t clamp_uint(uint32_t high, uint32_t low, uint32_t value);   // 0x0014CC80, fastcall: unsigned
float clamp_float(float value, float low, float high);      // 0x0014CCA0, cdecl: MAXSS then MINSS
int32_t scale_to_int(float f);                              // 0x0014CCD0, cdecl: f * [0x001E0EC4], CVTSS2SI
float hypotenuse(float x, float y);                         // 0x0014CD80, cdecl: sqrt(x*x + y*y)

// --- Angles (Task 6) ---

// The 12 bytes 0x0014CAF0 fills in at 0x00264BA8 and 0x0014CB20 reads back.
struct AngleTableState {
    uint32_t tag;              // 0x00000200: byte 1 is the version (2), bytes 2-3 must be 0
    xmem::GuestAddr table;     // the value of 0x00264BA4
    uint32_t extra;            // the value of 0x00264BD4
};
static_assert(sizeof(AngleTableState) == 12 && offsetof(AngleTableState, table) == 4, "three dwords");

float sin_of(int32_t angle);                         // 0x0014C620, fastcall (ECX): the table's sine
float cos_of(int32_t angle);                         // 0x0014C640, fastcall (ECX): the table's cosine
float tan_of(int32_t angle);                         // 0x0014C660, fastcall (ECX): sin * rcp estimate of cos
int32_t asin_to_angle(float x);                      // 0x0014C770, cdecl: x87 FPATAN, binary angle
int32_t acos_to_angle(float x);                      // 0x0014C7A0, cdecl
int32_t atan2_angle(float y, float x);               // 0x0014C7D0, cdecl
AngleTableState* save_angle_table();                 // 0x0014CAF0, cdecl: returns 0x00264BA8 (EAX)
uint32_t restore_angle_table(const AngleTableState* saved);   // 0x0014CB20, stdcall: an HRESULT (EAX)

// --- The angle table (spec M11 §4 item 10) ---
uint32_t build_angle_table();    // 0x0014C910, cdecl: VirtualAlloc, 4,096 FSINCOS pairs; S_OK or E_OUTOFMEMORY
uint32_t create_angle_table();   // 0x0014CAA0, cdecl: builds it, then clears the result dwords
uint32_t free_angle_table();     // 0x0014CAD0, cdecl: VirtualFree; returns its BOOL (EAX)

// --- Planes, triangles, segments and spheres (Task 7) ---

// 16 bytes: a centre and a radius (0x0014B7A0).
struct Sphere {
    Vector3 center;
    float radius;
};
static_assert(sizeof(Sphere) == 16 && offsetof(Sphere, radius) == 12, "four floats");

// A segment or a line: its start, its unit direction at +0x10, and (for a segment) its end at +0x20. The dwords at
// +0x0C and +0x1C are never touched.
struct Segment {
    Vector3 start;
    uint32_t unused0;
    Vector3 direction;
    uint32_t unused1;
    Vector3 end;
};
static_assert(offsetof(Segment, direction) == 0x10 && offsetof(Segment, end) == 0x20 && sizeof(Segment) == 0x2C,
              "as 0x0014B910 writes it");

// A triangle and its plane: a corner p0, the plane's distance d = p0 . normal, the unit normal at +0x10, and the
// addresses of the other two corners at +0x20 and +0x24.
struct Triangle {
    Vector3 p0;
    float d;
    Vector3 normal;
    uint32_t unused;
    xmem::GuestAddr vertex1;
    xmem::GuestAddr vertex2;
};
static_assert(offsetof(Triangle, d) == 0x0C && offsetof(Triangle, normal) == 0x10 &&
                  offsetof(Triangle, vertex1) == 0x20 && offsetof(Triangle, vertex2) == 0x24,
              "as 0x0014BD80 and 0x0014BE70 write it");

uint32_t spheres_touch(float* distance_squared, const Sphere* a, const Sphere* b);   // 0x0014B7A0, fastcall
uint32_t between_ends(const Segment* s, const Vector3* p);                          // 0x0014B800, fastcall
float closest_on_line(Vector3* closest, const Vector3* p, const Segment* s);        // 0x0014B860, fastcall
void make_segment(Segment* out, const Vector3* a, const Vector3* b);               // 0x0014B910, cdecl
void make_ray(Segment* out, const Vector3* a, const Vector3* b);                   // 0x0014C1C0, cdecl
uint32_t inside_yz(const Triangle* t, const Vector3* p);                            // 0x0014B9B0, fastcall
uint32_t inside_zx(const Triangle* t, const Vector3* p);                            // 0x0014BAB0, fastcall
uint32_t inside_xy(const Triangle* t, const Vector3* p);                            // 0x0014BBB0, fastcall
uint32_t point_in_triangle(const Triangle* t, const Vector3* p);                    // 0x0014BCB0, fastcall
float distance_to_plane(Vector3* projected, const Vector3* p, const Triangle* plane);   // 0x0014BD00, fastcall
void make_triangle(Triangle* out, const Vector3* p0, const Vector3* p1, const Vector3* p2);   // 0x0014BD80, cdecl
void make_triangle_with_vertices(Triangle* out, const Vector3* p0, const Vector3* p1,
                                 const Vector3* p2);                                // 0x0014BE70, cdecl
float closest_points(Vector3* on_first, Vector3* on_second, const Segment* first,
                     const Segment* second);                                        // 0x0014BE90, cdecl
uint32_t line_meets_plane(Vector3* out, const Segment* line, const Triangle* plane);   // 0x0014C100, fastcall
uint32_t planes_facing(const Triangle* a, const Triangle* b);                       // 0x0014C250, fastcall

}  // namespace game::math
