#include "glwidget.h"
#include <QPainter>
#include "metalrenderer.h"
#include <cmath>
#include <algorithm>
#include <QThread>
#include <memory>
#include <thread>
#include <atomic>
#include <mutex>
#include <QElapsedTimer>

using V = QVector3D;
static float dot(V a, V b) {
    return V::dotProduct(a, b);
}
static V mul(V a, V b) {
    return V(a.x() * b.x(), a.y() * b.y(), a.z() * b.z());
}
static V reflect(V d, V n) {
    return d - 2 * dot(d, n) * n;
}
// Вычислительная сцена не зависит от QWidget: каждый CPU-поток получает её копию.
class RenderScene {
  public:
    using Material = GLWidget::Material;
    Material materials[3];
    float cameraX, cameraY, cameraZ, light[2];
    bool ortho;
    struct Hit {
        float t = 1e20f;
        V p, n;
        int material = -1;
    };

    std::mt19937 rng{42};
    float random();
    Hit intersect(V o, V d);
    V trace(V o, V d);
    QRgb pixel(int x, int y, int w, int h, int samples);
};
float RenderScene::random() {
    return std::generate_canonical<float, 24>(rng);
}
RenderScene::Hit RenderScene::intersect(V o, V d) {
    Hit h;
    V centers[] = {V(-1, .65, -1.3), V(0, 1.65, -2), V(1, .8, .1)};
    float radii[] = {.65, .8, .8};
    for (int i = 0; i < 3; i++) {
        // |O + tD - C|² = R². При единичном D решаем t² + 2bt + c = 0.
        V q = o - centers[i];
        float b = dot(q, d), c = dot(q, q) - radii[i] * radii[i], disc = b * b - c;
        if (disc < 0)
            continue;
        float t = -b - std::sqrt(disc);
        if (t < .001)
            t = -b + std::sqrt(disc);
        // Сохраняем только ближайшее пересечение по направлению луча при t > 0.
        if (t > .001 && t < h.t) {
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
                             : (i == 1 ? 3.4 : (i == 2 ? -4 : (i == 3 ? -2.8 : 2.8)));
        if (std::abs(d[axis]) < 1e-6)
            continue;
        float t = (pos - o[axis]) / d[axis];
        V p = o + t * d;
        if (t < .001 || t >= h.t || p.x() < -2.801 || p.x() > 2.801 || p.y() < -.001 ||
            p.y() > 3.401 || p.z() < -4.001 || p.z() > 4)
            continue;
        h.t = t;
        h.p = p;
        h.n = V();
        h.n[axis] = (i == 0 || i == 2 || i == 3) ? 1 : -1;
        h.material = 3 + i;
    }
    return h;
}
// o — начало луча, d — единичное направление; weight — вес пути.
V RenderScene::trace(V o, V d) {
    V result, weight(1, 1, 1);
    for (int bounce = 0; bounce < 10; bounce++) {
        Hit h = intersect(o, d);
        if (h.material < 0)
            break;
        // Знак скалярного произведения отличает вход в стекло от выхода.
        bool front = dot(d, h.n) < 0;
        V n = front ? h.n : -h.n;
        Material m = {V(.65, .57, .27), 0, 1.5, 0, 1};
        if (h.material < 3)
            m = materials[h.material];
        else if (h.material == 3) {
            float grain = .8f + .2f * std::sin(h.p.x() * 170) * std::sin(h.p.z() * 190);
            m.color = V(.36, .29, .14) * grain;
        } else if (h.material == 4) {
            bool grid = std::abs(std::sin(h.p.x() * 3.14159)) < .035 ||
                        std::abs(std::sin(h.p.z() * 3.14159)) < .035;
            m.color = grid ? V(.25, .24, .18) : V(.72, .7, .52);
        } else {
            float u = h.material == 5 ? h.p.x() : h.p.z();
            float pattern = .9 + .1 * std::sin(u * 35) * std::sin(h.p.y() * 20);
            m.color *= pattern;
        }
        // Идеальное зеркало: один отражённый луч, без случайного разброса.
        // Учебная модель микронормалей: шероховатость расширяет распределение
        // нормалей вокруг геометрической. Это приближение, не полный microfacet BSDF.
        if (h.material < 3) {
            if (random() < m.matte)
                m.type = 0;
            else if (m.type == 0)
                m.type = 1;
            if (m.type != 0 && m.roughness > 0) {
                V jitter(2 * random() - 1, 2 * random() - 1, 2 * random() - 1);
                V candidate = (n + jitter * (m.roughness * .7f)).normalized();
                if (dot(candidate, d) < -.001f)
                    n = candidate;
            }
        }
        if (m.type == 1) {
            weight = mul(weight, m.color);
            d = reflect(d, n);
        } else if (m.type == 2) {
            // Снаружи воздух (n=1); при выходе меняем отношение показателей.
            float eta = front ? 1 / m.ior : m.ior;
            float c = std::min(1.f, -dot(d, n));
            // k < 0 означает полное внутреннее отражение: преломлённого луча нет.
            float k = 1 - eta * eta * (1 - c * c);
            float r = (1 - m.ior) / (1 + m.ior);
            // Приближение Шлика задаёт вероятность выбора отражённого луча.
            float fresnel = r * r + (1 - r * r) * std::pow(1 - c, 5);
            d = (k < 0 || random() < fresnel) ? reflect(d, n)
                                              : (eta * d + (eta * c - std::sqrt(k)) * n);
            weight = mul(weight, m.color);
        } else {
            // Прямой свет: теневой луч проверяет, нет ли препятствия до источника.
            // Ламберт даёт cos/π, расстояние ослабляет освещение как 1/r².
            for (int j = 0; j < 2; j++) {
                V lp = j ? V(1.4, 3.1, -2.8) : V(-.8, 3.1, 1);
                V to = lp - h.p;
                float dist = to.length();
                V l = to / dist;
                float cosine = std::max(0.f, dot(n, l));
                if (cosine > 0 && intersect(h.p + n * .002, l).t > dist - .004)
                    result +=
                        mul(weight, m.color) * (light[j] * cosine / (3.14159265f * dist * dist));
            }
            // Случайное направление в полусфере с плотностью cos(θ)/π.
            // Для Ламберта BRDF*cos/pdf = color, поэтому вес умножается на цвет.
            float phi = 6.2831853f * random(), r = std::sqrt(random());
            V tangent =
                V::crossProduct(std::abs(n.y()) < .9 ? V(0, 1, 0) : V(1, 0, 0), n).normalized();
            V bitangent = V::crossProduct(n, tangent);
            d = (tangent * (r * std::cos(phi)) + bitangent * (r * std::sin(phi)) +
                 n * std::sqrt(1 - r * r))
                    .normalized();
            weight = mul(weight, m.color);
        }
        // Смещение от поверхности предотвращает ложное самопересечение луча.
        o = h.p + d * .002;
        // Русская рулетка сокращает слабые пути; деление веса компенсирует
        // вероятность их отбрасывания. Предел 10 пересечений остаётся отдельным.
        if (bounce > 3) {
            float survive = std::min(.95f, std::max(weight.x(), std::max(weight.y(), weight.z())));
            if (random() > survive)
                break;
            weight /= survive;
        }
    }
    return result;
}
QRgb RenderScene::pixel(int x, int y, int w, int h, int samples) {
    // Seed зависит от пикселя, а не потока: порядок обработки строк не меняет результат.
    rng.seed(42u + unsigned(y * w + x) * 747796405u);
    V eye(cameraX, cameraY, cameraZ), forward = (V(.001, 1.5, -1) - eye).normalized();
    V right = V::crossProduct(forward, std::abs(forward.y()) > .999f ? V(0, 0, 1) : V(0, 1, 0))
                  .normalized(),
      up = V::crossProduct(right, forward), sum;
    for (int sample = 0; sample < samples; ++sample) {
        float u = (2 * (x + random()) / w - 1) * float(w) / h, v = 1 - 2 * (y + random()) / h;
        V o = eye, d = forward;
        if (ortho)
            o += right * u * 2.1 + up * v * 2.1;
        else
            d = (forward + right * u * .55 + up * v * .55).normalized();
        // Одна выборка — целый путь с несколькими отражениями, не один отрезок.
        sum += trace(o, d);
    }
    // Усредняем линейный свет; затем C/(1+C) сжимает яркости, гамма готовит их к экрану.
    V c = sum / float(samples);
    auto channel = [](float a) {
        a = std::max(0.f, a);
        return int(255 * std::pow(a / (1 + a), 1 / 2.2f));
    };
    return qRgb(channel(c.x()), channel(c.y()), channel(c.z()));
}
GLWidget::GLWidget(QWidget *p) : QWidget(p) {
    setMinimumSize(400, 350);
    autoRender.setSingleShot(true);
    autoRender.setInterval(60);
    connect(&autoRender, &QTimer::timeout, this, &GLWidget::startRender);
    // Однократный таймер объединяет частые изменения в один запуск.
    autoRender.start();
}
GLWidget::~GLWidget() {
    autoRender.stop();
    if (worker) {
        worker->requestInterruption();
        worker->wait();
    }
}
// Помечаем кадр устаревшим и откладываем запуск до остановки ползунка.
void GLWidget::reset() {
    // Номер версии позволит отвергнуть кадр, рассчитанный для прежних настроек.
    ++revision;
    previewNext = true;
    pendingRender = true;
    if (worker)
        worker->requestInterruption();
    // Однократный таймер объединяет частые изменения в один запуск.
    autoRender.start(60);
    status = "Обновление сцены…";
    update();
}
void GLWidget::startRender() {
    if (worker) {
        pendingRender = true;
        return;
    }
    autoRender.stop();
    pendingRender = false;
    auto scene = std::make_shared<RenderScene>();
    for (int i = 0; i < 3; ++i)
        scene->materials[i] = materials[i];
    scene->cameraX = cameraX;
    scene->cameraY = cameraY;
    scene->cameraZ = cameraZ;
    scene->ortho = ortho;
    scene->light[0] = light[0];
    scene->light[1] = light[1];
    // Снимок параметров отделяет рабочие потоки от изменяемого интерфейса.
    const int renderedRevision = revision;
    status = "Выполняется расчёт…";
    emit progressChanged(0);
    emit renderingChanged(true);
    update();
    const int widths[] = {320, 640, 960}, heights[] = {260, 520, 780}, counts[] = {128, 512, 1024};
    const int preset = std::max(0, std::min(2, quality));
    const bool preview = previewNext;
    previewNext = false;
    const int w = preview ? 320 : widths[preset], h = preview ? 260 : heights[preset],
              samples = preview ? 8 : counts[preset];
    const bool gpu = useGpu;
    worker = QThread::create([this, scene, renderedRevision, w, h, samples, gpu, preview]() {
        QElapsedTimer elapsed;
        elapsed.start();
        QImage gpuImage;
        QString gpuError;
        bool gpuDone = false;
#ifdef HAS_METAL
        if (gpu) {
            MetalParams p{};
            for (int i = 0; i < 3; ++i) {
                auto m = scene->materials[i];
                p.materials[i] = {m.color.x(), m.color.y(), m.color.z(), m.type,
                                  m.ior,       m.roughness, m.matte};
            }
            p.x = scene->cameraX;
            p.y = scene->cameraY;
            p.z = scene->cameraZ;
            p.light[0] = scene->light[0];
            p.light[1] = scene->light[1];
            p.ortho = scene->ortho;
            p.w = w;
            p.h = h;
            gpuDone = renderMetal(
                p, samples, gpuImage, gpuError, [this](int v) { emit progressChanged(v); },
                []() { return QThread::currentThread()->isInterruptionRequested(); });
        }
#else
        if (gpu)
            gpuError = "Metal доступен только в macOS";
#endif
        if (QThread::currentThread()->isInterruptionRequested())
            return;
        if (gpu && !gpuDone)
            emit progressChanged(0);
        // Потоки пишут в разные строки обычного буфера, QImage собирается после join.
        std::vector<QRgb> pixels(w * h);
        std::atomic<int> nextRow{0};
        std::mutex progressMutex;
        int done = 0, lastPercent = 0;
        QThread *coordinator = QThread::currentThread();
        int threads = std::max(1, std::min(h, QThread::idealThreadCount() - 1));
        std::vector<std::thread> pool;
        for (int t = 0; t < (gpuDone ? 0 : threads); ++t)
            pool.emplace_back([&, scene]() {
                RenderScene local = *scene;
                while (!coordinator->isInterruptionRequested()) {
                    // Атомарная операция выдаёт каждому исполнителю уникальную строку.
                    int y = nextRow.fetch_add(1);
                    if (y >= h)
                        break;
                    for (int x = 0; x < w; ++x) {
                        if (coordinator->isInterruptionRequested())
                            return;
                        pixels[y * w + x] = local.pixel(x, y, w, h, samples);
                    }
                    std::lock_guard<std::mutex> lock(progressMutex);
                    int percent = ++done * 100 / h;
                    if (percent != lastPercent) {
                        lastPercent = percent;
                        emit progressChanged(percent);
                    }
                }
            });
        for (auto &thread : pool)
            thread.join();
        if (coordinator->isInterruptionRequested())
            return;
        QImage result = gpuDone ? gpuImage : QImage(w, h, QImage::Format_RGB32);
        for (int y = 0; y < (gpuDone ? 0 : h); ++y)
            std::copy_n(pixels.data() + y * w, w, reinterpret_cast<QRgb *>(result.scanLine(y)));
        double seconds = elapsed.elapsed() / 1000.0;
        // Виджет изменяется только в GUI-потоке: ставим публикацию в его очередь.
        QMetaObject::invokeMethod(
            this,
            [this, result, renderedRevision, w, h, samples, seconds, gpuDone, gpuError, preview]() {
                if (revision != renderedRevision)
                    return;
                image = result;
                if (preview) {
                    pendingRender = true;
                    autoRender.start(350);
                }
                status = QString("Готово • %1×%2 • %3 выборок • %4 с")
                             .arg(w)
                             .arg(h)
                             .arg(samples)
                             .arg(seconds, 0, 'f', 1);
                status += gpuDone ? " • Metal GPU" : " • CPU";
                if (!gpuError.isEmpty())
                    status += " • Metal: " + gpuError;
                update();
            },
            Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, this, [this]() {
        worker->deleteLater();
        worker = nullptr;
        emit renderingChanged(false);
        // Если задержка уже истекла, запускаем ожидающий расчёт последних настроек.
        if (pendingRender && !autoRender.isActive())
            startRender();
    });
    worker->start();
}
// Здесь нет трассировки: только показ последнего полностью готового кадра.
void GLWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(25, 24, 18));
    if (!image.isNull()) {
        QSize s = image.size();
        s.scale(size(), Qt::KeepAspectRatio);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(QRect(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s),
                    image);
    } else {
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, "Выполняется первый расчёт сцены…");
    }
    p.setPen(Qt::white);
    p.drawText(12, 22, status);
}
