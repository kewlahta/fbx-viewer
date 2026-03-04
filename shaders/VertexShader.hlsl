cbuffer SceneConstants : register(b0)
{
    float4x4 world;
    float4x4 view;
    float4x4 proj;
    float3   lightDir;
    float    _pad;
};

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
};

struct PSInput
{
    float4 position    : SV_POSITION;
    float3 worldNormal : NORMAL;
};

PSInput main(VSInput input)
{
    PSInput o;

    float4 worldPos  = mul(float4(input.position, 1.0f), world);
    float4 viewPos   = mul(worldPos, view);
    o.position       = mul(viewPos,  proj);

    // Transform the normal by the world matrix (no non-uniform scale assumed)
    o.worldNormal = normalize(mul(float4(input.normal, 0.0f), world).xyz);

    return o;
}
