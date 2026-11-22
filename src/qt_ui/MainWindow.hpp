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

#pragma once

#include <QElapsedTimer>
#include <QMainWindow>
#include <QString>
#include <QTimer>
#include <vector>

#include "core/Animation.hpp"
#include "core/AudioAnalysis.hpp"
#include "core/Timeline.hpp"
#include "platform/AudioEngine.hpp"
#include "qt_ui/ModelDocument.hpp"
#include "qt_ui/Scene2DDocument.hpp"

class QCheckBox;
class QComboBox;
class QDockWidget;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QSlider;
class QSpinBox;
class QToolButton;
class QTreeWidget;
class QPushButton;
class QVBoxLayout;
class ViewportWidget;
class AudioWaveformWidget;
class BezierPreviewWidget;
class DopeSheetWidget;

// The MMD-inspired desktop shell: a three-zone window with the viewport in the
// centre, the frame/timeline dock on the left and the five-panel MMD control
// strip along the bottom.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    bool open_model(const QString& path);
    bool open_motion(const QString& path);
    bool open_audio(const QString& path);
    bool open_project(const QString& path);
    bool save_project(const QString& path);
    // 2D cutout mode: an image layer, a .mschar2d preset, and the mode switch.
    bool open_2d_image(const QString& path);
    bool import_char2d(const QString& path);
    bool export_char2d(const QString& path);
    void set_mode_2d(bool two_d);
    bool mode_2d() const { return mode_2d_; }
    bool open_2d_preset_from_args(const QString& path);
    // Headless entry points for --export-gif / --export-sequence (and CI).
    bool export_gif_to(const QString& path);
    bool export_png_sequence_to(const QString& directory);
    // Selects a bone by display name, canonical name or numeric index. Used by
    // the --bone command-line hook so a headless capture can frame a bone.
    bool select_bone(const QString& name_or_index);

    ViewportWidget* viewport() const { return viewport_; }
    void show_status(const QString& message);

private:
    void build_menus();
    QWidget* build_studio_strip(QWidget* parent);
    void build_left_dock();
    void build_2d_dock();
    void build_bottom_dock();
    void build_interpolation_panel(QVBoxLayout* layout);
    void build_model_panel(QVBoxLayout* layout);
    void build_bone_panel(QVBoxLayout* layout);
    void build_face_panel(QVBoxLayout* layout);
    void build_view_panel(QVBoxLayout* layout);

    void on_tick();
    void on_frame_changed(int frame);
    void on_timeline_slider(int value);
    void toggle_play();
    void set_playing(bool playing);

    void on_bone_combo_changed(int index);
    void on_bone_selected(int bone);
    void on_bone_values_changed();
    void reset_bone();
    void register_key();
    void refresh_bone_panel();
    void refresh_morph_panels();
    void on_morph_changed();
    void on_pose_edited();

    void rebuild_tracks_tree();
    void rebuild_bone_combo();
    void rebuild_morph_combos();

    void apply_frame(float frame, float dt);
    void update_frame_widgets();
    void update_status();
    void set_frame_end_from_clip();

    void apply_bezier_preset(int which);
    void apply_bezier_to_selected_key();
    void on_bezier_edited(const ms::Bezier& bezier);
    void export_png();
    void export_png_sequence();
    void export_gif();
    void open_lipsync();

    // Dope sheet / keyframe editing.
    void refresh_dope_sheet();
    void on_dope_key(int row, int frame);
    void on_dope_row(int row);
    void copy_key();
    void paste_key();
    void delete_key();

    // 2D cutout mode.
    void on_mode_changed(bool two_d);
    void refresh_2d_dock();
    void on_layer_selected(int layer);
    void on_variant_changed(int index);
    void step_variant(int delta);
    void apply_onion_skin();
    void update_pills();

    int current_bone() const;
    int selected_morph(int slot) const;
    void set_morph_slot(int slot, int combo_index);
    void step_morph_slot(int slot, int delta);

    ms::ModelDocument doc_;
    ms::Scene2DDocument scene2d_;
    ms::Timeline timeline_;
    ms::AudioEngine audio_;
    ms::AudioEnvelope envelope_;
    std::string audio_path_;

    ViewportWidget* viewport_ = nullptr;
    QDockWidget* dock_2d_ = nullptr;
    QDockWidget* dock_left_ = nullptr;
    QTimer* play_timer_ = nullptr;
    bool mode_2d_ = false;
    QElapsedTimer clock_;
    bool playing_ = false;
    bool updating_widgets_ = false;

    QSpinBox* frame_spin_ = nullptr;
    QSpinBox* start_spin_ = nullptr;
    QSpinBox* end_spin_ = nullptr;
    QSlider* timeline_slider_ = nullptr;
    QToolButton* play_button_ = nullptr;
    QTreeWidget* tracks_tree_ = nullptr;
    DopeSheetWidget* dope_sheet_ = nullptr;
    QToolButton* copy_key_button_ = nullptr;
    QToolButton* paste_key_button_ = nullptr;
    QToolButton* delete_key_button_ = nullptr;
    AudioWaveformWidget* waveform_ = nullptr;

    // Studio strip.
    QLabel* project_pill_ = nullptr;
    QLabel* fps_pill_ = nullptr;
    QLabel* model_pill_ = nullptr;
    QToolButton* mode_3d_button_ = nullptr;
    QToolButton* mode_2d_button_ = nullptr;

    // 2D cutout dock.
    QListWidget* layer_list_ = nullptr;
    QComboBox* variant_combo_ = nullptr;
    QLabel* layer_info_ = nullptr;
    QCheckBox* onion_check_ = nullptr;
    QSpinBox* onion_prev_spin_ = nullptr;
    QSpinBox* onion_next_spin_ = nullptr;

    // Clipboard for dope-sheet Copy/Paste.
    int clipboard_kind_ = -1;
    std::string clipboard_track_;
    int clipboard_frame_ = 0;
    ms::BoneKey clipboard_bone_;
    ms::ScalarKey clipboard_scalar_;
    ms::CameraKey clipboard_camera_;
    ms::Layer2DTrackState clipboard_layer_;

    QCheckBox* grid_check_ = nullptr;
    QCheckBox* ik_check_ = nullptr;
    QCheckBox* physics_check_ = nullptr;
    QCheckBox* display_check_ = nullptr;
    QLabel* model_info_ = nullptr;

    BezierPreviewWidget* bezier_preview_ = nullptr;
    ms::Bezier pending_bezier_;

    QComboBox* bone_combo_ = nullptr;
    QSlider* bone_slider_[3] = {nullptr, nullptr, nullptr};
    QDoubleSpinBox* bone_spin_[3] = {nullptr, nullptr, nullptr};
    QDoubleSpinBox* bone_pos_spin_[3] = {nullptr, nullptr, nullptr};

    QComboBox* morph_combo_[4] = {nullptr, nullptr, nullptr, nullptr};
    QSlider* morph_slider_[4] = {nullptr, nullptr, nullptr, nullptr};
    QLabel* morph_value_[4] = {nullptr, nullptr, nullptr, nullptr};
    std::vector<int> morph_indices_[4];

    QToolButton* strip_play_button_ = nullptr;
    QCheckBox* loop_check_ = nullptr;
    QComboBox* fps_combo_ = nullptr;
    QSlider* volume_slider_ = nullptr;
    QLabel* status_label_ = nullptr;
};
