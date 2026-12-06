#include "mainwindow.h"
#include <QHBoxLayout>
#include <QFormLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QColorDialog>
#include <QGroupBox>
#include <QProgressBar>
#include <QSlider>
#include <QSignalBlocker>
#include <cmath>
#include <functional>
#include <vector>
#include <array>
#include <QScrollArea>
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    glWidget = new GLWidget;
    auto central = new QWidget;
    auto layout = new QHBoxLayout(central);
    layout->addWidget(glWidget, 1);
    auto panel = new QWidget;
    auto form = new QFormLayout(panel);
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(panel);
    scroll->setMinimumWidth(330);
    layout->addWidget(scroll);
    panel->setMaximumWidth(300);
    // Помощник создаёт числовое поле и связывает его с изменением параметра.
    auto number = [&](QFormLayout *f, QString label, double low, double high, double value,
                      auto changed) {
        auto s = new QDoubleSpinBox;
        s->setRange(low, high);
        s->setSingleStep(.1);
        s->setValue(value);
        f->addRow(label, s);
        connect(s, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
    };
    for (int i = 0; i < 3; i++) {
        auto group = new QGroupBox(QString("Шар %1").arg(i + 1));
        auto f = new QFormLayout(group);
        auto type = new QComboBox;
        type->addItems({"Матовый", "Зеркальный", "Стеклянный"});
        type->setCurrentIndex(glWidget->materials[i].type);
        f->addRow("Материал", type);
        connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=](int v) {
            glWidget->materials[i].type = v;
            glWidget->reset();
        });
        auto color = new QPushButton("Выбрать цвет");
        f->addRow(color);
        connect(color, &QPushButton::clicked, this, [=]() {
            auto v = glWidget->materials[i].color;
            QColor c = QColorDialog::getColor(QColor::fromRgbF(v.x(), v.y(), v.z()), this);
            if (c.isValid()) {
                glWidget->materials[i].color = QVector3D(c.redF(), c.greenF(), c.blueF());
                glWidget->reset();
            }
        });
        number(f, "Преломление", 1.01, 100, 1.5, [=](double v) {
            glWidget->materials[i].ior = v;
            glWidget->reset();
        });
        number(f, "Шероховатость", 0, 1, glWidget->materials[i].roughness, [=](double v) {
            glWidget->materials[i].roughness = v;
            glWidget->reset();
        });
        number(f, "Матовость", 0, 1, glWidget->materials[i].matte, [=](double v) {
            glWidget->materials[i].matte = v;
            glWidget->reset();
        });
        auto matteField = f->itemAt(f->rowCount() - 1, QFormLayout::FieldRole)->widget();
        connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=](int v) {
            static_cast<QDoubleSpinBox *>(matteField)->setValue(v == 0 ? 1.0 : 0.0);
        });
        form->addRow(group);
    }
    auto projection = new QComboBox;
    projection->addItems({"Перспективная", "Ортографическая"});
    form->addRow("Проекция", projection);
    connect(projection, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=](int i) {
        glWidget->ortho = i;
        glWidget->reset();
    });
    // Целое значение ползунка хранит сотые доли координаты: 125 соответствует 1,25.
    // coordinate указывает непосредственно на cameraX, cameraY или cameraZ.
    auto cameraControl = [&](const QString &axis, double low, double high, float *coordinate) {
        auto row = new QWidget;
        auto rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        auto slider = new QSlider(Qt::Horizontal);
        slider->setRange(int(std::lround(low * 100)), int(std::lround(high * 100)));
        slider->setSingleStep(1);
        slider->setPageStep(10);
        slider->setValue(int(std::lround(*coordinate * 100)));
        slider->setAccessibleName("Камера " + axis);
        slider->setMinimumWidth(90);
        auto value = new QDoubleSpinBox;
        value->setRange(low, high);
        value->setDecimals(2);
        value->setSingleStep(.01);
        value->setValue(*coordinate);
        rowLayout->addWidget(slider, 1);
        rowLayout->addWidget(value);
        form->addRow("Камера " + axis, row);
        connect(slider, &QSlider::valueChanged, value, [=](int v) { value->setValue(v / 100.0); });
        connect(value, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [=](double v) {
            // Не допускаем повторный сигнал ползунка при обратной синхронизации.
            const QSignalBlocker blocker(slider);
            slider->setValue(int(std::lround(v * 100)));
            *coordinate = float(v);
            glWidget->reset();
        });
    };
    cameraControl("X", -2.5, 2.5, &glWidget->cameraX);
    cameraControl("Y", .2, 3.2, &glWidget->cameraY);
    cameraControl("Z", -3.7, 3.7, &glWidget->cameraZ);
    for (int i = 0; i < 2; i++)
        number(form, QString("Свет %1").arg(i + 1), 0, 150, glWidget->light[i], [=](double v) {
            glWidget->light[i] = v;
            glWidget->reset();
        });
    auto backend = new QComboBox;
    backend->addItems({"Metal GPU (Mac)", "CPU"});
    form->addRow("Расчёт", backend);
    connect(backend, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=](int i) {
        glWidget->useGpu = (i == 0);
        glWidget->reset();
    });
    auto quality = new QComboBox;
    quality->addItems(
        {"Быстро: 320×260 / 128", "Баланс: 640×520 / 512", "Высокое: 960×780 / 1024"});
    quality->setCurrentIndex(glWidget->quality);
    form->addRow("Качество", quality);
    connect(quality, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [=](int i) {
        glWidget->quality = i;
        glWidget->reset();
    });
    // Запоминаем начальные значения контролов для кнопки «По умолчанию».
    // Ползунки восстановятся через сигналы связанных числовых полей.
    std::vector<std::function<void()>> restoreControls;
    for (auto *spin : panel->findChildren<QDoubleSpinBox *>()) {
        const double initial = spin->value();
        restoreControls.push_back([spin, initial]() { spin->setValue(initial); });
    }
    for (auto *combo : panel->findChildren<QComboBox *>()) {
        const int initial = combo->currentIndex();
        restoreControls.push_back([combo, initial]() { combo->setCurrentIndex(initial); });
    }
    const std::array<GLWidget::Material, 3> defaultMaterials = {
        glWidget->materials[0], glWidget->materials[1], glWidget->materials[2]};
    auto defaultsButton = new QPushButton("По умолчанию");
    defaultsButton->setToolTip("Восстановить материалы, камеру, проекцию, свет и качество");
    auto progress = new QProgressBar;
    progress->setRange(0, 100);
    progress->setValue(0);
    form->addRow(defaultsButton);
    form->addRow(progress);
    connect(defaultsButton, &QPushButton::clicked, this, [=]() {
        for (const auto &restore : restoreControls)
            restore();
        // Цвета не представлены числовым полем, поэтому восстанавливаем материалы целиком.
        for (int i = 0; i < 3; ++i)
            glWidget->materials[i] = defaultMaterials[i];
        glWidget->reset();
    });
    connect(glWidget, &GLWidget::progressChanged, progress, &QProgressBar::setValue);
    setCentralWidget(central);
    setWindowTitle("Backrooms — Monte Carlo Path Tracing");
    resize(1100, 760);
}
MainWindow::~MainWindow() {}
