// What CTrackCar::ContactSide, LaneSide and CCarGroup's track functions of the game's text call, for
// test_car_contact.cpp, which includes this twice (once a namespace; no include guard). The curve keeps its selected
// segment as CLinearCurve does, and ignores a segment at or past its last key.

struct D3DVECTOR { float x, y, z; };
struct D3DVECTOR4 { float x, y, z, w; };

struct CarTrack {
    UINT entryCount;
    UINT length;
};

struct CarTrackPoint {
    UINT distance;
    D3DVECTOR position;
};

struct ICurve {
    const D3DVECTOR * keys;       // entryCount of them, with room before and after
    int last;
    const D3DVECTOR * key0;
    void SelectSegment(int segment) {
        if (last <= segment) return;
        key0 = keys + segment;
    }
    void InterpolateSegment(float * out, float t) {
        out[0] = key0[0].x + (key0[1].x - key0[0].x) * t;
        out[1] = key0[0].y + (key0[1].y - key0[0].y) * t;
        out[2] = key0[0].z + (key0[1].z - key0[0].z) * t;
    }
};

// the matrix stack, rotations about Y alone: the current matrix is one angle
static int g_stack[8];
static int g_depth;
static unsigned long g_points, g_sides;
static void PushMatrix() { g_stack[g_depth + 1] = g_stack[g_depth]; g_depth++; }
static void PopMatrix() { g_depth--; }
static void IdentityMatrix() { g_stack[g_depth] = 0; }
static void RotateY(int angle) { g_stack[g_depth] += angle; }
static void TransformVertex(float * out, float * v) {
    const float turn = (float)(g_stack[g_depth] & 0xFFFF) * (6.2831853f / 65536.0f);
    const float c = std::cos(turn), s = std::sin(turn);
    const float x = v[0], z = v[2];
    out[0] = x * c + z * s;
    out[1] = v[1];
    out[2] = z * c - x * s;
}

static inline int rint(float value) { return (int)__builtin_lrintf(value); }

struct CTrackCar;
struct CActBase {};

struct CCarGroup : CActBase {
    CarTrack * tracks[2];
    CarTrackPoint * points[2];
    ICurve * curves[2];
    int FindTrackSegment(CarTrackPoint * table, float distance, UINT first, UINT last);
    void PointOnTrack(int lane, float distance, D3DVECTOR * out);
    void PointOnTrackAt_MAYBE(int lane, float distance, D3DVECTOR * out);
};

struct ColliderResult {
    int otherType;
    D3DVECTOR normal;
    ColliderResult * next;
};

struct CarSpec { UINT flags; };

struct CTrackCar : CActBase {
    CActBase * parent;
    CarSpec spec;
    int lane;
    float distance;
    float lookAhead;
    int angles[3];
    D3DVECTOR velocity;
    CActBase * getParentAction() { return parent; }
    int LaneSide();
    UINT ContactSide(ColliderResult ** results);
};
