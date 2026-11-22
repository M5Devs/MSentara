// MSentara — cross-platform 2D/3D animation studio
// Copyright (C) 2026 The MSentara Authors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include "qt_ui/MainWindow.hpp"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QColor>
#include <QCompleter>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QListWidget>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringList>
#include <QStyle>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "core/GifExport.hpp"
#include "core/LipSync.hpp"
#include "core/ProjectIO.hpp"
#include "platform/ImageIO.hpp"
#include "qt_ui/ViewportWidget.hpp"
#include "qt_ui/Widgets.hpp"

namespace {

QString to_qstring(const std::string& text) {
    return QString::fromStdString(text);
}

// MMD groups facial morphs into four slots. PMX carries no category field, so
// the slot is inferred from the usual naming conventions (English and
// Japanese); anything unrecognised falls into "Other".
int morph_slot(const ms::MorphTarget& target) {
    const QString name = to_qstring(target.name).toLower();
    const QString english = to_qstring(target.name_en).toLower();
    const QString both = name + QLatin1Char(' ') + english;
    const auto has = [&both](const QStringList& needles) {
        for (const QString& needle : needles) {
            if (both.contains(needle)) {
                return true;
            }
        }
        return false;
    };

    if (has({QStringLiteral("brow"), QStringLiteral("眉"),
             QStringLiteral("まゆ")})) {
        return 2;
    }
    if (has({QStringLiteral("eye"), QStringLiteral("瞳"),
             QStringLiteral("目"), QStringLiteral("blink"),
             QStringLiteral("wink"), QStringLiteral("まばたき"),
             QStringLiteral("ウィンク"), QStringLiteral("睫毛")})) {
        return 0;
    }
    if (has({QStringLiteral("mouth"), QStringLiteral("口"),
             QStringLiteral("くち"), QStringLiteral("lip"),
             QStringLiteral("smile"), QStringLiteral("笑"),
             QStringLiteral("にこり"), QStringLiteral("歯"),
             QStringLiteral("舌"), QStringLiteral("あ"),
             QStringLiteral("い"), QStringLiteral("う"),
             QStringLiteral("え"), QStringLiteral("お")})) {
        return 1;
    }
    // MMD's vowel-shaped mouth morphs are literally named a/i/u/e/o.
    if (english.size() == 1 &&
        QStringLiteral("aiueo").contains(english)) {
        return 1;
    }
    return 3;
}

ms::Bezier preset_bezier(int which) {
    ms::Bezier bezier = ms::Bezier::linear();
    switch (which) {
        case 1:  // Ease In
            bezier.cp1 = ms::vec2(0.42f, 0.0f);
            bezier.cp2 = ms::vec2(1.0f, 1.0f);
            break;
        case 2:  // Ease Out
            bezier.cp1 = ms::vec2(0.0f, 0.0f);
            bezier.cp2 = ms::vec2(0.58f, 1.0f);
            break;
        case 3:  // Ease In-Out
            bezier.cp1 = ms::vec2(0.42f, 0.0f);
            bezier.cp2 = ms::vec2(0.58f, 1.0f);
            break;
        default:  // Linear
            break;
    }
    return bezier;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(tr("MSentara Qt — MMD Studio"));
    resize(1480, 920);
    setDockNestingEnabled(false);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);

    viewport_ = new ViewportWidget(this);
    viewport_->set_document(&doc_);
    viewport_->set_2d_document(&scene2d_);

    auto* central = new QWidget(this);
    auto* central_layout = new QVBoxLayout(central);
    central_layout->setContentsMargins(0, 0, 0, 0);
    central_layout->setSpacing(0);
    central_layout->addWidget(build_studio_strip(central));
    central_layout->addWidget(viewport_, 1);
    setCentralWidget(central);

    pending_bezier_ = ms::Bezier::linear();
    timeline_.frame_start = 1;
    timeline_.frame_end = 250;
    timeline_.fps = 30.0f;
    timeline_.current_frame = 1.0f;

    build_menus();
    build_left_dock();
    build_bottom_dock();
    build_2d_dock();

    status_label_ = new QLabel(tr("Ready"), this);
    statusBar()->addPermanentWidget(status_label_, 1);

    play_timer_ = new QTimer(this);
    play_timer_->setInterval(16);
    connect(play_timer_, &QTimer::timeout, this, &MainWindow::on_tick);
    clock_.start();

    connect(viewport_, &ViewportWidget::bone_selected, this,
            &MainWindow::on_bone_selected);
    connect(viewport_, &ViewportWidget::pose_edited, this,
            &MainWindow::on_pose_edited);
    connect(viewport_, &ViewportWidget::layer_selected, this,
            &MainWindow::on_layer_selected);

    bezier_preview_->set_bezier(pending_bezier_);
    audio_.set_volume(0.8f);
    update_frame_widgets();
    update_status();
}

MainWindow::~MainWindow() = default;

// ---------------------------------------------------------------------------
// Menus
// ---------------------------------------------------------------------------

