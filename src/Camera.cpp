#include "Camera.h"
#include <algorithm>
#include <cmath>

Camera::Camera()
{
    Reset();
}

void Camera::Reset()
{
    m_theta  = kDefaultTheta;
    m_phi    = kDefaultPhi;
    m_radius = kDefaultRadius;
}

void Camera::Rotate(float dx, float dy)
{
    m_theta += dx * kRotateSensitivity;
    // Subtract dy so dragging up tilts the camera upward naturally
    m_phi -= dy * kRotateSensitivity;
    m_phi  = std::clamp(m_phi, -kMaxPhi, kMaxPhi);
}

void Camera::Zoom(float dy)
{
    // Dragging down (positive dy) zooms out; dragging up zooms in
    m_radius += dy * kZoomSensitivity;
    m_radius  = std::clamp(m_radius, kMinRadius, kMaxRadius);
}

XMMATRIX Camera::GetViewMatrix() const
{
    // Convert spherical coordinates to Cartesian eye position
    float cosP = cosf(m_phi);
    float sinP = sinf(m_phi);
    float cosT = cosf(m_theta);
    float sinT = sinf(m_theta);

    float x = m_radius * cosP * sinT;
    float y = m_radius * sinP;
    float z = m_radius * cosP * cosT;

    XMVECTOR eye    = XMVectorSet(x, y, z, 0.0f);
    XMVECTOR target = XMVectorZero();
    XMVECTOR up     = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    return XMMatrixLookAtRH(eye, target, up);
}
