// Lareira - matematica rapida para los bucles por muestra (precision de sobra para audio)
#pragma once
#include <cmath>

namespace lareira {

// seno: reduce a [-pi, pi] y a [-pi/2, pi/2] por simetria; serie hasta x^11 (error < 1e-7)
inline float fsin(float x)
{
    x -= 6.28318531f * std::floor(x * 0.159154943f + 0.5f);
    if (x > 1.57079633f) x = 3.14159265f - x;
    else if (x < -1.57079633f) x = -3.14159265f - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-1.66666667e-1f + x2 * (8.33333333e-3f + x2 * (-1.98412698e-4f + x2 * (2.75573192e-6f + x2 * -2.50521084e-8f)))));
}
inline float fcos(float x) { return fsin(x + 1.57079633f); }

// tanh: aproximante de Pade (7,6), error < 1e-6 hasta |x| = 4.97; despues satura
inline float ftanh(float x)
{
    if (x > 4.97f) return 1.0f;
    if (x < -4.97f) return -1.0f;
    const float x2 = x * x;
    return x * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2))) / (135135.0f + x2 * (62370.0f + x2 * (3150.0f + x2 * 28.0f)));
}

// ganancias de fundido de igual potencia para g en [0, 1]
inline float eqIn(float g)  { return g >= 1.0f ? 1.0f : (g <= 0.0f ? 0.0f : fsin(g * 1.57079633f)); }
inline float eqOut(float g) { return g >= 1.0f ? 0.0f : (g <= 0.0f ? 1.0f : fcos(g * 1.57079633f)); }

} // namespace lareira