void MainWindow::build_menus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));

    QAction* open_pmx = file->addAction(tr("Open &PMX…"));
    open_pmx->setShortcut(QKeySequence::Open);
    connect(open_pmx, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open PMX"), QString(),
            tr("PMX model (*.pmx);;All files (*)"));
        if (!path.isEmpty()) {
            open_model(path);
        }
    });

    QAction* open_vmd = file->addAction(tr("Open &VMD…"));
    connect(open_vmd, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open VMD"), QString(),
            tr("VMD motion (*.vmd);;All files (*)"));
        if (!path.isEmpty()) {
            open_motion(path);
        }
    });

    QAction* open_audio_action = file->addAction(tr("Open &Audio…"));
    connect(open_audio_action, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open audio"), QString(),
            tr("Audio (*.wav *.mp3 *.flac *.ogg);;All files (*)"));
        if (!path.isEmpty()) {
            open_audio(path);
        }
    });

    QAction* open_image_action = file->addAction(tr("Open 2D &Image…"));
    connect(open_image_action, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open 2D image"), QString(),
            tr("Images (*.png *.jpg *.jpeg *.bmp *.tga);;All files (*)"));
        if (!path.isEmpty()) {
            open_2d_image(path);
        }
    });

    file->addSeparator();

    QAction* open_project_action = file->addAction(tr("Open &Project…"));
    connect(open_project_action, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open project"), QString(),
            tr("MSentara project (*.msentara);;All files (*)"));
        if (!path.isEmpty()) {
            open_project(path);
        }
    });

    QAction* save_project_action = file->addAction(tr("&Save Project…"));
    save_project_action->setShortcut(QKeySequence::Save);
    connect(save_project_action, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Save project"), QStringLiteral("project.msentara"),
            tr("MSentara project (*.msentara)"));
        if (!path.isEmpty()) {
            save_project(path);
        }
    });

    QAction* import_preset_action =
        file->addAction(tr("&Import Character Preset…"));
    connect(import_preset_action, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Import character preset"), QString(),
            tr("MSentara character (*.mschar2d);;All files (*)"));
        if (!path.isEmpty()) {
            import_char2d(path);
        }
    });
    QAction* export_preset_action =
        file->addAction(tr("E&xport Character Preset…"));
    connect(export_preset_action, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Export character preset"),
            QStringLiteral("character.mschar2d"),
            tr("MSentara character (*.mschar2d)"));
        if (!path.isEmpty()) {
            export_char2d(path);
        }
    });

    file->addSeparator();

    QAction* export_png_action = file->addAction(tr("Export &PNG…"));
    connect(export_png_action, &QAction::triggered, this,
            &MainWindow::export_png);
    QAction* export_sequence_action =
        file->addAction(tr("Export PNG &Sequence…"));
    connect(export_sequence_action, &QAction::triggered, this,
            &MainWindow::export_png_sequence);
    QAction* export_gif_action = file->addAction(tr("Export Animated &GIF…"));
    connect(export_gif_action, &QAction::triggered, this,
            &MainWindow::export_gif);

    file->addSeparator();
    QAction* quit = file->addAction(tr("E&xit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    QAction* grid = view->addAction(tr("&Grid"));
    grid->setCheckable(true);
    grid->setChecked(true);
    connect(grid, &QAction::toggled, this,
            [this](bool on) { viewport_->set_show_grid(on); });

    QAction* ik = view->addAction(tr("Solve &IK"));
    ik->setCheckable(true);
    ik->setChecked(true);
    connect(ik, &QAction::toggled, this, [this](bool on) {
        if (ik_check_ != nullptr) {
            QSignalBlocker blocker(ik_check_);
            ik_check_->setChecked(on);
        }
        doc_.set_ik_enabled(on);
        viewport_->update();
    });

    QAction* physics = view->addAction(tr("&Physics"));
    physics->setCheckable(true);
    physics->setChecked(true);
    connect(physics, &QAction::toggled, this, [this](bool on) {
        if (physics_check_ != nullptr) {
            QSignalBlocker blocker(physics_check_);
            physics_check_->setChecked(on);
        }
        doc_.set_physics_enabled(on);
        viewport_->update();
    });

    QAction* onion = view->addAction(tr("&Onion Skin"));
    onion->setCheckable(true);
    connect(onion, &QAction::toggled, this, [this](bool on) {
        if (onion_check_ != nullptr) {
            QSignalBlocker blocker(onion_check_);
            onion_check_->setChecked(on);
        }
        apply_onion_skin();
    });

    view->addSeparator();
    QAction* reset_camera = view->addAction(tr("&Reset Camera"));
    connect(reset_camera, &QAction::triggered, this,
            [this] { viewport_->reset_camera(); });

    QMenu* tools = menuBar()->addMenu(tr("&Tools"));
    QAction* lipsync_action = tools->addAction(tr("Auto &Lip-Sync…"));
    connect(lipsync_action, &QAction::triggered, this,
            &MainWindow::open_lipsync);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    QAction* about = help->addAction(tr("&About MSentara Qt"));
    connect(about, &QAction::triggered, this, [this] {
        QMessageBox::about(
            this, tr("About MSentara Qt"),
            tr("<b>MSentara Qt</b><br>MMD-inspired desktop studio built on the "
               "MSentara core.<br><br>"
               "OpenGL 3.3 viewport · PMX/VMD import · CPU skinning · "
               "cel shading · MMD axis handles"));
    });
}

// ---------------------------------------------------------------------------
// Studio strip: badge, status pills, segmented 3D/2D mode toggle
// ---------------------------------------------------------------------------

QWidget* MainWindow::build_studio_strip(QWidget* parent) {
    auto* strip = new QFrame(parent);
    strip->setObjectName(QStringLiteral("studioStrip"));
    strip->setFixedHeight(40);
    auto* layout = new QHBoxLayout(strip);
    layout->setContentsMargins(10, 5, 10, 5);
    layout->setSpacing(8);

    auto* badge = new QLabel(QStringLiteral("M"), strip);
    badge->setObjectName(QStringLiteral("studioBadge"));
    badge->setAlignment(Qt::AlignCenter);
    badge->setFixedSize(24, 24);
    layout->addWidget(badge);

    auto* wordmark = new QLabel(QStringLiteral("MSENTARA"), strip);
    wordmark->setObjectName(QStringLiteral("studioWordmark"));
    layout->addWidget(wordmark);

    layout->addSpacing(6);
    project_pill_ = new QLabel(tr("Untitled project"), strip);
    project_pill_->setObjectName(QStringLiteral("statusPill"));
    layout->addWidget(project_pill_);

    fps_pill_ = new QLabel(tr("30 FPS"), strip);
    fps_pill_->setObjectName(QStringLiteral("statusPill"));
    layout->addWidget(fps_pill_);

    model_pill_ = new QLabel(tr("No model"), strip);
    model_pill_->setObjectName(QStringLiteral("statusPill"));
    layout->addWidget(model_pill_);

    layout->addStretch(1);

    auto* toggle = new QFrame(strip);
    toggle->setObjectName(QStringLiteral("modeToggle"));
    auto* toggle_layout = new QHBoxLayout(toggle);
    toggle_layout->setContentsMargins(2, 2, 2, 2);
    toggle_layout->setSpacing(2);
    mode_3d_button_ = new QToolButton(toggle);
    mode_3d_button_->setText(tr("3D Mode"));
    mode_3d_button_->setCheckable(true);
    mode_3d_button_->setChecked(true);
    mode_2d_button_ = new QToolButton(toggle);
    mode_2d_button_->setText(tr("2D Mode"));
    mode_2d_button_->setCheckable(true);
    auto* group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(mode_3d_button_);
    group->addButton(mode_2d_button_);
    toggle_layout->addWidget(mode_3d_button_);
    toggle_layout->addWidget(mode_2d_button_);
    layout->addWidget(toggle);

    connect(mode_3d_button_, &QToolButton::clicked, this,
            [this] { set_mode_2d(false); });
    connect(mode_2d_button_, &QToolButton::clicked, this,
            [this] { set_mode_2d(true); });
    return strip;
}

// ---------------------------------------------------------------------------
// Left dock: frame manipulation
// ---------------------------------------------------------------------------

void MainWindow::build_left_dock() {
    auto* dock = new QDockWidget(tr("Frame Manipulation"), this);
    dock->setObjectName(QStringLiteral("frameDock"));
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    dock->setFeatures(QDockWidget::DockWidgetMovable |
                      QDockWidget::DockWidgetFloatable);

    auto* panel = new QWidget(dock);
    panel->setMinimumWidth(264);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto* frame_row = new QHBoxLayout();
    auto* frame_label = new QLabel(tr("Frame"), panel);
    frame_spin_ = new QSpinBox(panel);
    frame_spin_->setRange(1, 100000);
    frame_spin_->setValue(1);
    frame_spin_->setAlignment(Qt::AlignRight);
    frame_row->addWidget(frame_label);
    frame_row->addWidget(frame_spin_, 1);
    layout->addLayout(frame_row);

    auto* transport = new QHBoxLayout();
    transport->setSpacing(4);
    const auto make_transport = [panel](const QString& text, const QString& tip) {
        auto* button = new QToolButton(panel);
        button->setText(text);
        button->setToolTip(tip);
        button->setAutoRaise(true);
        button->setMinimumHeight(26);
        return button;
    };
    auto* first = make_transport(QStringLiteral("|<"), tr("Go to start"));
    auto* previous = make_transport(QStringLiteral("<"), tr("Previous frame"));
    play_button_ = make_transport(tr("Play"), tr("Play / pause"));
    auto* next = make_transport(QStringLiteral(">"), tr("Next frame"));
    auto* last = make_transport(QStringLiteral(">|"), tr("Go to end"));
    auto* reset = make_transport(tr("Reset"), tr("Back to the start frame"));
    play_button_->setMinimumWidth(58);
    for (QToolButton* button :
         {first, previous, play_button_, next, last}) {
        transport->addWidget(button);
    }
    transport->addStretch(1);
    layout->addLayout(transport);

    connect(first, &QToolButton::clicked, this, [this] {
        on_frame_changed(timeline_.frame_start);
    });
    connect(previous, &QToolButton::clicked, this, [this] {
        on_frame_changed(
            static_cast<int>(std::lround(timeline_.current_frame)) - 1);
    });
    connect(next, &QToolButton::clicked, this, [this] {
        on_frame_changed(
            static_cast<int>(std::lround(timeline_.current_frame)) + 1);
    });
    connect(last, &QToolButton::clicked, this, [this] {
        on_frame_changed(timeline_.frame_end);
    });
    connect(reset, &QToolButton::clicked, this, [this] {
        set_playing(false);
        on_frame_changed(timeline_.frame_start);
    });
    connect(play_button_, &QToolButton::clicked, this, &MainWindow::toggle_play);

    auto* range_row = new QHBoxLayout();
    start_spin_ = new QSpinBox(panel);
    start_spin_->setRange(1, 100000);
    start_spin_->setValue(1);
    end_spin_ = new QSpinBox(panel);
    end_spin_->setRange(1, 100000);
    end_spin_->setValue(250);
    range_row->addWidget(new QLabel(tr("Start"), panel));
    range_row->addWidget(start_spin_, 1);
    range_row->addWidget(new QLabel(tr("End"), panel));
    range_row->addWidget(end_spin_, 1);
    range_row->addWidget(reset);
    layout->addLayout(range_row);

    timeline_slider_ = new QSlider(Qt::Horizontal, panel);
    timeline_slider_->setRange(timeline_.frame_start, timeline_.frame_end);
    timeline_slider_->setValue(1);
    layout->addWidget(timeline_slider_);

    waveform_ = new AudioWaveformWidget(panel);
    layout->addWidget(waveform_);

    auto* sheet_header = new QHBoxLayout();
    sheet_header->setSpacing(4);
    auto* tracks_label = new QLabel(tr("DOPE SHEET"), panel);
    tracks_label->setObjectName(QStringLiteral("sectionLabel"));
    sheet_header->addWidget(tracks_label);
    sheet_header->addStretch(1);
    const auto make_key_button = [panel](const QString& text,
                                         const QString& tip) {
        auto* button = new QToolButton(panel);
        button->setText(text);
        button->setToolTip(tip);
        button->setAutoRaise(true);
        return button;
    };
    copy_key_button_ = make_key_button(tr("Copy"), tr("Copy the selected key"));
    paste_key_button_ =
        make_key_button(tr("Paste"), tr("Paste it at the current frame"));
    delete_key_button_ =
        make_key_button(tr("Del"), tr("Delete the selected key"));
    sheet_header->addWidget(copy_key_button_);
    sheet_header->addWidget(paste_key_button_);
    sheet_header->addWidget(delete_key_button_);
    layout->addLayout(sheet_header);

    dope_sheet_ = new DopeSheetWidget(panel);
    layout->addWidget(dope_sheet_, 1);

    connect(frame_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &MainWindow::on_frame_changed);
    connect(timeline_slider_, &QSlider::valueChanged, this,
            &MainWindow::on_timeline_slider);
    connect(start_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int value) {
                if (updating_widgets_) {
                    return;
                }
                timeline_.frame_start =
                    std::min(value, timeline_.frame_end);
                timeline_slider_->setRange(timeline_.frame_start,
                                           timeline_.frame_end);
            });
    connect(end_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int value) {
                if (updating_widgets_) {
                    return;
                }
                timeline_.frame_end = std::max(value, timeline_.frame_start);
                timeline_slider_->setRange(timeline_.frame_start,
                                           timeline_.frame_end);
            });
    connect(dope_sheet_, &DopeSheetWidget::frame_requested, this,
            &MainWindow::on_frame_changed);
    connect(dope_sheet_, &DopeSheetWidget::key_activated, this,
            &MainWindow::on_dope_key);
    connect(dope_sheet_, &DopeSheetWidget::row_activated, this,
            &MainWindow::on_dope_row);
    connect(copy_key_button_, &QToolButton::clicked, this,
            &MainWindow::copy_key);
    connect(paste_key_button_, &QToolButton::clicked, this,
            &MainWindow::paste_key);
    connect(delete_key_button_, &QToolButton::clicked, this,
            &MainWindow::delete_key);

    dock->setWidget(panel);
    addDockWidget(Qt::LeftDockWidgetArea, dock);
    dock_left_ = dock;
    rebuild_tracks_tree();
}

// ---------------------------------------------------------------------------
// Bottom dock: the five-panel MMD control strip
// ---------------------------------------------------------------------------

void MainWindow::build_bottom_dock() {
    auto* dock = new QDockWidget(tr("MMD Control Strip"), this);
    dock->setObjectName(QStringLiteral("mmdStrip"));
    dock->setAllowedAreas(Qt::BottomDockWidgetArea);
    dock->setFeatures(QDockWidget::DockWidgetMovable |
                      QDockWidget::DockWidgetFloatable);

    auto* container = new QWidget(dock);
    auto* row = new QHBoxLayout(container);
    row->setContentsMargins(8, 4, 8, 8);
    row->setSpacing(8);

    auto* interpolation = new PanelBox(tr("Interpolation Curve"),
                                       QColor(122, 108, 216), container);
    auto* model = new PanelBox(tr("Model Manipulation"), QColor(71, 114, 179),
                               container);
    auto* bone = new PanelBox(tr("Bone Manipulation"), QColor(95, 168, 138),
                              container);
    auto* face = new PanelBox(tr("Facial Manipulation"), QColor(201, 123, 155),
                              container);
    auto* view = new PanelBox(tr("View / Playback"), QColor(201, 162, 39),
                              container);

    build_interpolation_panel(interpolation->body());
    build_model_panel(model->body());
    build_bone_panel(bone->body());
    build_face_panel(face->body());
    build_view_panel(view->body());

    interpolation->setMinimumWidth(200);
    model->setMinimumWidth(175);
    bone->setMinimumWidth(300);
    face->setMinimumWidth(360);
    view->setMinimumWidth(190);
    for (PanelBox* box : {interpolation, model, bone, face, view}) {
        box->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    }

    row->addWidget(interpolation, 3);
    row->addWidget(model, 2);
    row->addWidget(bone, 4);
    row->addWidget(face, 5);
    row->addWidget(view, 2);

    container->setMinimumHeight(230);
    dock->setWidget(container);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    resizeDocks({dock}, {252}, Qt::Vertical);
}

void MainWindow::build_interpolation_panel(QVBoxLayout* layout) {
    QWidget* parent = layout->parentWidget();
    bezier_preview_ = new BezierPreviewWidget(parent);
    layout->addWidget(bezier_preview_);
    // Dragging a control handle writes the curve onto the selected key as it
    // moves, so the easing preview is the editor, not just a readout.
    connect(bezier_preview_, &BezierPreviewWidget::bezier_edited, this,
            &MainWindow::on_bezier_edited);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);
    const QString names[4] = {tr("Linear"), tr("Ease In"), tr("Ease Out"),
                              tr("Ease In-Out")};
    for (int i = 0; i < 4; ++i) {
        auto* button = new QPushButton(names[i], parent);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this,
                [this, i] { apply_bezier_preset(i); });
        grid->addWidget(button, i / 2, i % 2);
    }
    layout->addLayout(grid);
    layout->addStretch(1);
}

