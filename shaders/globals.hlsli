struct FrameGlobals {
    float2 viewport_size;
    float2 atlas_size;
    uint base_index;
};

#ifdef __spirv__
[[vk::push_constant]] FrameGlobals globals;
#else
cbuffer Globals : register(b0) {
    FrameGlobals globals;
};
#endif
