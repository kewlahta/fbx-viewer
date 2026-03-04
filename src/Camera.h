#pragma once

#include <DirectXMath.h>

using namespace DirectX;

class Camera
{
public:
    Camera();

    // dx/dy in pixels; updates theta/phi
    void Rotate(float dx, float dy);

    // dy in pixels; positive = zoom out, negative = zoom in
    void Zoom(float dy);

    // Restore default orientation and distance
    void Reset();

    XMMATRIX GetViewMatrix() const;

private:
    float m_theta;   // azimuth  (radians)
    float m_phi;     // elevation (radians)
    float m_radius;  // distance from origin (metres)

    static constexpr float kDefaultRadius = 4.0f;
    static constexpr float kDefaultTheta  = 0.0f;
    static constexpr float kDefaultPhi    = 0.35f;

    static constexpr float kRotateSensitivity = 0.005f;
    static constexpr float kZoomSensitivity   = 0.01f;

    static constexpr float kMinRadius =  0.5f;
    static constexpr float kMaxRadius = 50.0f;
    static constexpr float kMaxPhi    =  1.50f;   // ~86 degrees
};