void MainWindow::build_model_panel(QVBoxLayout* layout) {
    QWidget* parent = layout->parentWidget();
    auto* load = new QPushButton(tr("Load PMX…"), parent);
    load->setObjectName(QStringLiteral("primaryButton"));
    load->setCursor(Qt::PointingHandCursor);
    connect(load, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open PMX"), QString(),
            tr("PMX model (*.pmx);;All files (*)"));
        if (!path.isEmpty()) {
            open_model(path);
        }
    });
    layout->addWidget(load);

    model_info_ = new QLabel(tr("No model loaded"), parent);
    model_info_->setObjectName(QStringLiteral("infoLabel"));
    model_info_->setWordWrap(true);
    model_info_->setMinimumHeight(38);
    layout->addWidget(model_info_);

    display_check_ = new QCheckBox(tr("Display"), parent);
    display_check_->setChecked(true);
    connect(display_check_, &QCheckBox::toggled, this,
            [this](bool on) { viewport_->set_show_model(on); });
    layout->addWidget(display_check_);

    ik_check_ = new QCheckBox(tr("Solve IK"), parent);
    ik_check_->setChecked(true);
    connect(ik_check_, &QCheckBox::toggled, this, [this](bool on) {
        doc_.set_ik_enabled(on);
        viewport_->update();
    });
    layout->addWidget(ik_check_);

    physics_check_ = new QCheckBox(tr("Physics"), parent);
    physics_check_->setChecked(true);
    connect(physics_check_, &QCheckBox::toggled, this, [this](bool on) {
        doc_.set_physics_enabled(on);
        viewport_->update();
    });
    layout->addWidget(physics_check_);

    auto* reset_physics = new QPushButton(tr("Reset Physics"), parent);
    connect(reset_physics, &QPushButton::clicked, this, [this] {
        doc_.reset_physics();
        viewport_->update();
        show_status(tr("Physics reset"));
    });
    layout->addWidget(reset_physics);
    layout->addStretch(1);
}

void MainWindow::build_bone_panel(QVBoxLayout* layout) {
    QWidget* parent = layout->parentWidget();

    bone_combo_ = new QComboBox(parent);
    bone_combo_->setEditable(true);
    bone_combo_->setInsertPolicy(QComboBox::NoInsert);
    if (bone_combo_->completer() != nullptr) {
        bone_combo_->completer()->setFilterMode(Qt::MatchContains);
        bone_combo_->completer()->setCompletionMode(
            QCompleter::PopupCompletion);
    }
    connect(bone_combo_, QOverload<int>::of(&QComboBox::activated), this,
            &MainWindow::on_bone_combo_changed);
    layout->addWidget(bone_combo_);

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(4);
    auto* select = new QPushButton(tr("Select"), parent);
    auto* rotate = new QPushButton(tr("Rotate"), parent);
    auto* move = new QPushButton(tr("Move"), parent);
    auto* reset = new QPushButton(tr("Reset Bone"), parent);
    for (QPushButton* button : {select, rotate, move, reset}) {
        buttons->addWidget(button);
    }
    layout->addLayout(buttons);

    connect(select, &QPushButton::clicked, this, [this] {
        on_bone_combo_changed(bone_combo_->currentIndex());
    });
    connect(rotate, &QPushButton::clicked, this,
            [this] { viewport_->set_handle_rotate(true); });
    connect(move, &QPushButton::clicked, this,
            [this] { viewport_->set_handle_rotate(false); });
    connect(reset, &QPushButton::clicked, this, &MainWindow::reset_bone);

    auto* axis_grid = new QGridLayout();
    axis_grid->setHorizontalSpacing(5);
    axis_grid->setVerticalSpacing(3);
    const QString axis_name[3] = {QStringLiteral("X"), QStringLiteral("Y"),
                                  QStringLiteral("Z")};
    for (int axis = 0; axis < 3; ++axis) {
        auto* label = new QLabel(axis_name[axis], parent);
        label->setObjectName(QStringLiteral("axisLabel"));
        label->setFixedWidth(12);
        bone_slider_[axis] = new QSlider(Qt::Horizontal, parent);
        bone_slider_[axis]->setRange(-1800, 1800);
        bone_slider_[axis]->setPageStep(50);
        bone_spin_[axis] = new QDoubleSpinBox(parent);
        bone_spin_[axis]->setRange(-180.0, 180.0);
        bone_spin_[axis]->setDecimals(1);
        bone_spin_[axis]->setSingleStep(1.0);
        bone_spin_[axis]->setFixedWidth(92);
        axis_grid->addWidget(label, axis, 0);
        axis_grid->addWidget(bone_slider_[axis], axis, 1);
        axis_grid->addWidget(bone_spin_[axis], axis, 2);
        connect(bone_slider_[axis], &QSlider::valueChanged, this,
                &MainWindow::on_bone_values_changed);
        connect(bone_spin_[axis],
                QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                &MainWindow::on_bone_values_changed);
    }
    layout->addLayout(axis_grid);

    auto* position_row = new QHBoxLayout();
    position_row->setSpacing(4);
    auto* position_label = new QLabel(tr("Pos"), parent);
    position_label->setObjectName(QStringLiteral("axisLabel"));
    position_row->addWidget(position_label);
    for (int axis = 0; axis < 3; ++axis) {
        bone_pos_spin_[axis] = new QDoubleSpinBox(parent);
        bone_pos_spin_[axis]->setRange(-100.0, 100.0);
        bone_pos_spin_[axis]->setDecimals(3);
        bone_pos_spin_[axis]->setSingleStep(0.05);
        bone_pos_spin_[axis]->setFixedWidth(70);
        position_row->addWidget(bone_pos_spin_[axis]);
        connect(bone_pos_spin_[axis],
                QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                &MainWindow::on_bone_values_changed);
    }
    position_row->addStretch(1);
    layout->addLayout(position_row);

    auto* register_button = new QPushButton(tr("Register Key"), parent);
    register_button->setObjectName(QStringLiteral("primaryButton"));
    connect(register_button, &QPushButton::clicked, this,
            &MainWindow::register_key);
    layout->addWidget(register_button);
    layout->addStretch(1);
}

void MainWindow::build_face_panel(QVBoxLayout* layout) {
    QWidget* parent = layout->parentWidget();
    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);

    const QString slot_names[4] = {tr("Eyes"), tr("Mouth"), tr("Brow"),
                                   tr("Other")};
    for (int slot = 0; slot < 4; ++slot) {
        auto* label = new QLabel(slot_names[slot], parent);
        label->setObjectName(QStringLiteral("slotLabel"));
        label->setFixedWidth(42);
        morph_combo_[slot] = new QComboBox(parent);
        morph_combo_[slot]->setMinimumWidth(80);
        auto* previous = new QToolButton(parent);
        previous->setText(QStringLiteral("<<"));
        previous->setAutoRaise(true);
        auto* next = new QToolButton(parent);
        next->setText(QStringLiteral(">>"));
        next->setAutoRaise(true);
        morph_slider_[slot] = new QSlider(Qt::Horizontal, parent);
        morph_slider_[slot]->setRange(0, 100);
        // A slider's default minimum is 84px; the four facial rows need the
        // room for their combo boxes and Reset buttons instead.
        morph_slider_[slot]->setMinimumWidth(40);
        morph_value_[slot] = new QLabel(QStringLiteral("0%"), parent);
        morph_value_[slot]->setFixedWidth(34);
        auto* reset = new QToolButton(parent);
        reset->setText(tr("Reset"));
        reset->setAutoRaise(true);
        reset->setMinimumWidth(56);

        grid->addWidget(label, slot, 0);
        grid->addWidget(morph_combo_[slot], slot, 1);
        grid->addWidget(previous, slot, 2);
        grid->addWidget(next, slot, 3);
        grid->addWidget(morph_slider_[slot], slot, 4);
        grid->addWidget(morph_value_[slot], slot, 5);
        grid->addWidget(reset, slot, 6);

        connect(previous, &QToolButton::clicked, this,
                [this, slot] { step_morph_slot(slot, -1); });
        connect(next, &QToolButton::clicked, this,
                [this, slot] { step_morph_slot(slot, 1); });
        connect(morph_combo_[slot],
                QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { on_morph_changed(); });
        connect(morph_slider_[slot], &QSlider::valueChanged, this,
                [this](int) { on_morph_changed(); });
        connect(reset, &QToolButton::clicked, this,
                [this, slot] { morph_slider_[slot]->setValue(0); });
    }
    grid->setColumnStretch(1, 3);
    grid->setColumnStretch(4, 4);
    layout->addLayout(grid);
    layout->addStretch(1);
}

void MainWindow::build_view_panel(QVBoxLayout* layout) {
    QWidget* parent = layout->parentWidget();
    auto* camera_grid = new QGridLayout();
    camera_grid->setHorizontalSpacing(4);
    camera_grid->setVerticalSpacing(4);
    const QString presets[6] = {tr("Front"), tr("Back"),  tr("Top"),
                                tr("Left"),  tr("Right"), tr("VMD Cam")};
    for (int i = 0; i < 6; ++i) {
        auto* button = new QPushButton(presets[i], parent);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this, [this, i] {
            ms::Camera& camera = viewport_->camera();
            switch (i) {
                case 0: camera.set_view_front(); break;
                case 1: camera.set_view_back(); break;
                case 2: camera.set_view_top(); break;
                case 3: camera.set_view_left(); break;
                case 4: camera.set_view_right(); break;
                default:
                    if (doc_.has_motion() &&
                        ms::apply_camera_clip(doc_.clip(),
                                             timeline_.current_frame, camera)) {
                        show_status(tr("Camera driven by the VMD track"));
                    } else {
                        show_status(tr("No VMD camera track loaded"));
                    }
                    break;
            }
            viewport_->update();
        });
        camera_grid->addWidget(button, i / 2, i % 2);
    }
    layout->addLayout(camera_grid);

    auto* playback_row = new QHBoxLayout();
    playback_row->setSpacing(5);
    strip_play_button_ = new QToolButton(parent);
    strip_play_button_->setText(tr("Play"));
    strip_play_button_->setCheckable(true);
    strip_play_button_->setMinimumWidth(58);
    connect(strip_play_button_, &QToolButton::toggled, this,
            &MainWindow::set_playing);
    playback_row->addWidget(strip_play_button_);

    loop_check_ = new QCheckBox(tr("Loop"), parent);
    loop_check_->setChecked(timeline_.loop);
    connect(loop_check_, &QCheckBox::toggled, this,
            [this](bool on) { timeline_.loop = on; });
    playback_row->addWidget(loop_check_);
    playback_row->addStretch(1);
    layout->addLayout(playback_row);

    auto* fps_row = new QHBoxLayout();
    fps_row->addWidget(new QLabel(tr("FPS"), parent));
    fps_combo_ = new QComboBox(parent);
    fps_combo_->addItem(QStringLiteral("24"));
    fps_combo_->addItem(QStringLiteral("30"));
    fps_combo_->addItem(QStringLiteral("60"));
    fps_combo_->setCurrentText(QStringLiteral("30"));
    connect(fps_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
                if (updating_widgets_) {
                    return;
                }
                timeline_.fps = fps_combo_->currentText().toFloat();
                waveform_->set_playhead(timeline_.current_frame,
                                        static_cast<double>(timeline_.fps));
            });
    fps_row->addWidget(fps_combo_, 1);
    layout->addLayout(fps_row);

    auto* volume_row = new QHBoxLayout();
    volume_row->addWidget(new QLabel(tr("Vol"), parent));
    volume_slider_ = new QSlider(Qt::Horizontal, parent);
    volume_slider_->setRange(0, 100);
    volume_slider_->setValue(80);
    connect(volume_slider_, &QSlider::valueChanged, this, [this](int value) {
        audio_.set_volume(static_cast<float>(value) / 100.0f);
    });
    volume_row->addWidget(volume_slider_, 1);
    layout->addLayout(volume_row);
    layout->addStretch(1);
}

// ---------------------------------------------------------------------------
// Documents
// ---------------------------------------------------------------------------

