// M16-D8: shared by fixed/generic shaders and embedded into direct materials.
// Native bilinear exceeds the reference bound, so interpolate qualified point
// queries in float. Preserve the independent nondependent point fast path.
float gxm_address(float coordinate, float mode) {
    // SDK texture.h limits native MIRROR to SWIZZLED (not arbitrary/linear).
    // Fold each point coordinate independently, including bilinear border taps.
    return mode == 1.0 ? 1.0 - abs(frac(coordinate * 0.5) * 2.0 - 1.0) : coordinate;
}
float4 gxm_query(sampler2D image_source, float2 uv, float level, float4 addressing) {
    float2 point_uv = float2(gxm_address(uv.x, addressing.x), gxm_address(uv.y, addressing.y));
    return tex2Dlod<float4>(image_source, float4(point_uv, 0.0, level));
}
float4 gxm_level(sampler2D image_source, float2 uv, float2 base_size, float level,
                 float is_linear, float4 addressing) {
    if (is_linear == 0.0) return gxm_query(image_source, uv, level, addressing);
    float2 dimensions = max(floor(base_size * exp2(-level)), float2(1.0));
    float2 position = uv * dimensions - 0.5;
    float2 base = floor(position), weight = position - base;
    float2 first_uv = (base + 0.5) / dimensions, step_uv = 1.0 / dimensions;
    float4 ul = gxm_query(image_source, first_uv, level, addressing);
    float4 ur = gxm_query(image_source, first_uv + float2(step_uv.x, 0.0), level, addressing);
    float4 ll = gxm_query(image_source, first_uv + float2(0.0, step_uv.y), level, addressing);
    float4 lr = gxm_query(image_source, first_uv + step_uv, level, addressing);
    return lerp(lerp(ul, ur, weight.x), lerp(ll, lr, weight.x), weight.y);
}
float4 gxm_sample(sampler2D image_source, float2 uv, float4 sampling,
                  float4 filters, float4 addressing) {
    // filters: min-linear, mag-linear, mip-linear, maximum admitted level.
    // addressing: U mode, V mode, unquantized LOD bias, mipmaps enabled.
    // OpenGL 2.0 sections 3.8.8/3.8.9 specify the RHI min/mag and mip rules.
    float2 dx = ddx(uv * sampling.xy), dy = ddy(uv * sampling.xy);
    float rho_squared = max(dot(dx, dx), dot(dy, dy));
    float lambda = 0.5 * log2(max(rho_squared, 1e-20)) + addressing.z;
    float boundary = filters.y != 0.0 && filters.x == 0.0 && addressing.w != 0.0 ? 0.5 : 0.0;
    // Compare the footprint directly at discrete boundaries. Device sampler
    // v4: a log2 rounding ulp turned an exact half-level tie into the next mip.
    // This is equation 3.27 in squared-footprint space, with no epsilon/fudge.
    if (rho_squared <= exp2(2.0 * (boundary - addressing.z)))
        return gxm_level(image_source, uv, sampling.xy, 0.0, filters.y, addressing);
    float lod = clamp(lambda, 0.0, filters.w);
    if (filters.z == 0.0 || addressing.w == 0.0) {
        // The exact half-level tie selects the lower mip (GL equation 3.27).
        float level = floor(lod);
        if (rho_squared > exp2(2.0 * (level + 0.5 - addressing.z)))
            level = min(level + 1.0, filters.w);
        return gxm_level(image_source, uv, sampling.xy, level, filters.x, addressing);
    }
    float lower = floor(lod), upper = min(lower + 1.0, filters.w);
    float4 first = gxm_level(image_source, uv, sampling.xy, lower, filters.x, addressing);
    if (upper == lower) return first;
    float4 second = gxm_level(image_source, uv, sampling.xy, upper, filters.x, addressing);
    return lerp(first, second, lod - lower);
}
