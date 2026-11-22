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

#include <QImage>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLWidget>
#include <QPoint>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/Camera.hpp"
#include "core/Math.hpp"
#include "core/OnionSkin.hpp"

namespace ms {
class ModelDocument;
class Scene2DDocument;
}

class QMouseEvent;
class QResizeEvent;
class QWheelEvent;
class TopBarOverlay;
class HandleOverlay;

// The 3D viewport: a core-profile GL 3.3 surface that draws the floor grid,
// the CPU-skinned PMX mesh with its textures, and bone indicators.
//
// The MMD-style HUD (the top status bar and the bottom-right Local/Global axis
// handles) lives in two child widgets instead of being painted inside paintGL:
// a QPainter opened over the GL scene draws on the first frame but stops after
// an event-driven repaint, whereas ordinary child widgets are composited over
// the GL content reliably.
class ViewportWidget : public QOpenGLWidget,
                       protected QOpenGLFunctions_3_3_Core {
    Q_OBJECT
public:
    // 3D renders the skinned PMX mesh; 2D renders the cutout Scene2D with an
    // orthographic pixel-space camera (the same Camera type, per core).
    enum class Mode { ThreeD, TwoD };

    explicit ViewportWidget(QWidget* parent = nullptr);
    ~ViewportWidget() override;

    // Installs the document the viewport renders. The caller must also call
    // model_changed() after the document's model is (re)loaded, so the GL
    // buffers and textures are rebuilt and the camera frames the mesh.
    void set_document(ms::ModelDocument* document);
    void model_changed();

    // The 2D cutout document drawn in TwoD mode.
    void set_2d_document(ms::Scene2DDocument* document);
    // Textures are (re)uploaded lazily from the layer image paths; call this
    // after loading images or switching variants so the cache is refreshed.
    void scene_2d_changed();

    void set_mode(Mode mode);
    Mode mode() const { return mode_; }

    // Onion skinning is viewport-only: the exporters never draw ghosts.
    void set_onion_skin(bool enabled, int prev_frames, int next_frames,
                        float opacity);
    const ms::OnionSkinSettings& onion_skin() const { return onion_; }

    // The frame the 2D pass draws and its onion ghosts sample around. The
    // range bounds the ghosts, exactly like the sokol editor's onion window.
    void set_frame_2d(int frame);
    void set_frame_range_2d(int start, int end);
    int frame_2d() const { return frame_2d_; }

    const ms::Scene2DDocument* document_2d() const { return doc_2d_; }

    ms::Camera& camera() { return camera_; }
    const ms::Camera& camera() const { return camera_; }
    void reset_camera();

    void set_show_grid(bool show);
    bool show_grid() const { return show_grid_; }

    // The model itself (MMD's "Display" toggle).
    void set_show_model(bool show);
    bool show_model() const { return show_model_; }

    int selected_bone() const { return selected_bone_; }
    void set_selected_bone(int bone);

    bool handle_local() const { return handle_local_; }
    void set_handle_local(bool local);
    bool handle_rotate() const { return handle_rotate_; }
    void set_handle_rotate(bool rotate);

    const ms::ModelDocument* document() const { return doc_; }

    // The value an axis row shows: degrees while rotating, model units while
    // moving.
    float handle_value(int axis) const;
    // Applies one axis-handle drag of `dx` logical pixels.
    void apply_axis_drag(int axis, int dx);
    // Repaints the HUD children (after the pose, selection or camera changed).
    void refresh_overlays();

    // Reads the current framebuffer (model only, no HUD) as an image, for the
    // PNG/GIF exporters.
    QImage grab_frame();

signals:
    void bone_selected(int bone);
    void layer_selected(int layer);
    void handle_mode_changed(bool local, bool rotate);
    // Emitted after an axis-handle drag edits the pose, so the panels can
    // refresh their values.
    void pose_edited();

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct GlMesh {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;
        GLsizei index_count = 0;
    };

    void build_shaders();
    void build_grid();
    void build_mesh_buffers();
    void build_line_buffers();
    void release_model_resources();
    void release_gl_resources();
    void upload_textures();
    void layout_overlays();

    void render_scene();
    void render_scene_2d();
    void draw_layers_2d(const ms::vec4& tint, float opacity);
    GLuint texture_for_path(const std::string& path);
    void release_2d_resources();
    void draw_grid(const ms::mat4& view_proj);
    void draw_mesh(const ms::mat4& view_proj);
    void draw_bones(const ms::mat4& view_proj);

    ms::ModelDocument* doc_ = nullptr;
    ms::Camera camera_;

    GLuint mesh_program_ = 0;
    GLuint line_program_ = 0;
    GlMesh mesh_;
    GlMesh grid_;
    GLuint line_vao_ = 0;
    GLuint line_vbo_ = 0;
    GLsizeiptr line_capacity_ = 0;
    std::vector<GLuint> textures_;
    GLuint white_texture_ = 0;

    ms::Scene2DDocument* doc_2d_ = nullptr;
    Mode mode_ = Mode::ThreeD;
    ms::OnionSkinSettings onion_;
    int frame_2d_ = 1;
    int frame_start_2d_ = 1;
    int frame_end_2d_ = 60;
    GLuint quad_program_ = 0;
    GLuint quad_vao_ = 0;
    GLuint quad_vbo_ = 0;
    std::unordered_map<std::string, GLuint> textures_2d_;
    bool show_grid_ = true;
    bool show_model_ = true;
    bool show_bones_ = true;

    int selected_bone_ = -1;
    bool handle_local_ = true;
    bool handle_rotate_ = true;

    TopBarOverlay* top_bar_ = nullptr;
    HandleOverlay* handles_ = nullptr;

    enum class NavMode { None, Orbit, Pan };
    NavMode nav_ = NavMode::None;
    QPoint last_pos_;
    QPoint press_pos_;
    bool press_was_left_ = false;
};