bool MainWindow::open_model(const QString& path) {
    std::string error;
    if (!doc_.load_model(path.toStdString(), error)) {
        QMessageBox::warning(this, tr("Open PMX"),
                             tr("Could not load %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }
    doc_.set_ik_enabled(ik_check_ == nullptr || ik_check_->isChecked());
    doc_.set_physics_enabled(physics_check_ == nullptr ||
                             physics_check_->isChecked());

    viewport_->model_changed();
    rebuild_bone_combo();
    rebuild_morph_combos();
    refresh_bone_panel();
    rebuild_tracks_tree();
    set_frame_end_from_clip();
    apply_frame(timeline_.current_frame, 0.0f);
    update_status();
    show_status(tr("Loaded %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::open_motion(const QString& path) {
    std::string error;
    if (!doc_.load_motion(path.toStdString(), error)) {
        QMessageBox::warning(this, tr("Open VMD"),
                             tr("Could not load %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }
    if (doc_.clip().fps > 0.0f) {
        timeline_.fps = doc_.clip().fps;
        updating_widgets_ = true;
        fps_combo_->setCurrentText(
            QString::number(static_cast<int>(std::lround(timeline_.fps))));
        updating_widgets_ = false;
    }
    set_frame_end_from_clip();
    rebuild_tracks_tree();
    apply_frame(timeline_.current_frame, 0.0f);
    update_status();
    show_status(tr("Loaded motion %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::open_audio(const QString& path) {
    if (!audio_.load(path.toStdString())) {
        QMessageBox::warning(
            this, tr("Open audio"),
            tr("Could not decode %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    audio_path_ = path.toStdString();
    envelope_ = ms::compute_envelope(audio_.clip().samples,
                                     audio_.clip().sample_rate,
                                     static_cast<double>(timeline_.fps));
    waveform_->set_envelope(envelope_);
    waveform_->set_playhead(timeline_.current_frame,
                            static_cast<double>(timeline_.fps));
    audio_.set_volume(static_cast<float>(volume_slider_->value()) / 100.0f);
    show_status(tr("Loaded audio %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::open_project(const QString& path) {
    ms::Project project;
    std::string error;
    if (!ms::load_project(path.toStdString(), project, error)) {
        QMessageBox::warning(this, tr("Open project"),
                             tr("Could not load %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }

    const QDir base = QFileInfo(path).absoluteDir();
    const auto resolve = [&base](const std::string& stored) -> QString {
        if (stored.empty()) {
            return QString();
        }
        const QString value = to_qstring(stored);
        return QFileInfo(value).isAbsolute() ? value
                                             : base.absoluteFilePath(value);
    };

    const QString model_path = resolve(project.model_path);
    if (!model_path.isEmpty()) {
        open_model(model_path);
    }
    const QString motion_path = resolve(project.motion_path);
    if (!motion_path.isEmpty()) {
        open_motion(motion_path);
    }
    const QString audio_path = resolve(project.audio_path);
    if (!audio_path.isEmpty()) {
        open_audio(audio_path);
    }

    timeline_.frame_start = project.frame_start;
    timeline_.frame_end = std::max(project.frame_start, project.frame_end);
    timeline_.fps = project.fps > 0.0f ? project.fps : 30.0f;
    timeline_.loop = project.loop;
    timeline_.current_frame = project.current_frame;

    ms::Camera& camera = viewport_->camera();
    camera.target = project.camera.target;
    camera.distance = project.camera.distance;
    camera.yaw = project.camera.yaw;
    camera.pitch = project.camera.pitch;
    camera.roll = project.camera.roll;
    camera.fov_y = project.camera.fov_y;
    camera.orthographic = project.camera.orthographic;

    updating_widgets_ = true;
    ik_check_->setChecked(project.ik_enabled);
    physics_check_->setChecked(project.physics_enabled);
    loop_check_->setChecked(project.loop);
    fps_combo_->setCurrentText(
        QString::number(static_cast<int>(std::lround(timeline_.fps))));
    updating_widgets_ = false;
    doc_.set_ik_enabled(project.ik_enabled);
    doc_.set_physics_enabled(project.physics_enabled);

    if (doc_.valid()) {
        for (const ms::ProjectMorphWeight& weight : project.morphs) {
            const int index = doc_.morphs().find(weight.name);
            if (index >= 0) {
                doc_.morphs().set_weight(index, weight.weight);
            }
        }
        for (const ms::ProjectBonePose& pose : project.bones) {
            const int bone = doc_.model().skeleton.find_bone(pose.name);
            if (bone >= 0) {
                ms::Transform delta;
                delta.position = pose.position;
                delta.rotation = pose.rotation;
                delta.scale = pose.scale;
                doc_.set_bone_delta(bone, delta);
            }
        }
        doc_.evaluate();
    }

    if (scene2d_.load_from_project(project)) {
        if (!scene2d_.scene().empty() && scene2d_.selected() < 0) {
            scene2d_.select(0);
        }
        viewport_->scene_2d_changed();
        refresh_2d_dock();
        set_mode_2d(project.editor_mode == "2d");
    }

    refresh_morph_panels();
    refresh_bone_panel();
    rebuild_tracks_tree();
    update_frame_widgets();
    apply_frame(timeline_.current_frame, 0.0f);
    viewport_->update();
    update_status();
    show_status(tr("Opened %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::save_project(const QString& path) {
    ms::Project project;
    project.model_path = doc_.source_path();
    project.motion_path = doc_.motion_path();
    project.audio_path = audio_path_;
    project.frame_start = timeline_.frame_start;
    project.frame_end = timeline_.frame_end;
    project.fps = timeline_.fps;
    project.current_frame = timeline_.current_frame;
    project.loop = timeline_.loop;

    const ms::Camera& camera = viewport_->camera();
    project.camera.target = camera.target;
    project.camera.distance = camera.distance;
    project.camera.yaw = camera.yaw;
    project.camera.pitch = camera.pitch;
    project.camera.roll = camera.roll;
    project.camera.fov_y = camera.fov_y;
    project.camera.orthographic = camera.orthographic;

    project.ik_enabled = ik_check_->isChecked();
    project.physics_enabled = physics_check_->isChecked();
    project.editor_mode = mode_2d_ ? "2d" : "3d";
    scene2d_.store_to_project(project);

    if (doc_.valid()) {
        const std::vector<float>& weights = doc_.morphs().weights();
        const std::vector<ms::MorphTarget>& targets = doc_.morphs().targets();
        for (std::size_t i = 0; i < weights.size(); ++i) {
            if (weights[i] != 0.0f) {
                ms::ProjectMorphWeight entry;
                entry.name = targets[i].name;
                entry.weight = weights[i];
                project.morphs.push_back(entry);
            }
        }
        const std::vector<ms::Bone>& bones = doc_.model().skeleton.bones();
        for (std::size_t i = 0; i < bones.size(); ++i) {
            const ms::Transform delta =
                doc_.bone_delta(static_cast<int>(i));
            if (delta.position == ms::vec3(0.0f) &&
                delta.rotation == ms::vec3(0.0f) &&
                delta.scale == ms::vec3(1.0f)) {
                continue;
            }
            ms::ProjectBonePose entry;
            entry.name = bones[i].name;
            entry.position = delta.position;
            entry.rotation = delta.rotation;
            entry.scale = delta.scale;
            project.bones.push_back(entry);
        }
    }

    std::string error;
    if (!ms::save_project(path.toStdString(), project, error)) {
        QMessageBox::warning(this, tr("Save project"),
                             tr("Could not write %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }
    show_status(tr("Saved %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::select_bone(const QString& name_or_index) {
    if (!doc_.valid()) {
        return false;
    }
    const std::vector<ms::Bone>& bones = doc_.model().skeleton.bones();
    const QString wanted = name_or_index.trimmed();
    bool numeric = false;
    const int index = wanted.toInt(&numeric);
    if (numeric) {
        if (index < 0 || index >= static_cast<int>(bones.size())) {
            return false;
        }
        on_bone_combo_changed(index);
        return true;
    }
    for (std::size_t i = 0; i < bones.size(); ++i) {
        if (to_qstring(bones[i].name).compare(wanted, Qt::CaseInsensitive) == 0 ||
            to_qstring(bones[i].display_name())
                    .compare(wanted, Qt::CaseInsensitive) == 0) {
            on_bone_combo_changed(static_cast<int>(i));
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

void MainWindow::on_tick() {
    if (!playing_) {
        return;
    }
    const double dt = static_cast<double>(clock_.restart()) / 1000.0;
    audio_.update(dt);
    const float frame = timeline_.advance(static_cast<float>(dt));
    apply_frame(frame, static_cast<float>(dt));
    update_frame_widgets();
}

void MainWindow::on_frame_changed(int frame) {
    if (updating_widgets_) {
        return;
    }
    timeline_.set_frame(static_cast<float>(frame));
    apply_frame(timeline_.current_frame, 0.0f);
    update_frame_widgets();
    if (waveform_ != nullptr) {
        waveform_->set_playhead(timeline_.current_frame,
                                static_cast<double>(timeline_.fps));
    }
}

void MainWindow::on_timeline_slider(int value) {
    if (updating_widgets_) {
        return;
    }
    on_frame_changed(value);
}

void MainWindow::toggle_play() {
    set_playing(!playing_);
}

void MainWindow::set_playing(bool playing) {
    playing_ = playing;
    timeline_.playing = playing;
    if (playing_) {
        if (audio_.clip().valid()) {
            const double seconds =
                static_cast<double>(timeline_.current_frame) /
                static_cast<double>(timeline_.fps);
            audio_.seek_seconds(seconds);
            audio_.play();
        }
        clock_.restart();
        play_timer_->start();
    } else {
        audio_.pause();
        play_timer_->stop();
    }
    update_frame_widgets();
}

void MainWindow::apply_frame(float frame, float dt) {
    if (mode_2d_) {
        scene2d_.apply_frame(frame);
        viewport_->set_frame_2d(static_cast<int>(std::lround(frame)));
        viewport_->set_frame_range_2d(timeline_.frame_start,
                                      timeline_.frame_end);
    }
    if (doc_.valid()) {
        if (doc_.has_motion()) {
            doc_.apply_animation(frame);
        }
        if (doc_.has_physics() && doc_.physics_enabled()) {
            doc_.step(dt);
        } else if (!doc_.has_motion()) {
            doc_.evaluate();
        }
    }
    // The HUD and the status line both report the current frame and pose.
    viewport_->refresh_overlays();
    update_status();
    viewport_->update();
}

void MainWindow::update_frame_widgets() {
    updating_widgets_ = true;
    const int frame =
        static_cast<int>(std::lround(timeline_.current_frame));
    frame_spin_->setValue(frame);
    timeline_slider_->setValue(frame);
    start_spin_->setValue(timeline_.frame_start);
    end_spin_->setValue(timeline_.frame_end);
    if (play_button_ != nullptr) {
        play_button_->setText(playing_ ? tr("Pause") : tr("Play"));
    }
    if (strip_play_button_ != nullptr) {
        QSignalBlocker blocker(strip_play_button_);
        strip_play_button_->setChecked(playing_);
        strip_play_button_->setText(playing_ ? tr("Pause") : tr("Play"));
    }
    if (waveform_ != nullptr) {
        waveform_->set_playhead(timeline_.current_frame,
                                static_cast<double>(timeline_.fps));
    }
    if (dope_sheet_ != nullptr) {
        dope_sheet_->set_current_frame(frame);
    }
    updating_widgets_ = false;
}

void MainWindow::set_frame_end_from_clip() {
    int end = 250;
    if (doc_.has_motion()) {
        end = std::max(1, doc_.clip().frame_end());
    }
    for (const ms::Layer2DTrack& track : scene2d_.tracks()) {
        end = std::max(end, track.frame_end());
    }
    timeline_.frame_end = std::max(timeline_.frame_start, end);
    timeline_slider_->setRange(timeline_.frame_start, timeline_.frame_end);
    updating_widgets_ = true;
    end_spin_->setValue(timeline_.frame_end);
    start_spin_->setValue(timeline_.frame_start);
    updating_widgets_ = false;
}

// ---------------------------------------------------------------------------
// Bone manipulation
// ---------------------------------------------------------------------------

int MainWindow::current_bone() const {
    if (!doc_.valid()) {
        return -1;
    }
    const int bone = doc_.selected_bone();
    return (bone >= 0 && bone < static_cast<int>(doc_.model().skeleton.size()))
               ? bone
               : -1;
}

void MainWindow::on_bone_combo_changed(int index) {
    if (updating_widgets_ || !doc_.valid() || index < 0 ||
        index >= static_cast<int>(doc_.model().skeleton.size())) {
        return;
    }
    doc_.select_bone(index);
    viewport_->set_selected_bone(index);
    refresh_bone_panel();
    update_status();
}

void MainWindow::on_bone_selected(int bone) {
    doc_.select_bone(bone);
    refresh_bone_panel();
    update_status();
}

void MainWindow::refresh_bone_panel() {
    if (bone_combo_ == nullptr) {
        return;
    }
    const int bone = current_bone();
    updating_widgets_ = true;
    if (bone >= 0 && bone < bone_combo_->count()) {
        bone_combo_->setCurrentIndex(bone);
        const ms::Transform delta = doc_.bone_delta(bone);
        for (int axis = 0; axis < 3; ++axis) {
            const double degrees =
                static_cast<double>(delta.rotation[axis]);
            bone_slider_[axis]->setValue(
                static_cast<int>(std::lround(degrees * 10.0)));
            bone_spin_[axis]->setValue(degrees);
            bone_pos_spin_[axis]->setValue(
                static_cast<double>(delta.position[axis]));
        }
    } else {
        for (int axis = 0; axis < 3; ++axis) {
            bone_slider_[axis]->setValue(0);
            bone_spin_[axis]->setValue(0.0);
            bone_pos_spin_[axis]->setValue(0.0);
        }
    }
    updating_widgets_ = false;
}

void MainWindow::on_bone_values_changed() {
    if (updating_widgets_ || !doc_.valid()) {
        return;
    }
    const int bone = current_bone();
    if (bone < 0) {
        return;
    }
    ms::Transform delta = doc_.bone_delta(bone);
    for (int axis = 0; axis < 3; ++axis) {
        if (sender() == bone_slider_[axis]) {
            delta.rotation[axis] = static_cast<float>(
                static_cast<double>(bone_slider_[axis]->value()) / 10.0);
        } else if (sender() == bone_spin_[axis]) {
            delta.rotation[axis] =
                static_cast<float>(bone_spin_[axis]->value());
        }
        delta.position[axis] =
            static_cast<float>(bone_pos_spin_[axis]->value());
    }
    doc_.set_bone_delta(bone, delta);

    updating_widgets_ = true;
    for (int axis = 0; axis < 3; ++axis) {
        const double degrees = static_cast<double>(delta.rotation[axis]);
        bone_slider_[axis]->setValue(
            static_cast<int>(std::lround(degrees * 10.0)));
        bone_spin_[axis]->setValue(degrees);
    }
    updating_widgets_ = false;
    viewport_->update();
    update_status();
}

void MainWindow::on_pose_edited() {
    refresh_bone_panel();
    update_status();
}

void MainWindow::reset_bone() {
    const int bone = current_bone();
    if (bone < 0) {
        return;
    }
    doc_.set_bone_delta(bone, ms::Transform{});
    refresh_bone_panel();
    viewport_->update();
    show_status(tr("Bone reset"));
}

void MainWindow::register_key() {
    const int bone = current_bone();
    if (bone < 0) {
        show_status(tr("Load a model first"));
        return;
    }
    doc_.ensure_clip();
    const std::string& name = doc_.model().skeleton.bone(bone).name;
    ms::BoneTrack& track = doc_.clip().bone(name);
    const ms::Transform delta = doc_.bone_delta(bone);
    const int frame = static_cast<int>(std::lround(timeline_.current_frame));

    ms::BoneKey key;
    key.frame = frame;
    key.translation = delta.position;
    key.rotation = ms::euler_degrees_to_quat(delta.rotation);
    key.bezier_x = pending_bezier_;
    key.bezier_y = pending_bezier_;
    key.bezier_z = pending_bezier_;
    key.bezier_rot = pending_bezier_;

    bool replaced = false;
    for (ms::BoneKey& existing : track.keys) {
        if (existing.frame == frame) {
            existing = key;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        track.keys.push_back(key);
    }
    track.sort_keys();
    rebuild_tracks_tree();
    show_status(tr("Registered %1 key at frame %2")
                    .arg(to_qstring(doc_.model().skeleton.bone(bone).display_name()))
                    .arg(frame));
}

// ---------------------------------------------------------------------------
// Facial manipulation
// ---------------------------------------------------------------------------

int MainWindow::selected_morph(int slot) const {
    if (slot < 0 || slot > 3 || morph_combo_[slot] == nullptr) {
        return -1;
    }
    const int index = morph_combo_[slot]->currentIndex();
    if (index < 0 || index >= static_cast<int>(morph_indices_[slot].size())) {
        return -1;
    }
    return morph_indices_[slot][static_cast<std::size_t>(index)];
}

void MainWindow::set_morph_slot(int slot, int combo_index) {
    if (slot < 0 || slot > 3 || morph_combo_[slot] == nullptr ||
        morph_combo_[slot]->count() == 0) {
        return;
    }
    const int count = morph_combo_[slot]->count();
    const int wrapped = ((combo_index % count) + count) % count;
    morph_combo_[slot]->setCurrentIndex(wrapped);
}

void MainWindow::step_morph_slot(int slot, int delta) {
    if (slot < 0 || slot > 3 || morph_combo_[slot] == nullptr) {
        return;
    }
    set_morph_slot(slot, morph_combo_[slot]->currentIndex() + delta);
}

void MainWindow::on_morph_changed() {
    if (updating_widgets_ || !doc_.valid()) {
        return;
    }
    for (int slot = 0; slot < 4; ++slot) {
        const int index = selected_morph(slot);
        if (index < 0) {
            continue;
        }
        const int percent = morph_slider_[slot]->value();
        doc_.morphs().set_weight(index, static_cast<float>(percent) / 100.0f);
        morph_value_[slot]->setText(QStringLiteral("%1%").arg(percent));
    }
    doc_.evaluate();
    viewport_->update();
}

void MainWindow::refresh_morph_panels() {
    updating_widgets_ = true;
    for (int slot = 0; slot < 4; ++slot) {
        if (morph_slider_[slot] == nullptr) {
            continue;
        }
        const int index = selected_morph(slot);
        int percent = 0;
        if (index >= 0 &&
            index < static_cast<int>(doc_.morphs().weights().size())) {
            percent = static_cast<int>(std::lround(
                static_cast<double>(doc_.morphs().weights()[static_cast<std::size_t>(index)]) *
                100.0));
        }
        morph_slider_[slot]->setValue(percent);
        morph_value_[slot]->setText(QStringLiteral("%1%").arg(percent));
    }
    updating_widgets_ = false;
}

// ---------------------------------------------------------------------------
// Interpolation presets
// ---------------------------------------------------------------------------

void MainWindow::apply_bezier_preset(int which) {
    pending_bezier_ = preset_bezier(which);
    bezier_preview_->set_bezier(pending_bezier_);
    apply_bezier_to_selected_key();
}

void MainWindow::on_bezier_edited(const ms::Bezier& bezier) {
    pending_bezier_ = bezier;
    apply_bezier_to_selected_key();
}

void MainWindow::apply_bezier_to_selected_key() {
    if (mode_2d_) {
        const ms::Layer2D* layer = scene2d_.scene().find(scene2d_.selected());
        if (layer == nullptr) {
            return;
        }
        ms::Layer2DTrack* track = scene2d_.find_track(layer->name);
        if (track == nullptr) {
            return;
        }
        const int frame =
            static_cast<int>(std::lround(timeline_.current_frame));
        int updated = 0;
        for (ms::Vec2Key& key : track->position.keys) {
            if (key.frame == frame) {
                key.bezier = pending_bezier_;
                ++updated;
            }
        }
        for (ms::Vec2Key& key : track->scale.keys) {
            if (key.frame == frame) {
                key.bezier = pending_bezier_;
                ++updated;
            }
        }
        for (ms::FloatKey& key : track->rotation.keys) {
            if (key.frame == frame) {
                key.bezier = pending_bezier_;
                ++updated;
            }
        }
        for (ms::FloatKey& key : track->opacity.keys) {
            if (key.frame == frame) {
                key.bezier = pending_bezier_;
                ++updated;
            }
        }
        if (updated > 0) {
            scene2d_.apply_frame(timeline_.current_frame);
            viewport_->update();
            show_status(tr("Updated 2D easing at frame %1").arg(frame));
        }
        return;
    }
    const int bone = current_bone();
    if (bone < 0 || !doc_.has_motion()) {
        return;
    }
    const std::string& name = doc_.model().skeleton.bone(bone).name;
    if (doc_.clip().find_bone(name) == nullptr) {
        return;
    }
    const int frame = static_cast<int>(std::lround(timeline_.current_frame));
    ms::BoneTrack& track = doc_.clip().bone(name);
    for (ms::BoneKey& key : track.keys) {
        if (key.frame != frame) {
            continue;
        }
        key.bezier_x = pending_bezier_;
        key.bezier_y = pending_bezier_;
        key.bezier_z = pending_bezier_;
        key.bezier_rot = pending_bezier_;
        show_status(tr("Updated interpolation at frame %1").arg(frame));
        break;
    }
}

// ---------------------------------------------------------------------------
// Trees and combos
// ---------------------------------------------------------------------------

void MainWindow::rebuild_tracks_tree() {
    // The track list is the dope sheet now: it is rebuilt from whichever
    // document the current mode edits.
    refresh_dope_sheet();
}

void MainWindow::rebuild_bone_combo() {
    if (bone_combo_ == nullptr) {
        return;
    }
    updating_widgets_ = true;
    bone_combo_->clear();
    if (doc_.valid()) {
        const std::vector<ms::Bone>& bones = doc_.model().skeleton.bones();
        for (const ms::Bone& bone : bones) {
            bone_combo_->addItem(to_qstring(bone.display_name()));
        }
        if (!bones.empty()) {
            const int selected = std::max(0, doc_.selected_bone());
            bone_combo_->setCurrentIndex(selected);
        }
    }
    updating_widgets_ = false;
}

void MainWindow::rebuild_morph_combos() {
    updating_widgets_ = true;
    for (int slot = 0; slot < 4; ++slot) {
        morph_indices_[slot].clear();
        if (morph_combo_[slot] != nullptr) {
            morph_combo_[slot]->clear();
        }
    }
    if (doc_.valid()) {
        const std::vector<ms::MorphTarget>& targets = doc_.morphs().targets();
        for (std::size_t i = 0; i < targets.size(); ++i) {
            const int slot = morph_slot(targets[i]);
            morph_indices_[slot].push_back(static_cast<int>(i));
            if (morph_combo_[slot] != nullptr) {
                morph_combo_[slot]->addItem(
                    to_qstring(targets[i].display_name()));
            }
        }
    }
    for (int slot = 0; slot < 4; ++slot) {
        const bool has_morphs = !morph_indices_[slot].empty();
        if (morph_combo_[slot] != nullptr) {
            morph_combo_[slot]->setEnabled(has_morphs);
        }
        if (morph_slider_[slot] != nullptr) {
            morph_slider_[slot]->setEnabled(has_morphs);
        }
    }
    updating_widgets_ = false;
    refresh_morph_panels();
}

// ---------------------------------------------------------------------------
// Status
// ---------------------------------------------------------------------------

void MainWindow::update_status() {
    update_pills();
    if (model_info_ == nullptr) {
        return;
    }
    if (!doc_.valid()) {
        model_info_->setText(mode_2d_ ? tr("2D cutout scene")
                                      : tr("No model loaded"));
        if (status_label_ != nullptr) {
            status_label_->setText(
                mode_2d_ ? tr("2D  ·  frame %1 / %2  ·  %3 layers")
                               .arg(static_cast<int>(
                                   std::lround(timeline_.current_frame)))
                               .arg(timeline_.frame_end)
                               .arg(static_cast<qulonglong>(
                                   scene2d_.scene().size()))
                         : tr("No model"));
        }
        return;
    }
    const ms::Model& model = doc_.model();
    const QString name = model.name.empty()
                             ? QFileInfo(to_qstring(doc_.source_path())).fileName()
                             : to_qstring(model.name);
    model_info_->setText(
        tr("%1\n%2 verts · %3 bones · %4 materials · %5 morphs")
            .arg(name)
            .arg(static_cast<qulonglong>(model.mesh.vertices.size()))
            .arg(static_cast<qulonglong>(model.skeleton.size()))
            .arg(static_cast<qulonglong>(model.materials.size()))
            .arg(static_cast<qulonglong>(model.morphs.size())));

    if (status_label_ != nullptr) {
        const int bone = current_bone();
        const QString bone_name =
            bone >= 0 ? to_qstring(model.skeleton.bone(bone).display_name())
                      : tr("(none)");
        status_label_->setText(
            tr("%1  ·  frame %2 / %3  ·  bone %4  ·  %5 fps%6")
                .arg(name)
                .arg(static_cast<int>(std::lround(timeline_.current_frame)))
                .arg(timeline_.frame_end)
                .arg(bone_name)
                .arg(static_cast<int>(std::lround(timeline_.fps)))
                .arg(doc_.has_motion() ? tr("  ·  motion loaded") : QString()));
    }
}

void MainWindow::show_status(const QString& message) {
    statusBar()->showMessage(message, 4000);
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

void MainWindow::export_png() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export PNG"), QStringLiteral("frame.png"),
        tr("PNG image (*.png)"));
    if (path.isEmpty()) {
        return;
    }
    const QImage image = viewport_->grab_frame();
    if (image.isNull() || !image.save(path, "PNG")) {
        QMessageBox::warning(this, tr("Export PNG"),
                             tr("Could not write %1").arg(path));
        return;
    }
    show_status(tr("Exported %1").arg(QFileInfo(path).fileName()));
}

void MainWindow::export_gif() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export GIF"), QStringLiteral("animation.gif"),
        tr("Animated GIF (*.gif)"));
    if (path.isEmpty()) {
        return;
    }
    export_gif_to(path);
}

bool MainWindow::export_gif_to(const QString& path) {
    if (path.isEmpty()) {
        return false;
    }
    set_playing(false);
    const int start = timeline_.frame_start;
    const int end = timeline_.frame_end;
    if (end < start) {
        return false;
    }
    const QImage first = viewport_->grab_frame();
    if (first.isNull()) {
        QMessageBox::warning(this, tr("Export GIF"),
                             tr("The viewport is not ready to render"));
        return false;
    }

    // Ghosts are a drawing aid, not part of the render: hide them for the
    // capture and put them back afterwards.
    const ms::OnionSkinSettings saved_onion = viewport_->onion_skin();
    viewport_->set_onion_skin(false, 0, 0, 0.0f);

    ms::GifWriter writer;
    if (!writer.begin(path.toStdString(), first.width(), first.height(),
                      ms::gif_delay_centiseconds(timeline_.fps))) {
        viewport_->set_onion_skin(saved_onion.enabled, saved_onion.prev_frames,
                                  saved_onion.next_frames, saved_onion.opacity);
        QMessageBox::warning(this, tr("Export GIF"),
                             tr("Could not write %1").arg(path));
        return false;
    }

    QProgressDialog progress(tr("Exporting GIF…"), tr("Cancel"), 0,
                             end - start + 1, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    bool cancelled = false;
    for (int frame = start; frame <= end; ++frame) {
        progress.setValue(frame - start);
        QApplication::processEvents();
        if (progress.wasCanceled()) {
            cancelled = true;
            break;
        }
        timeline_.set_frame(static_cast<float>(frame));
        apply_frame(timeline_.current_frame, 0.0f);
        const QImage image =
            viewport_->grab_frame().convertToFormat(QImage::Format_RGBA8888);
        if (!image.isNull()) {
            writer.append(image.constBits(), image.width(), image.height());
        }
    }
    writer.finish();
    viewport_->set_onion_skin(saved_onion.enabled, saved_onion.prev_frames,
                              saved_onion.next_frames, saved_onion.opacity);
    progress.setValue(end - start + 1);
    update_frame_widgets();
    show_status(cancelled
                    ? tr("GIF export cancelled")
                    : tr("Exported %1").arg(QFileInfo(path).fileName()));
    return !cancelled;
}

// ---------------------------------------------------------------------------
// Dope sheet and keyframe editing
// ---------------------------------------------------------------------------

void MainWindow::refresh_dope_sheet() {
    if (dope_sheet_ == nullptr) {
        return;
    }
    if (mode_2d_) {
        dope_sheet_->set_layer_tracks(&scene2d_.tracks());
    } else {
        dope_sheet_->set_clip(doc_.has_motion() ? &doc_.clip() : nullptr);
    }
    dope_sheet_->set_frame_range(timeline_.frame_start, timeline_.frame_end);
    dope_sheet_->set_current_frame(
        static_cast<int>(std::lround(timeline_.current_frame)));
    const bool has_key = dope_sheet_->has_selection();
    if (copy_key_button_ != nullptr) {
        copy_key_button_->setEnabled(has_key);
        delete_key_button_->setEnabled(has_key);
    }
    if (paste_key_button_ != nullptr) {
        paste_key_button_->setEnabled(clipboard_kind_ >= 0);
    }
}

void MainWindow::on_dope_key(int row, int frame) {
    Q_UNUSED(row);
    const DopeSheetRow* row_data = dope_sheet_->selected_row_data();
    if (row_data == nullptr) {
        return;
    }
    if (row_data->kind == DopeKind::Bone && doc_.valid()) {
        const int bone = doc_.model().skeleton.find_bone(row_data->track);
        if (bone >= 0) {
            on_bone_combo_changed(bone);
        }
    } else if (row_data->kind == DopeKind::Layer2D) {
        const std::vector<ms::Layer2D>& layers = scene2d_.scene().layers();
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (layers[i].name == row_data->track) {
                scene2d_.select(static_cast<ms::LayerId>(i));
                refresh_2d_dock();
                break;
            }
        }
    }
    refresh_dope_sheet();
    show_status(tr("Key at frame %1 · %2").arg(frame).arg(row_data->label));
}

void MainWindow::on_dope_row(int row) {
    Q_UNUSED(row);
    const DopeSheetRow* row_data = dope_sheet_->selected_row_data();
    if (row_data == nullptr) {
        return;
    }
    if (row_data->kind == DopeKind::Bone && doc_.valid()) {
        const int bone = doc_.model().skeleton.find_bone(row_data->track);
        if (bone >= 0) {
            on_bone_combo_changed(bone);
        }
    } else if (row_data->kind == DopeKind::Layer2D) {
        const std::vector<ms::Layer2D>& layers = scene2d_.scene().layers();
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (layers[i].name == row_data->track) {
                scene2d_.select(static_cast<ms::LayerId>(i));
                refresh_2d_dock();
                break;
            }
        }
    }
    refresh_dope_sheet();
}

void MainWindow::copy_key() {
    const DopeSheetRow* row_data =
        (dope_sheet_ != nullptr) ? dope_sheet_->selected_row_data() : nullptr;
    if (row_data == nullptr) {
        show_status(tr("Select a key in the dope sheet first"));
        return;
    }
    const int frame = dope_sheet_->selected_frame();
    clipboard_kind_ = static_cast<int>(row_data->kind);
    clipboard_track_ = row_data->track;
    clipboard_frame_ = frame;

    if (row_data->kind == DopeKind::Bone) {
        const ms::BoneTrack* track = doc_.clip().find_bone(row_data->track);
        if (track == nullptr) {
            return;
        }
        for (const ms::BoneKey& key : track->keys) {
            if (key.frame == frame) {
                clipboard_bone_ = key;
                break;
            }
        }
    } else if (row_data->kind == DopeKind::Scalar) {
        const ms::ScalarTrack* track =
            doc_.clip().find_scalar(row_data->track);
        if (track == nullptr) {
            return;
        }
        for (const ms::ScalarKey& key : track->keys) {
            if (key.frame == frame) {
                clipboard_scalar_ = key;
                break;
            }
        }
    } else if (row_data->kind == DopeKind::Camera) {
        for (const ms::CameraKey& key : doc_.clip().camera_track.keys) {
            if (key.frame == frame) {
                clipboard_camera_ = key;
                break;
            }
        }
    } else {
        const ms::Layer2DTrack* track = scene2d_.find_track(row_data->track);
        if (track == nullptr) {
            return;
        }
        clipboard_layer_ = track->sample(static_cast<float>(frame),
                                         ms::Layer2DTrackState{});
    }
    if (paste_key_button_ != nullptr) {
        paste_key_button_->setEnabled(true);
    }
    show_status(tr("Copied the key at frame %1").arg(frame));
}

void MainWindow::paste_key() {
    if (clipboard_kind_ < 0) {
        show_status(tr("Nothing to paste"));
        return;
    }
    const int frame =
        static_cast<int>(std::lround(timeline_.current_frame));
    const auto kind = static_cast<DopeKind>(clipboard_kind_);

    if (kind == DopeKind::Bone) {
        // find_bone() is const-only, and bone() creates a missing track, so
        // the existence check comes first.
        if (doc_.clip().find_bone(clipboard_track_) == nullptr) {
            return;
        }
        ms::BoneTrack& track = doc_.clip().bone(clipboard_track_);
        ms::BoneKey pasted = clipboard_bone_;
        pasted.frame = frame;
        bool replaced = false;
        for (ms::BoneKey& key : track.keys) {
            if (key.frame == frame) {
                key = pasted;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            track.keys.push_back(pasted);
        }
        track.sort_keys();
        doc_.apply_animation(timeline_.current_frame);
    } else if (kind == DopeKind::Scalar) {
        if (doc_.clip().find_scalar(clipboard_track_) == nullptr) {
            return;
        }
        ms::ScalarTrack& track = doc_.clip().scalar(clipboard_track_);
        ms::ScalarKey pasted = clipboard_scalar_;
        pasted.frame = frame;
        bool replaced = false;
        for (ms::ScalarKey& key : track.keys) {
            if (key.frame == frame) {
                key = pasted;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            track.keys.push_back(pasted);
        }
        track.sort_keys();
        doc_.apply_animation(timeline_.current_frame);
    } else if (kind == DopeKind::Camera) {
        ms::CameraKey pasted = clipboard_camera_;
        pasted.frame = frame;
        bool replaced = false;
        for (ms::CameraKey& key : doc_.clip().camera_track.keys) {
            if (key.frame == frame) {
                key = pasted;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            doc_.clip().camera_track.keys.push_back(pasted);
        }
        doc_.clip().camera_track.sort_keys();
    } else {
        ms::Layer2DTrack& track = scene2d_.track(clipboard_track_);
        track.position.set_key(frame, clipboard_layer_.position);
        track.scale.set_key(frame, clipboard_layer_.scale);
        track.rotation.set_key(frame, clipboard_layer_.rotation);
        track.opacity.set_key(frame, clipboard_layer_.opacity);
        track.variant.set_key(frame, clipboard_layer_.variant);
        scene2d_.apply_frame(timeline_.current_frame);
        viewport_->update();
    }
    refresh_dope_sheet();
    show_status(tr("Pasted the key at frame %1").arg(frame));
}

void MainWindow::delete_key() {
    const DopeSheetRow* row_data =
        (dope_sheet_ != nullptr) ? dope_sheet_->selected_row_data() : nullptr;
    if (row_data == nullptr) {
        show_status(tr("Select a key in the dope sheet first"));
        return;
    }
    const int frame = dope_sheet_->selected_frame();
    const auto erase_frame = [frame](auto& keys) {
        keys.erase(std::remove_if(keys.begin(), keys.end(),
                                  [frame](const auto& key) {
                                      return key.frame == frame;
                                  }),
                   keys.end());
    };

    if (row_data->kind == DopeKind::Bone) {
        if (doc_.clip().find_bone(row_data->track) != nullptr) {
            erase_frame(doc_.clip().bone(row_data->track).keys);
            doc_.apply_animation(timeline_.current_frame);
        }
    } else if (row_data->kind == DopeKind::Scalar) {
        if (doc_.clip().find_scalar(row_data->track) != nullptr) {
            erase_frame(doc_.clip().scalar(row_data->track).keys);
            doc_.apply_animation(timeline_.current_frame);
        }
    } else if (row_data->kind == DopeKind::Camera) {
        erase_frame(doc_.clip().camera_track.keys);
    } else {
        ms::Layer2DTrack* track = scene2d_.find_track(row_data->track);
        if (track != nullptr) {
            track->position.remove_key(frame);
            track->scale.remove_key(frame);
            track->rotation.remove_key(frame);
            track->opacity.remove_key(frame);
            track->variant.remove_key(frame);
            scene2d_.apply_frame(timeline_.current_frame);
            viewport_->update();
        }
    }
    dope_sheet_->clear_selection();
    refresh_dope_sheet();
    show_status(tr("Deleted the key at frame %1").arg(frame));
}

// ---------------------------------------------------------------------------
// 2D cutout mode
// ---------------------------------------------------------------------------

void MainWindow::set_mode_2d(bool two_d) {
    if (two_d == mode_2d_ && mode_3d_button_ != nullptr) {
        return;
    }
    mode_2d_ = two_d;
    if (mode_3d_button_ != nullptr) {
        QSignalBlocker blocker_3d(mode_3d_button_);
        QSignalBlocker blocker_2d(mode_2d_button_);
        mode_3d_button_->setChecked(!two_d);
        mode_2d_button_->setChecked(two_d);
    }
    viewport_->set_mode(two_d ? ViewportWidget::Mode::TwoD
                              : ViewportWidget::Mode::ThreeD);
    if (dock_2d_ != nullptr) {
        dock_2d_->setVisible(two_d);
        if (two_d) {
            dock_2d_->raise();
        }
    }
    dope_sheet_->set_mode_2d(two_d);
    on_mode_changed(two_d);
    refresh_dope_sheet();
    refresh_2d_dock();
    apply_onion_skin();
    apply_frame(timeline_.current_frame, 0.0f);
    update_pills();
}

void MainWindow::on_mode_changed(bool two_d) {
    if (two_d) {
        scene2d_.apply_frame(timeline_.current_frame);
        viewport_->set_frame_2d(
            static_cast<int>(std::lround(timeline_.current_frame)));
        show_status(tr("2D cutout mode"));
    } else {
        show_status(tr("3D mode"));
    }
    viewport_->update();
}

void MainWindow::refresh_2d_dock() {
    if (layer_list_ == nullptr) {
        return;
    }
    updating_widgets_ = true;
    layer_list_->clear();
    const ms::Scene2D& scene = scene2d_.scene();
    for (std::size_t i = 0; i < scene.size(); ++i) {
        const ms::Layer2D& layer = scene.layers()[i];
        auto* item = new QListWidgetItem(
            QString::fromStdString(layer.name), layer_list_);
        item->setData(Qt::UserRole, static_cast<int>(i));
        if (!layer.visible) {
            item->setForeground(QColor(110, 121, 136));
        }
        if (scene.selected() == static_cast<ms::LayerId>(i)) {
            layer_list_->setCurrentItem(item);
        }
    }

    variant_combo_->clear();
    const ms::Layer2D* layer = scene.find(scene.selected());
    if (layer == nullptr) {
        layer_info_->setText(tr("No layer selected"));
    } else {
        for (const ms::LayerVariant& variant : layer->variants) {
            variant_combo_->addItem(QString::fromStdString(variant.name));
        }
        variant_combo_->setCurrentIndex(layer->active_variant);
        variant_combo_->setEnabled(!layer->variants.empty());
        const ms::vec2 size = layer->active_size();
        layer_info_->setText(
            tr("%1\n%2 x %3 px · %4 variants")
                .arg(QString::fromStdString(layer->name))
                .arg(static_cast<double>(size.x), 0, 'f', 0)
                .arg(static_cast<double>(size.y), 0, 'f', 0)
                .arg(static_cast<qulonglong>(layer->variants.size())));
    }
    updating_widgets_ = false;
}

void MainWindow::on_layer_selected(int layer) {
    Q_UNUSED(layer);
    refresh_2d_dock();
    update_pills();
}

void MainWindow::on_variant_changed(int index) {
    if (updating_widgets_ || !mode_2d_) {
        return;
    }
    const ms::LayerId id = scene2d_.selected();
    if (!scene2d_.set_variant(id, index)) {
        return;
    }
    viewport_->update();
    refresh_2d_dock();
    show_status(tr("Variant %1").arg(index));
}

void MainWindow::step_variant(int delta) {
    const ms::LayerId id = scene2d_.selected();
    scene2d_.step_variant(id, delta);
    viewport_->update();
    refresh_2d_dock();
}

void MainWindow::apply_onion_skin() {
    if (onion_check_ == nullptr) {
        return;
    }
    viewport_->set_onion_skin(
        onion_check_->isChecked(), onion_prev_spin_->value(),
        onion_next_spin_->value(), 0.35f);
    viewport_->set_frame_range_2d(timeline_.frame_start, timeline_.frame_end);
    viewport_->update();
}

void MainWindow::update_pills() {
    if (project_pill_ == nullptr) {
        return;
    }
    const QString project_name = doc_.source_path().empty() && !mode_2d_
                                     ? tr("Untitled project")
                                     : QFileInfo(to_qstring(doc_.source_path()))
                                           .fileName();
    if (mode_2d_) {
        project_pill_->setText(
            tr("2D cutout · %1 layers")
                .arg(static_cast<qulonglong>(scene2d_.scene().size())));
    } else {
        project_pill_->setText(project_name.isEmpty() ? tr("Untitled project")
                                                      : project_name);
    }
    project_pill_->setProperty("accent", mode_2d_);
    project_pill_->style()->unpolish(project_pill_);
    project_pill_->style()->polish(project_pill_);

    fps_pill_->setText(
        tr("%1 FPS").arg(static_cast<int>(std::lround(timeline_.fps))));

    if (mode_2d_) {
        model_pill_->setText(tr("2D Cutout"));
    } else if (doc_.valid()) {
        const ms::Model& model = doc_.model();
        const QString name =
            model.name.empty() ? QFileInfo(to_qstring(doc_.source_path())).fileName()
                               : to_qstring(model.name);
        model_pill_->setText(name.isEmpty() ? tr("No model") : name);
    } else {
        model_pill_->setText(tr("No model"));
    }
}

void MainWindow::build_2d_dock() {
    dock_2d_ = new QDockWidget(tr("2D Cutout"), this);
    dock_2d_->setObjectName(QStringLiteral("cutoutDock"));
    dock_2d_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* panel = new QWidget(dock_2d_);
    panel->setMinimumWidth(210);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(7);

    auto* add_button = new QPushButton(tr("Add Image Layer…"), panel);
    add_button->setObjectName(QStringLiteral("primaryButton"));
    connect(add_button, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Add 2D image"), QString(),
            tr("Images (*.png *.jpg *.jpeg *.bmp *.tga);;All files (*)"));
        if (!path.isEmpty()) {
            open_2d_image(path);
        }
    });
    layout->addWidget(add_button);

    auto* layers_label = new QLabel(tr("LAYERS"), panel);
    layers_label->setObjectName(QStringLiteral("sectionLabel"));
    layout->addWidget(layers_label);
    layer_list_ = new QListWidget(panel);
    layer_list_->setMinimumHeight(110);
    layout->addWidget(layer_list_, 1);
    connect(layer_list_, &QListWidget::currentRowChanged, this,
            [this](int row) {
                if (updating_widgets_ || row < 0) {
                    return;
                }
                scene2d_.select(row);
                refresh_2d_dock();
                viewport_->refresh_overlays();
                viewport_->update();
            });

    layer_info_ = new QLabel(tr("No layer selected"), panel);
    layer_info_->setObjectName(QStringLiteral("hintLabel"));
    layer_info_->setWordWrap(true);
    layout->addWidget(layer_info_);

    auto* variant_label = new QLabel(tr("SPRITE VARIANT"), panel);
    variant_label->setObjectName(QStringLiteral("sectionLabel"));
    layout->addWidget(variant_label);
    auto* variant_row = new QHBoxLayout();
    variant_row->setSpacing(4);
    auto* previous = new QToolButton(panel);
    previous->setText(QStringLiteral("<<"));
    previous->setAutoRaise(true);
    auto* next = new QToolButton(panel);
    next->setText(QStringLiteral(">>"));
    next->setAutoRaise(true);
    variant_combo_ = new QComboBox(panel);
    variant_combo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    variant_combo_->setMinimumWidth(90);
    variant_row->addWidget(previous);
    variant_row->addWidget(variant_combo_, 1);
    variant_row->addWidget(next);
    layout->addLayout(variant_row);
    connect(previous, &QToolButton::clicked, this, [this] { step_variant(-1); });
    connect(next, &QToolButton::clicked, this, [this] { step_variant(1); });
    connect(variant_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::on_variant_changed);

    auto* onion_group = new QGroupBox(tr("Onion Skin"), panel);
    auto* onion_layout = new QGridLayout(onion_group);
    onion_layout->setContentsMargins(8, 6, 8, 8);
    onion_layout->setSpacing(4);
    onion_check_ = new QCheckBox(tr("Show ghosts"), onion_group);
    onion_check_->setChecked(true);
    onion_layout->addWidget(onion_check_, 0, 0, 1, 3);
    onion_prev_spin_ = new QSpinBox(onion_group);
    onion_prev_spin_->setRange(0, 12);
    onion_prev_spin_->setValue(3);
    onion_next_spin_ = new QSpinBox(onion_group);
    onion_next_spin_->setRange(0, 12);
    onion_next_spin_->setValue(3);
    onion_layout->addWidget(new QLabel(tr("Prev"), onion_group), 1, 0);
    onion_layout->addWidget(onion_prev_spin_, 1, 1);
    onion_layout->addWidget(new QLabel(tr("Next"), onion_group), 2, 0);
    onion_layout->addWidget(onion_next_spin_, 2, 1);
    layout->addWidget(onion_group);
    connect(onion_check_, &QCheckBox::toggled, this,
            &MainWindow::apply_onion_skin);
    connect(onion_prev_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { apply_onion_skin(); });
    connect(onion_next_spin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { apply_onion_skin(); });

    auto* preset_row = new QHBoxLayout();
    preset_row->setSpacing(5);
    auto* import_button = new QPushButton(tr("Import…"), panel);
    auto* export_button = new QPushButton(tr("Export…"), panel);
    preset_row->addWidget(import_button);
    preset_row->addWidget(export_button);
    layout->addLayout(preset_row);
    connect(import_button, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Import character preset"), QString(),
            tr("MSentara character (*.mschar2d);;All files (*)"));
        if (!path.isEmpty()) {
            import_char2d(path);
        }
    });
    connect(export_button, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Export character preset"),
            QStringLiteral("character.mschar2d"),
            tr("MSentara character (*.mschar2d)"));
        if (!path.isEmpty()) {
            export_char2d(path);
        }
    });

    auto* lipsync_button = new QPushButton(tr("Auto Lip-Sync…"), panel);
    connect(lipsync_button, &QPushButton::clicked, this,
            &MainWindow::open_lipsync);
    layout->addWidget(lipsync_button);
    layout->addStretch(1);

    dock_2d_->setWidget(panel);
    addDockWidget(Qt::LeftDockWidgetArea, dock_2d_);
    if (dock_left_ != nullptr) {
        tabifyDockWidget(dock_left_, dock_2d_);
    }
    dock_2d_->setVisible(false);
}

bool MainWindow::open_2d_image(const QString& path) {
    std::string error;
    if (!scene2d_.add_image_layer(path.toStdString(), error)) {
        QMessageBox::warning(this, tr("Open 2D image"),
                             tr("Could not load %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }
    viewport_->scene_2d_changed();
    if (!mode_2d_) {
        set_mode_2d(true);
    }
    refresh_2d_dock();
    refresh_dope_sheet();
    update_pills();
    apply_frame(timeline_.current_frame, 0.0f);
    show_status(tr("Added layer %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::import_char2d(const QString& path) {
    ms::Char2DPreset preset;
    std::string error;
    if (!ms::load_char2d(path.toStdString(), preset, error)) {
        QMessageBox::warning(this, tr("Import character preset"),
                             tr("Could not load %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }
    const ms::LayerId root =
        ms::instantiate_char2d_preset(scene2d_.scene(), preset);
    if (root == ms::kInvalidLayer) {
        QMessageBox::warning(this, tr("Import character preset"),
                             tr("%1 contains no layers")
                                 .arg(QFileInfo(path).fileName()));
        return false;
    }
    // The instantiated layers are new rest poses: rebuild the rest snapshot so
    // frame sampling does not drift them.
    scene2d_.reload_rest_pose();
    scene2d_.select(root);
    viewport_->scene_2d_changed();
    if (!mode_2d_) {
        set_mode_2d(true);
    }
    refresh_2d_dock();
    refresh_dope_sheet();
    apply_frame(timeline_.current_frame, 0.0f);
    show_status(tr("Imported %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::export_char2d(const QString& path) {
    const ms::LayerId root = scene2d_.selected();
    ms::Char2DPreset preset;
    if (root < 0 ||
        !ms::collect_char2d_preset(scene2d_.scene(), root,
                                   QFileInfo(path).completeBaseName().toStdString(),
                                   preset)) {
        QMessageBox::warning(
            this, tr("Export character preset"),
            tr("Select a layer (with its children) to export first"));
        return false;
    }
    std::string error;
    if (!ms::save_char2d(path.toStdString(), preset, error)) {
        QMessageBox::warning(this, tr("Export character preset"),
                             tr("Could not write %1:\n%2")
                                 .arg(QFileInfo(path).fileName(),
                                      to_qstring(error)));
        return false;
    }
    show_status(tr("Exported %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::open_2d_preset_from_args(const QString& path) {
    return import_char2d(path);
}

void MainWindow::open_lipsync() {
    if (!audio_.clip().valid() || envelope_.empty()) {
        QMessageBox::information(
            this, tr("Auto Lip-Sync"),
            tr("Load an audio file first: the lip-sync is driven by its "
               "envelope."));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Auto Lip-Sync"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout();

    auto* target = new QComboBox(&dialog);
    target->addItem(tr("3D morph (mouth open)"));
    target->addItem(tr("2D layer variants"));
    form->addRow(tr("Target"), target);

    auto* morph_combo = new QComboBox(&dialog);
    for (const ms::MorphTarget& morph : doc_.morphs().targets()) {
        morph_combo->addItem(to_qstring(morph.display_name()));
    }
    form->addRow(tr("Morph"), morph_combo);

    auto* layer_combo = new QComboBox(&dialog);
    for (const ms::Layer2D& layer : scene2d_.scene().layers()) {
        if (!layer.variants.empty()) {
            layer_combo->addItem(QString::fromStdString(layer.name));
        }
    }
    form->addRow(tr("2D layer"), layer_combo);

    auto* closed_spin = new QSpinBox(&dialog);
    closed_spin->setRange(0, 32);
    form->addRow(tr("Closed variant"), closed_spin);
    auto* open_edit = new QLineEdit(QStringLiteral("1,2,3"), &dialog);
    form->addRow(tr("Open variants"), open_edit);

    auto* gain_spin = new QDoubleSpinBox(&dialog);
    gain_spin->setRange(0.1, 8.0);
    gain_spin->setSingleStep(0.1);
    gain_spin->setValue(1.0);
    form->addRow(tr("Gain"), gain_spin);
    auto* threshold_spin = new QDoubleSpinBox(&dialog);
    threshold_spin->setRange(0.0, 1.0);
    threshold_spin->setSingleStep(0.01);
    threshold_spin->setValue(0.05);
    form->addRow(tr("Threshold"), threshold_spin);

    layout->addLayout(form);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok |
                                         QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const auto sync_target = [&](int index) {
        morph_combo->setEnabled(index == 0);
        layer_combo->setEnabled(index == 1);
        closed_spin->setEnabled(index == 1);
        open_edit->setEnabled(index == 1);
    };
    connect(target, QOverload<int>::of(&QComboBox::currentIndexChanged),
            &dialog, sync_target);
    sync_target(0);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const int start = timeline_.frame_start;
    const int end = timeline_.frame_end;
    if (target->currentIndex() == 0) {
        const int index = morph_combo->currentIndex();
        if (index < 0 || !doc_.valid()) {
            show_status(tr("No morph to drive"));
            return;
        }
        const std::string& name = doc_.morphs().target(index).name;
        ms::LipSyncSettings settings;
        settings.morph_name = name;
        settings.gain = static_cast<float>(gain_spin->value());
        settings.threshold = static_cast<float>(threshold_spin->value());
        settings.frame_start = start;
        settings.frame_end = end;
        ms::ScalarTrack track = ms::generate_morph_lipsync(envelope_, settings);
        if (track.empty()) {
            show_status(tr("The envelope produced no keys"));
            return;
        }
        doc_.clip().scalar(name) = std::move(track);
        doc_.apply_animation(timeline_.current_frame);
        show_status(tr("Lip-sync written to morph %1").arg(
            to_qstring(name)));
    } else {
        const int index = layer_combo->currentIndex();
        if (index < 0) {
            show_status(tr("No 2D layer with variants"));
            return;
        }
        // Find the layer id by name (the combo only lists variant layers).
        ms::LayerId layer_id = ms::kInvalidLayer;
        const std::vector<ms::Layer2D>& layers = scene2d_.scene().layers();
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (layers[i].name == layer_combo->currentText().toStdString()) {
                layer_id = static_cast<ms::LayerId>(i);
                break;
            }
        }
        const std::vector<int> open_variants =
            ms::parse_variant_indices(open_edit->text().toStdString());
        if (!scene2d_.apply_lipsync(envelope_, layer_id,
                                    closed_spin->value(), open_variants,
                                    static_cast<float>(gain_spin->value()),
                                    static_cast<float>(threshold_spin->value()),
                                    start, end)) {
            show_status(tr("The envelope produced no keys"));
            return;
        }
        if (!mode_2d_) {
            set_mode_2d(true);
        }
        scene2d_.apply_frame(timeline_.current_frame);
        viewport_->update();
        show_status(tr("Lip-sync written to the 2D mouth"));
    }
    refresh_dope_sheet();
    apply_frame(timeline_.current_frame, 0.0f);
}

// ---------------------------------------------------------------------------
// PNG sequence export
// ---------------------------------------------------------------------------

void MainWindow::export_png_sequence() {
    const QString directory = QFileDialog::getExistingDirectory(
        this, tr("Export PNG sequence"), QString());
    if (directory.isEmpty()) {
        return;
    }
    export_png_sequence_to(directory);
}

bool MainWindow::export_png_sequence_to(const QString& directory) {
    if (directory.isEmpty()) {
        return false;
    }
    set_playing(false);
    const int start = timeline_.frame_start;
    const int end = timeline_.frame_end;
    if (end < start) {
        return false;
    }

    const ms::OnionSkinSettings saved_onion = viewport_->onion_skin();
    viewport_->set_onion_skin(false, 0, 0, 0.0f);

    QProgressDialog progress(tr("Exporting PNG sequence…"), tr("Cancel"), 0,
                             end - start + 1, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    bool failed = false;
    for (int frame = start; frame <= end; ++frame) {
        progress.setValue(frame - start);
        QApplication::processEvents();
        if (progress.wasCanceled()) {
            break;
        }
        timeline_.set_frame(static_cast<float>(frame));
        apply_frame(timeline_.current_frame, 0.0f);
        const QImage image =
            viewport_->grab_frame().convertToFormat(QImage::Format_RGBA8888);
        if (image.isNull()) {
            failed = true;
            break;
        }
        const QString path = QDir(directory).filePath(
            QStringLiteral("frame_%1.png").arg(frame, 4, 10, QLatin1Char('0')));
        if (!ms::write_png_rgba(path.toStdString(), image.width(),
                                image.height(), image.constBits())) {
            failed = true;
            break;
        }
    }
    viewport_->set_onion_skin(saved_onion.enabled, saved_onion.prev_frames,
                              saved_onion.next_frames, saved_onion.opacity);
    progress.setValue(end - start + 1);
    update_frame_widgets();
    if (failed) {
        QMessageBox::warning(this, tr("Export PNG sequence"),
                             tr("Could not write every frame"));
        return false;
    }
    show_status(tr("Exported %1 frames to %2")
                    .arg(end - start + 1)
                    .arg(QDir(directory).dirName()));
    return true;
}
