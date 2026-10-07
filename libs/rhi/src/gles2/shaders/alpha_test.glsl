// The alpha test both pixel programs end with (spec M3b section 4.2): GLES2 has no fixed-function alpha test. It compares 0-255
// values, the precision of ALPHAREF, which D3D defines as a byte. Follows fixed.ps.hlsl's passes_alpha_test.

uniform vec4 alpha_test;   // x the CompareFunc (CMP_ALWAYS = the test is off), y ALPHAREF / 255

// HLSL's round() for the values here, which are never negative: GLSL ES 1.00 has no round().
float round_up_half(float x) {
    return floor(x + 0.5);
}

bool passes_alpha_test(float alpha) {
    float value = round_up_half(clamp(alpha, 0.0, 1.0) * 255.0);
    float reference = round_up_half(alpha_test.y * 255.0);
    float function = alpha_test.x;
    bool passes = true;   // CMP_ALWAYS
    if (function == CMP_NEVER) passes = false;
    if (function == CMP_LESS) passes = value < reference;
    if (function == CMP_EQUAL) passes = value == reference;
    if (function == CMP_LESS_EQUAL) passes = value <= reference;
    if (function == CMP_GREATER) passes = value > reference;
    if (function == CMP_NOT_EQUAL) passes = value != reference;
    if (function == CMP_GREATER_EQUAL) passes = value >= reference;
    return passes;
}
