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
#include <vector>

#include "core/Camera.hpp"
#include "core/Math.hpp"

namespace ms {
class ModelDocument;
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
    explicit ViewportWidget(QWidget* parent = nullptr);
    ~ViewportWidget() override;

    // Installs the document the viewport renders. The caller must also call
    // model_changed() after the document's model is (re)loaded, so the GL
    // buffers and textures are rebuilt and the camera frames the mesh.
    void set_document(ms::ModelDocument* document);
    void model_changed();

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
};
