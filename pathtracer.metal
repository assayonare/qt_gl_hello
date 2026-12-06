#include <metal_stdlib>
using namespace metal;
typedef float3 V;
struct Material {
    float r, g, b;
    int type;
    float ior;
    float roughness, matte;
};
// Порядок скалярных полей должен совпадать с MetalParams в metalrenderer.h.
struct Params {
    Material materials[3];
    float x, y, z;
    float light[2];
    uint ortho, w, h, start, count;
};
struct Hit {
    float t;
    V p, n;
    int material;
};
// Состояние принадлежит одному GPU-потоку; возвращаем число в диапазоне [0, 1).
float random(thread uint &state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    word = (word >> 22u) ^ word;
    return float(word >> 8u) * (1.0f / 16777216.0f);
}
Hit intersect(V o, V d) {
    Hit h;
    h.t = 1e20f;
    h.material = -1;
    V centers[] = {V(-1, .65f, -1.3f), V(0, 1.65f, -2), V(1, .8f, .1f)};
    float radii[] = {.65f, .8f, .8f};
    for (int i = 0; i < 3; i++) {
        // |O + tD - C|² = R². При единичном D решаем t² + 2bt + c = 0.
        V q = o - centers[i];
        float b = dot(q, d), c = dot(q, q) - radii[i] * radii[i], disc = b * b - c;
        if (disc < 0)
            continue;
        float t = -b - sqrt(disc);
        if (t < .001f)
            t = -b + sqrt(disc);
        // Сохраняем только ближайшее пересечение по направлению луча при t > 0.
        if (t > .001f && t < h.t) {
            h.t = t;
            h.p = o + t * d;
            h.n = (h.p - centers[i]) / radii[i];
            h.material = i;
        }
    }
    // Пол, потолок, задняя и боковые стены. Передняя сторона комнаты открыта.
    for (int i = 0; i < 6; i++) {
        int axis = i < 2 ? 1 : ((i == 2 || i == 5) ? 2 : 0);
        float pos = i == 5   ? 4
                    : i == 0 ? 0
                             : (i == 1 ? 3.4f : (i == 2 ? -4 : (i == 3 ? -2.8f : 2.8f)));
        if (abs(d[axis]) < 1e-6)
            continue;
        float t = (pos - o[axis]) / d[axis];
        V p = o + t * d;
        if (t < .001f || t >= h.t || p.x < -2.801f || p.x > 2.801f || p.y < -.001f ||
            p.y > 3.401f || p.z < -4.001f || p.z > 4)
            continue;
        h.t = t;
        h.p = p;
        h.n = V(0);
        h.n[axis] = (i == 0 || i == 2 || i == 3) ? 1 : -1;
        h.material = 3 + i;
    }
    return h;
}
V trace(V o, V d, constant Params &params, thread uint &seed) {
    V result(0), weight(1, 1, 1);
    for (int bounce = 0; bounce < 10; bounce++) {
        Hit h = intersect(o, d);
        if (h.material < 0)
            break;
        // Знак скалярного произведения отличает вход в стекло от выхода.
        bool front = dot(d, h.n) < 0;
        V n = front ? h.n : -h.n;
        Material m = {.65f, .57f, .27f, 0, 1.5f, 0, 1};
        if (h.material < 3)
            m = params.materials[h.material];
        V color = V(m.r, m.g, m.b);
        if (h.material < 3) {
        } else if (h.material == 3) {
            float grain = .8f + .2f * sin(h.p.x * 170) * sin(h.p.z * 190);
            color = V(.36f, .29f, .14f) * grain;
        } else if (h.material == 4) {
            bool grid = abs(sin(h.p.x * 3.14159f)) < .035f || abs(sin(h.p.z * 3.14159f)) < .035f;
            color = grid ? V(.25f, .24f, .18f) : V(.72f, .7f, .52f);
        } else {
            float u = h.material == 5 ? h.p.x : h.p.z;
            float pattern = .9f + .1f * sin(u * 35) * sin(h.p.y * 20);
            color *= pattern;
        }
        // Идеальное зеркало: один отражённый луч, без случайного разброса.
        // Учебная модель микронормалей: шероховатость расширяет распределение
        // нормалей вокруг геометрической. Это приближение, не полный microfacet BSDF.
        if (h.material < 3) {
            if (random(seed) < m.matte)
                m.type = 0;
            else if (m.type == 0)
                m.type = 1;
            if (m.type != 0 && m.roughness > 0) {
                V jitter(2 * random(seed) - 1, 2 * random(seed) - 1, 2 * random(seed) - 1);
                V candidate = normalize(n + jitter * (m.roughness * .7f));
                if (dot(candidate, d) < -.001f)
                    n = candidate;
            }
        }
        if (m.type == 1) {
            weight = (weight * color);
            d = reflect(d, n);
        } else if (m.type == 2) {
            // Снаружи воздух (n=1); при выходе меняем отношение показателей.
            float eta = front ? 1 / m.ior : m.ior;
            float c = min(1.f, -dot(d, n));
            // k < 0 означает полное внутреннее отражение: преломлённого луча нет.
            float k = 1 - eta * eta * (1 - c * c);
            float r = (1 - m.ior) / (1 + m.ior);
            // Приближение Шлика задаёт вероятность выбора отражённого луча.
            float fresnel = r * r + (1 - r * r) * pow(1 - c, 5);
            d = (k < 0 || random(seed) < fresnel) ? reflect(d, n)
                                                  : (eta * d + (eta * c - sqrt(k)) * n);
            weight = (weight * color);
        } else {
            // Прямой свет: теневой луч проверяет, нет ли препятствия до источника.
            // Ламберт даёт cos/π, расстояние ослабляет освещение как 1/r².
            for (int j = 0; j < 2; j++) {
                V lp = j ? V(1.4f, 3.1f, -2.8f) : V(-.8f, 3.1f, 1);
                V to = lp - h.p;
                float dist = length(to);
                V l = to / dist;
                float cosine = max(0.f, dot(n, l));
                if (cosine > 0 && intersect(h.p + n * .002f, l).t > dist - .004f)
                    result +=
                        (weight * color) * (params.light[j] * cosine / (3.14159265f * dist * dist));
            }
            // Случайное направление в полусфере с плотностью cos(θ)/π.
            // Для Ламберта BRDF*cos/pdf = color, поэтому вес умножается на цвет.
            float phi = 6.2831853f * random(seed), r = sqrt(random(seed));
            V tangent = normalize(cross(abs(n.y) < .9f ? V(0, 1, 0) : V(1, 0, 0), n));
            V bitangent = cross(n, tangent);
            d = normalize(tangent * (r * cos(phi)) + bitangent * (r * sin(phi)) +
                          n * sqrt(1 - r * r));
            weight = (weight * color);
        }
        // Смещение от поверхности предотвращает ложное самопересечение луча.
        o = h.p + d * .002f;
        // Русская рулетка сокращает слабые пути; деление веса компенсирует
        // вероятность их отбрасывания. Предел 10 пересечений остаётся отдельным.
        if (bounce > 3) {
            float survive = min(.95f, max(weight.x, max(weight.y, weight.z)));
            if (random(seed) > survive)
                break;
            weight /= survive;
        }
    }
    return result;
}

