#import <Metal/Metal.h>
#include "metalrenderer.h"
#include <QFile>
#include <cmath>
bool renderMetal(MetalParams params, int samples, QImage &image, QString &error,
                 const std::function<void(int)> &progress, const std::function<bool()> &cancel) {
    // Временные Objective-C объекты освобождаются в пределах рабочего потока.
    @autoreleasepool {
        static id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        static id<MTLComputePipelineState> pipeline = nil;
        if (!device) {
            error = "Metal GPU недоступен";
            return false;
        }
        // Шейдер встроен в ресурсы приложения; путь не зависит от рабочей папки.
        if (!pipeline) {
            QFile file(":/pathtracer.metal");
            if (!file.open(QIODevice::ReadOnly)) {
                error = "Не найден Metal shader";
                return false;
            }
            QByteArray source = file.readAll();
            NSError *err = nil;
            id<MTLLibrary> library =
                [device newLibraryWithSource:[NSString stringWithUTF8String:source.constData()]
                                     options:nil
                                       error:&err];
            if (!library) {
                error = QString::fromUtf8(err.localizedDescription.UTF8String);
                return false;
            }
            // Pipeline связывает скомпилированную функцию render с устройством GPU.
            pipeline =
                [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"render"]
                                                      error:&err];
            if (!pipeline) {
                error = QString::fromUtf8(err.localizedDescription.UTF8String);
                return false;
            }
        }
        id<MTLCommandQueue> queue = [device newCommandQueue];
        // Четыре float на пиксель: накопленный RGB и запасной компонент.
        // Shared позволяет CPU читать результат после окончания GPU-команд.
        id<MTLBuffer> buffer = [device newBufferWithLength:params.w * params.h * 4 * sizeof(float)
                                                   options:MTLResourceStorageModeShared];
        if (!queue || !buffer) {
            error = "Не удалось выделить ресурсы Metal";
            return false;
        }
        // Небольшие порции позволяют обновлять прогресс и проверять отмену.
        for (int start = 0; start < samples; start += 16) {
            if (cancel())
                return false;
            params.start = start;
            params.count = std::min(16, samples - start);
            id<MTLCommandBuffer> command = [queue commandBuffer];
            id<MTLComputeCommandEncoder> encoder = [command computeCommandEncoder];
            [encoder setComputePipelineState:pipeline];
            [encoder setBytes:&params length:sizeof(params) atIndex:0];
            [encoder setBuffer:buffer offset:0 atIndex:1];
            NSUInteger group = std::min(NSUInteger(128), pipeline.maxTotalThreadsPerThreadgroup);
            [encoder dispatchThreads:MTLSizeMake(params.w * params.h, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
            [encoder endEncoding];
            // Ожидание блокирует лишь фоновый координатор, а не интерфейс Qt.
            [command commit];
            [command waitUntilCompleted];
            if (command.status == MTLCommandBufferStatusError) {
                error = QString::fromUtf8(command.error.localizedDescription.UTF8String);
                return false;
            }
            progress((start + params.count) * 100 / samples);
        }
        // GPU завершил запись: теперь CPU может читать накопленную сумму RGB.
        image = QImage(params.w, params.h, QImage::Format_RGB32);
        const float *data = static_cast<const float *>(buffer.contents);
        auto channel = [samples](float v) {
            v = std::max(0.f, v / samples);
            return int(255 * std::pow(v / (1 + v), 1 / 2.2f));
        };
        for (unsigned y = 0; y < params.h; ++y) {
            auto row = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (unsigned x = 0; x < params.w; ++x) {
                const float *p = data + 4 * (y * params.w + x);
                row[x] = qRgb(channel(p[0]), channel(p[1]), channel(p[2]));
            }
        }
        return true;
    }
}
