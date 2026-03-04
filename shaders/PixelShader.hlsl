cbuffer SceneConstants : register(b0)
{
    float4x4 world;
    float4x4 view;
    float4x4 proj;
    float3   lightDir;
    float    lightIntensity;
};

struct PSInput
{
    float4 position    : SV_POSITION;
    float3 worldNormal : NORMAL;
};

float4 main(PSInput input) : SV_TARGET
{
    static const float3 baseColor = float3(0.82f, 0.78f, 0.72f);
    static const float3 ambient   = 0.20f * baseColor;

    float3 N = normalize(input.worldNormal);
    float  d = max(dot(N, -normalize(lightDir)), 0.0f);

    float3 color = ambient + d * baseColor * lightIntensity;
    return float4(color, 1.0f);
}
