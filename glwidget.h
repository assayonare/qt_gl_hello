#ifndef GLWIDGET_H
#define GLWIDGET_H
#include <QWidget>
#include <QVector3D>
#include <QImage>
#include <QThread>
#include <QTimer>
#include <vector>
#include <random>
class GLWidget : public QWidget {
    Q_OBJECT
  public:
    // type: 0 — матовый, 1 — зеркало, 2 — стекло; ior нужен только стеклу.
    struct Material {
        QVector3D color;
        int type;
        float ior;
        float roughness = 0;
        float matte = 0;
    };
    Material materials[3] = {{QVector3D(.85, .9, .7), 1, 1.5},
                             {QVector3D(.65, .85, .35), 2, 1.5},
                             {QVector3D(.72, .5, .16), 0, 1.5, 0, 1}};
    float cameraX = 0, cameraY = 1.6, cameraZ = 3.5, light[2] = {45, 20};
    bool ortho = false;
    bool useGpu = true;
    int quality = 1; // Preview, balanced, final

    explicit GLWidget(QWidget *parent = nullptr);
    ~GLWidget() override;
    // Планирует пересчёт; не восстанавливает исходные значения параметров.
    void reset();
    void startRender();
  signals:
    void progressChanged(int percent);
    void renderingChanged(bool running);

  public:
    QSize sizeHint() const override {
        return QSize(800, 650);
    }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    // Эти поля меняются в GUI-потоке; worker получает копию параметров сцены.
    QImage image;
    QThread *worker = nullptr;
    QTimer autoRender;
    bool pendingRender = false;
    bool previewNext = true;
    int revision = 0; // Версия настроек: защищает от показа устаревшего кадра.
    QString status = "Подготовка сцены…";
};
#endif