// Один GPU-поток отвечает за пиксель i и добавляет p.count выборок.
// buffer(0/1) соответствуют atIndex:0/1 в metalrenderer.mm.
kernel void render(constant Params &p [[buffer(0)]], device float4 *sum [[buffer(1)]],
                   uint i [[thread_position_in_grid]]) {
    if (i >= p.w * p.h)
        return;
    uint seed = i * 747796405u + p.start * 2891336453u + 42u;
    V eye(p.x, p.y, p.z), forward = normalize(V(.001f, 1.5f, -1) - eye);
    V right = normalize(cross(forward, abs(forward.y) > .999f ? V(0, 0, 1) : V(0, 1, 0))),
      up = cross(right, forward), total(0);
    for (uint s = 0; s < p.count; ++s) {
        float u = (2 * (float(i % p.w) + random(seed)) / p.w - 1) * float(p.w) / p.h;
        float v = 1 - 2 * (float(i / p.w) + random(seed)) / p.h;
        V o = eye, d = forward;
        if (p.ortho)
            o += right * u * 2.1f + up * v * 2.1f;
        else
            d = normalize(forward + right * u * .55f + up * v * .55f);
        total += trace(o, d, p, seed);
    }
    // Первая порция начинает новый кадр. Другие потоки не пишут в sum[i],
    // поэтому атомарное сложение не требуется; четвёртый компонент не используется.
    sum[i] = (p.start == 0 ? float4(0) : sum[i]) + float4(total, 0);
}
