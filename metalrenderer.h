#pragma once
#include <QImage>
#include <QString>
#include <functional>
// Формат обмена с GPU: поля и их порядок повторяются в pathtracer.metal.
struct MetalMaterial {
    float r, g, b;
    int type;
    float ior;
    float roughness, matte;
};
struct MetalParams {
    MetalMaterial materials[3];
    float x, y, z;
    float light[2];
    unsigned ortho, w, h, start, count;
};
// true — image содержит готовый кадр. false — ошибка либо запрос отмены.
// progress передаёт процент, cancel проверяет флаг прерывания рабочего потока.
bool renderMetal(MetalParams params, int samples, QImage &image, QString &error,
                 const std::function<void(int)> &progress, const std::function<bool()> &cancel);
