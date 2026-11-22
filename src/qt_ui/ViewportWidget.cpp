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

#include "qt_ui/ViewportWidget.hpp"

#include <QDebug>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/Layer2D.hpp"
#include "core/Mesh.hpp"
#include "core/OnionSkin.hpp"
#include "platform/ImageIO.hpp"
#include "qt_ui/ModelDocument.hpp"
#include "qt_ui/Scene2DDocument.hpp"

namespace {

// The 2D cutout pass: one textured quad per layer, drawn with the layer's
// world matrix through the pixel-space orthographic projection.
const char* const kQuadVertexShader = R"(#version 330 core
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec2 a_uv;

uniform mat4 u_mvp;

out vec2 v_uv;

void main() {
    v_uv = a_uv;
    gl_Position = u_mvp * vec4(a_position, 0.0, 1.0);
}
)";

const char* const kQuadFragmentShader = R"(#version 330 core
in vec2 v_uv;

uniform sampler2D u_texture;
uniform vec4 u_tint;

out vec4 o_color;

void main() {
    vec4 texel = texture(u_texture, v_uv);
    float alpha = texel.a * u_tint.a;
    if (alpha < 0.004) {
        discard;
    }
    o_color = vec4(texel.rgb * u_tint.rgb, alpha);
}
)";

struct LineVertex {
    ms::vec3 position{0.0f};
    ms::vec3 color{1.0f};
};

const char* const kMeshVertexShader = R"(#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec3 a_color;
layout(location = 3) in vec2 a_uv;

uniform mat4 u_mvp;
uniform mat4 u_model;

out vec3 v_normal;
out vec2 v_uv;
out vec3 v_color;

void main() {
    gl_Position = u_mvp * vec4(a_position, 1.0);
    v_normal = normalize(mat3(u_model) * a_normal);
    v_uv = a_uv;
    v_color = a_color;
}
)";

// Cel/lambert shading with a hard alpha cutout, matching the sokol renderer's
// skinned pass so the Qt frontend and the web build look the same.
const char* const kMeshFragmentShader = R"(#version 330 core
uniform vec4 u_diffuse;
uniform sampler2D u_tex;

in vec3 v_normal;
in vec2 v_uv;
in vec3 v_color;

layout(location = 0) out vec4 frag_color;

void main() {
    vec3 n = normalize(v_normal);
    float lambert = max(dot(n, normalize(vec3(0.4, 0.8, 0.6))), 0.0);
    float band = lambert < 0.33 ? 0.45 : (lambert < 0.66 ? 0.72 : 1.0);

    vec4 texel = texture(u_tex, v_uv);
    float alpha = u_diffuse.a * texel.a;
    if (alpha < 0.1) {
        discard;
    }
    vec3 albedo = u_diffuse.rgb * texel.rgb * v_color;
    frag_color = vec4(albedo * band, alpha);
}
)";

const char* const kLineVertexShader = R"(#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_color;

uniform mat4 u_mvp;
uniform float u_point_size;

out vec3 v_color;

void main() {
    gl_Position = u_mvp * vec4(a_position, 1.0);
    gl_PointSize = u_point_size;
    v_color = a_color;
}
)";

const char* const kLineFragmentShader = R"(#version 330 core
in vec3 v_color;
layout(location = 0) out vec4 frag_color;

void main() {
    frag_color = vec4(v_color, 1.0);
}
)";

const ms::vec3 kAxisColor[3] = {{0.88f, 0.35f, 0.35f},
                                {0.40f, 0.80f, 0.45f},
                                {0.38f, 0.60f, 0.95f}};

}  // namespace

namespace {

void paint_hud_panel(QPainter& painter, const QRect& rect, int radius) {
    painter.setPen(QPen(QColor(71, 114, 179, 150), 1));
    painter.setBrush(QColor(24, 24, 28, 214));
    painter.drawRoundedRect(rect, radius, radius);
}

}  // namespace

// The compact top bar: active bone name, its global position/rotation and its
// distance to the camera. Mouse-transparent so orbiting still works over it.
class TopBarOverlay : public QWidget {
public:
    explicit TopBarOverlay(ViewportWidget* viewport)
        : QWidget(viewport), viewport_(viewport) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        paint_hud_panel(painter, rect().adjusted(0, 0, -1, -1), 9);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(20, 184, 166));
        painter.drawRoundedRect(QRect(1, 7, 3, height() - 15), 2, 2);

        if (viewport_->mode() == ViewportWidget::Mode::TwoD) {
            paint_2d(painter);
            return;
        }

        const ms::ModelDocument* document = viewport_->document();
        QFont font = painter.font();
        font.setBold(true);
        font.setPointSizeF(10.5);
        painter.setFont(font);

        if (document == nullptr || !document->valid()) {
            painter.setPen(QColor(200, 206, 218));
            painter.drawText(QRect(14, 0, width() - 28, height()),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             tr("No model loaded  ·  File ▸ Open PMX"));
            return;
        }

        const int bone = viewport_->selected_bone();
        const ms::Skeleton& skeleton = document->model().skeleton;
        QString bone_name = tr("(none)");
        if (bone >= 0 && bone < static_cast<int>(skeleton.size())) {
            bone_name = QString::fromStdString(
                skeleton.bone(bone).display_name());
        }
        const bool local = viewport_->handle_local();
        const ms::Transform delta = document->bone_delta(bone);
        const ms::vec3 position = local ? delta.position
                                        : document->bone_global_position(bone);
        const ms::vec3 rotation = local ? delta.rotation
                                        : document->bone_global_rotation(bone);
        const float to_camera = glm::length(
            viewport_->camera().position() - document->bone_global_position(bone));

        painter.setPen(QColor(236, 238, 244));
        painter.drawText(QRect(14, 6, width() - 28, 20),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         tr("BONE  %1   %2")
                             .arg(bone_name, local ? tr("LOCAL") : tr("GLOBAL")));

        font.setBold(false);
        font.setPointSizeF(9.0);
        painter.setFont(font);
        painter.setPen(QColor(160, 170, 190));
        painter.drawText(
            QRect(14, 27, width() - 28, 18), Qt::AlignLeft | Qt::AlignVCenter,
            tr("X %1    Y %2    Z %3        ·        To Camera %4")
                .arg(static_cast<double>(position.x), 0, 'f', 2)
                .arg(static_cast<double>(position.y), 0, 'f', 2)
                .arg(static_cast<double>(position.z), 0, 'f', 2)
                .arg(static_cast<double>(to_camera), 0, 'f', 2));

        painter.setPen(QColor(120, 132, 152));
        painter.drawText(
            QRect(14, 41, width() - 28, 14), Qt::AlignLeft | Qt::AlignVCenter,
            tr("Rot  %1° / %2° / %3°")
                .arg(static_cast<double>(rotation.x), 0, 'f', 1)
                .arg(static_cast<double>(rotation.y), 0, 'f', 1)
                .arg(static_cast<double>(rotation.z), 0, 'f', 1));
    }

private:
    // 2D mode reports the selected cutout layer instead of a bone: its name,
    // pixel position, rotation, scale and variant.
    void paint_2d(QPainter& painter) {
        QFont font = painter.font();
        font.setBold(true);
        font.setPointSizeF(10.5);
        painter.setFont(font);

        const ms::Scene2DDocument* document = viewport_->document_2d();
        if (document == nullptr || !document->valid()) {
            painter.setPen(QColor(200, 206, 218));
            painter.drawText(QRect(14, 0, width() - 28, height()),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             tr("2D mode  ·  no layers  ·  add an image in the "
                                "2D Cutout dock"));
            return;
        }
        const ms::Scene2D& scene = document->scene();
        const ms::Layer2D* layer = scene.find(scene.selected());
        painter.setPen(QColor(236, 238, 244));
        if (layer == nullptr) {
            painter.drawText(QRect(14, 6, width() - 28, 20),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             tr("2D  ·  %1 layers  ·  click a layer to select")
                                 .arg(static_cast<qulonglong>(scene.size())));
        } else {
            painter.drawText(
                QRect(14, 6, width() - 28, 20), Qt::AlignLeft | Qt::AlignVCenter,
                tr("LAYER  %1").arg(QString::fromStdString(layer->name)));
            font.setBold(false);
            font.setPointSizeF(9.0);
            painter.setFont(font);
            painter.setPen(QColor(160, 170, 190));
            const ms::vec2 size = layer->active_size();
            painter.drawText(
                QRect(14, 27, width() - 28, 18),
                Qt::AlignLeft | Qt::AlignVCenter,
                tr("X %1    Y %2    ·    Rot %3°    ·    %4 x %5 px")
                    .arg(static_cast<double>(layer->position.x), 0, 'f', 1)
                    .arg(static_cast<double>(layer->position.y), 0, 'f', 1)
                    .arg(static_cast<double>(layer->rotation), 0, 'f', 1)
                    .arg(static_cast<double>(size.x), 0, 'f', 0)
                    .arg(static_cast<double>(size.y), 0, 'f', 0));
            painter.setPen(QColor(120, 132, 152));
            QString variant = QString::fromStdString(layer->active_variant_name());
            painter.drawText(
                QRect(14, 41, width() - 28, 14), Qt::AlignLeft | Qt::AlignVCenter,
                variant.isEmpty()
                    ? tr("Frame %1").arg(viewport_->frame_2d())
                    : tr("Variant  %1   ·   Frame %2")
                          .arg(variant)
                          .arg(viewport_->frame_2d()));
        }
    }

    ViewportWidget* viewport_;
};

// MMD's bottom-right Local/Global + Rot/Move handle box. Dragging a row
// horizontally rotates (or translates) the selected bone about that axis.
class HandleOverlay : public QWidget {
public:
    explicit HandleOverlay(ViewportWidget* viewport)
        : QWidget(viewport), viewport_(viewport) {
        setAttribute(Qt::WA_NoSystemBackground, true);
        setMouseTracking(true);
        setCursor(Qt::ArrowCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const Layout layout = layout_for(rect());
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        paint_hud_panel(painter, rect().adjusted(0, 0, -1, -1), 10);

        const auto draw_toggle = [&painter](const QRect& box, const QString& text,
                                            bool active, const QColor& accent) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(active ? accent : QColor(48, 48, 58));
            painter.drawRoundedRect(box, 5, 5);
            painter.setPen(active ? QColor(255, 255, 255)
                                  : QColor(168, 176, 192));
            painter.drawText(box, Qt::AlignCenter, text);
        };

        QFont font = painter.font();
        font.setBold(true);
        font.setPointSizeF(8.5);
        painter.setFont(font);

        const bool local = viewport_->handle_local();
        const bool rotate = viewport_->handle_rotate();
        draw_toggle(layout.local_button, tr("Local"), local,
                    QColor(71, 114, 179));
        draw_toggle(layout.global_button, tr("Global"), !local,
                    QColor(71, 114, 179));
        draw_toggle(layout.rotate_button, tr("Rot"), rotate,
                    QColor(95, 168, 138));
        draw_toggle(layout.move_button, tr("Move"), !rotate,
                    QColor(95, 168, 138));

        const char* const axis_name[3] = {"X", "Y", "Z"};
        const QColor axis_color[3] = {QColor(224, 108, 108),
                                      QColor(108, 201, 123),
                                      QColor(108, 155, 224)};
        const ms::ModelDocument* document = viewport_->document();
        const float span =
            rotate ? 180.0f
                   : std::max(1.0f, document != nullptr ? document->bounds().radius
                                                        : 1.0f);

        for (int axis = 0; axis < 3; ++axis) {
            const QRect row = layout.axis_row[axis];
            const QColor color = axis_color[axis];
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(color.red(), color.green(), color.blue(), 42));
            painter.drawRoundedRect(row, 5, 5);

            const QRect label(row.left() + 4, row.top() + 3, 20,
                              row.height() - 6);
            painter.setBrush(color);
            painter.drawRoundedRect(label, 3, 3);
            painter.setPen(QColor(20, 20, 24));
            painter.drawText(label, Qt::AlignCenter, axis_name[axis]);

            const QRect track = layout.axis_track[axis];
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(255, 255, 255, 30));
            painter.drawRoundedRect(track, 4, 4);

            const float value = viewport_->handle_value(axis);
            const float normalized = std::clamp(value / span, -1.0f, 1.0f);
            const int center =
                track.center().x() +
                static_cast<int>(normalized *
                                 static_cast<float>(track.width() / 2 - 6));
            painter.setBrush(color);
            painter.drawEllipse(QPoint(center, track.center().y()), 6, 6);

            font.setBold(false);
            font.setPointSizeF(8.0);
            painter.setFont(font);
            painter.setPen(QColor(200, 206, 218));
            const QString value_text =
                rotate ? tr("%1°").arg(static_cast<double>(value), 0, 'f', 1)
                       : tr("%1").arg(static_cast<double>(value), 0, 'f', 3);
            painter.drawText(QRect(row.left() + 182, row.top(), 42, row.height()),
                             Qt::AlignRight | Qt::AlignVCenter, value_text);

            font.setBold(true);
            font.setPointSizeF(8.5);
            painter.setFont(font);
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }
        const Layout layout = layout_for(rect());
        const QPoint position = event->pos();
        if (layout.local_button.contains(position)) {
            viewport_->set_handle_local(true);
        } else if (layout.global_button.contains(position)) {
            viewport_->set_handle_local(false);
        } else if (layout.rotate_button.contains(position)) {
            viewport_->set_handle_rotate(true);
        } else if (layout.move_button.contains(position)) {
            viewport_->set_handle_rotate(false);
        } else {
            for (int axis = 0; axis < 3; ++axis) {
                if (layout.axis_row[axis].contains(position)) {
                    drag_axis_ = axis;
                    drag_last_x_ = position.x();
                    setCursor(Qt::SizeHorCursor);
                    break;
                }
            }
        }
        update();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (drag_axis_ >= 0) {
            const int dx = event->pos().x() - drag_last_x_;
            drag_last_x_ = event->pos().x();
            if (dx != 0) {
                viewport_->apply_axis_drag(drag_axis_, dx);
            }
            event->accept();
            return;
        }
        const Layout layout = layout_for(rect());
        bool over_row = false;
        for (int axis = 0; axis < 3; ++axis) {
            over_row = over_row || layout.axis_row[axis].contains(event->pos());
        }
        setCursor(over_row ? Qt::SizeHorCursor : Qt::ArrowCursor);
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (drag_axis_ >= 0) {
            drag_axis_ = -1;
            setCursor(Qt::ArrowCursor);
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    struct Layout {
        QRect local_button;
        QRect global_button;
        QRect rotate_button;
        QRect move_button;
        QRect axis_row[3];
        QRect axis_track[3];
    };

    static Layout layout_for(const QRect& area) {
        Layout layout;
        const int left = area.left() + 9;
        const int top = area.top() + 9;
        const int button_height = 21;
        layout.local_button = QRect(left, top, 56, button_height);
        layout.global_button = QRect(left + 60, top, 64, button_height);
        layout.rotate_button = QRect(left + 132, top, 42, button_height);
        layout.move_button = QRect(left + 178, top, 48, button_height);

        int y = top + button_height + 9;
        for (int axis = 0; axis < 3; ++axis) {
            layout.axis_row[axis] = QRect(left, y, area.width() - 18, 26);
            layout.axis_track[axis] = QRect(left + 28, y + 9, 150, 8);
            y += 29;
        }
        return layout;
    }

    ViewportWidget* viewport_;
    int drag_axis_ = -1;
    int drag_last_x_ = 0;
};


ViewportWidget::ViewportWidget(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(480, 320);
    camera_.distance = 24.0f;
    camera_.target = ms::vec3(0.0f, 10.0f, 0.0f);
    camera_.yaw = -32.0f;
    camera_.pitch = 12.0f;

    top_bar_ = new TopBarOverlay(this);
    handles_ = new HandleOverlay(this);
    layout_overlays();
}

ViewportWidget::~ViewportWidget() {
    if (isValid()) {
        makeCurrent();
        release_gl_resources();
        doneCurrent();
    }
}

void ViewportWidget::set_document(ms::ModelDocument* document) {
    doc_ = document;
    selected_bone_ = (document != nullptr) ? document->selected_bone() : -1;
}

void ViewportWidget::model_changed() {
    if (!isValid()) {
        // The context does not exist yet; initializeGL() builds the resources.
        update();
        return;
    }
    makeCurrent();
    release_model_resources();
    if (doc_ != nullptr && doc_->valid()) {
        upload_textures();
        build_mesh_buffers();
        reset_camera();
        selected_bone_ = doc_->selected_bone();
    }
    doneCurrent();
    update();
}

void ViewportWidget::reset_camera() {
    if (doc_ != nullptr && doc_->valid() && doc_->bounds().valid()) {
        camera_.frame(doc_->bounds().center, doc_->bounds().radius);
        camera_.pitch = 12.0f;
        camera_.yaw = -32.0f;
    } else {
        camera_.target = ms::vec3(0.0f, 1.0f, 0.0f);
        camera_.distance = 8.0f;
        camera_.yaw = -35.0f;
        camera_.pitch = 25.0f;
    }
    update();
}

void ViewportWidget::set_show_grid(bool show) {
    show_grid_ = show;
    update();
}

void ViewportWidget::set_show_model(bool show) {
    show_model_ = show;
    update();
}

void ViewportWidget::set_selected_bone(int bone) {
    selected_bone_ = bone;
    if (doc_ != nullptr) {
        doc_->select_bone(bone);
    }
    update();
}

void ViewportWidget::set_handle_local(bool local) {
    handle_local_ = local;
    emit handle_mode_changed(handle_local_, handle_rotate_);
    update();
}

void ViewportWidget::set_handle_rotate(bool rotate) {
    handle_rotate_ = rotate;
    emit handle_mode_changed(handle_local_, handle_rotate_);
    update();
}

QImage ViewportWidget::grab_frame() {
    return grabFramebuffer();
}

// ---------------------------------------------------------------------------
// GL setup
// ---------------------------------------------------------------------------

void ViewportWidget::initializeGL() {
    initializeOpenGLFunctions();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_PROGRAM_POINT_SIZE);
    glClearColor(0.055f, 0.063f, 0.082f, 1.0f);  // Stitch base #0E1015

    build_shaders();
    build_grid();
    build_line_buffers();

    // 2D cutout quad: four positions (rewritten per layer for its pixel size)
    // and one shared index buffer.
    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(4 * 4 * sizeof(float)), nullptr,
                 GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(4 * sizeof(float)), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(
        1, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(4 * sizeof(float)),
        reinterpret_cast<const void*>(2 * sizeof(float)));
    const GLuint quad_indices[6] = {0, 1, 2, 0, 2, 3};
    GLuint quad_ebo = 0;
    glGenBuffers(1, &quad_ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(quad_indices), quad_indices,
                 GL_STATIC_DRAW);
    glBindVertexArray(0);

    const ms::TextureData white = ms::make_white_texture();
    glGenTextures(1, &white_texture_);
    glBindTexture(GL_TEXTURE_2D, white_texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 white.pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    if (doc_ != nullptr && doc_->valid()) {
        upload_textures();
        build_mesh_buffers();
        reset_camera();
        selected_bone_ = doc_->selected_bone();
    }
}

void ViewportWidget::resizeGL(int w, int h) {
    const qreal dpr = devicePixelRatioF();
    glViewport(0, 0, static_cast<GLsizei>(std::lround(static_cast<double>(w) * dpr)),
               static_cast<GLsizei>(std::lround(static_cast<double>(h) * dpr)));
}

void ViewportWidget::build_shaders() {
    auto compile = [this](GLenum type, const char* source) -> GLuint {
        const GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok == 0) {
            char log[2048] = {};
            GLsizei length = 0;
            glGetShaderInfoLog(shader, sizeof(log) - 1, &length, log);
            qWarning("MSentaraQt: shader compile failed: %s", log);
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    };
    auto link = [this, &compile](const char* vertex_source,
                                 const char* fragment_source) -> GLuint {
        const GLuint vs = compile(GL_VERTEX_SHADER, vertex_source);
        const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment_source);
        if (vs == 0 || fs == 0) {
            glDeleteShader(vs);
            glDeleteShader(fs);
            return 0;
        }
        const GLuint program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
        glDeleteShader(vs);
        glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (ok == 0) {
            char log[2048] = {};
            GLsizei length = 0;
            glGetProgramInfoLog(program, sizeof(log) - 1, &length, log);
            qWarning("MSentaraQt: program link failed: %s", log);
            glDeleteProgram(program);
            return 0;
        }
        return program;
    };

    mesh_program_ = link(kMeshVertexShader, kMeshFragmentShader);
    line_program_ = link(kLineVertexShader, kLineFragmentShader);
    quad_program_ = link(kQuadVertexShader, kQuadFragmentShader);
}

void ViewportWidget::build_grid() {
    const ms::MeshData grid = ms::make_grid(10, 1.0f);

    glGenVertexArrays(1, &grid_.vao);
    glGenBuffers(1, &grid_.vbo);
    glGenBuffers(1, &grid_.ebo);

    glBindVertexArray(grid_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, grid_.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(grid.vertices.size() * sizeof(ms::Vertex)),
                 grid.vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, grid_.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(grid.indices.size() * sizeof(std::uint32_t)),
                 grid.indices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(ms::Vertex)),
                          reinterpret_cast<const void*>(offsetof(ms::Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(ms::Vertex)),
                          reinterpret_cast<const void*>(offsetof(ms::Vertex, color)));
    glBindVertexArray(0);

    grid_.index_count = static_cast<GLsizei>(grid.indices.size());
}

void ViewportWidget::build_line_buffers() {
    glGenVertexArrays(1, &line_vao_);
    glGenBuffers(1, &line_vbo_);

    glBindVertexArray(line_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, line_vbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(LineVertex)),
                          reinterpret_cast<const void*>(offsetof(LineVertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(LineVertex)),
                          reinterpret_cast<const void*>(offsetof(LineVertex, color)));
    glBindVertexArray(0);
}

void ViewportWidget::build_mesh_buffers() {
    if (mesh_.vao == 0) {
        glGenVertexArrays(1, &mesh_.vao);
        glGenBuffers(1, &mesh_.vbo);
        glGenBuffers(1, &mesh_.ebo);
    }
    glBindVertexArray(mesh_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh_.vbo);

    std::size_t vertex_count = 0;
    std::size_t index_count = 0;
    if (doc_ != nullptr && doc_->valid()) {
        vertex_count = doc_->model().mesh.vertices.size();
        index_count = doc_->model().mesh.indices.size();
    }
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(vertex_count * sizeof(ms::Vertex)),
                 nullptr, GL_DYNAMIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh_.ebo);
    if (index_count > 0) {
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(index_count * sizeof(std::uint32_t)),
                     doc_->model().mesh.indices.data(), GL_STATIC_DRAW);
    } else {
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW);
    }

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(ms::Vertex)),
                          reinterpret_cast<const void*>(offsetof(ms::Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(ms::Vertex)),
                          reinterpret_cast<const void*>(offsetof(ms::Vertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(ms::Vertex)),
                          reinterpret_cast<const void*>(offsetof(ms::Vertex, color)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE,
                          static_cast<GLsizei>(sizeof(ms::Vertex)),
                          reinterpret_cast<const void*>(offsetof(ms::Vertex, uv)));
    glBindVertexArray(0);

    mesh_.index_count = static_cast<GLsizei>(index_count);
}

void ViewportWidget::upload_textures() {
    for (GLuint texture : textures_) {
        glDeleteTextures(1, &texture);
    }
    textures_.clear();
    if (doc_ == nullptr) {
        return;
    }
    const unsigned char white_pixel[4] = {255, 255, 255, 255};
    for (const ms::TextureData& decoded : doc_->textures()) {
        GLuint id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        if (decoded.valid()) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, decoded.width,
                         decoded.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                         decoded.pixels.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                            GL_LINEAR_MIPMAP_LINEAR);
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, white_pixel);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        textures_.push_back(id);
    }
}

void ViewportWidget::release_model_resources() {
    for (GLuint texture : textures_) {
        glDeleteTextures(1, &texture);
    }
    textures_.clear();
    if (mesh_.vao != 0) {
        glDeleteVertexArrays(1, &mesh_.vao);
        glDeleteBuffers(1, &mesh_.vbo);
        glDeleteBuffers(1, &mesh_.ebo);
        mesh_ = GlMesh{};
    }
}

void ViewportWidget::release_2d_resources() {
    for (auto& entry : textures_2d_) {
        if (entry.second != 0) {
            glDeleteTextures(1, &entry.second);
        }
    }
    textures_2d_.clear();
    if (quad_vao_ != 0) {
        glDeleteVertexArrays(1, &quad_vao_);
        quad_vao_ = 0;
    }
    if (quad_vbo_ != 0) {
        glDeleteBuffers(1, &quad_vbo_);
        quad_vbo_ = 0;
    }
    if (quad_program_ != 0) {
        glDeleteProgram(quad_program_);
        quad_program_ = 0;
    }
}

void ViewportWidget::release_gl_resources() {
    release_model_resources();
    release_2d_resources();
    if (grid_.vao != 0) {
        glDeleteVertexArrays(1, &grid_.vao);
        glDeleteBuffers(1, &grid_.vbo);
        glDeleteBuffers(1, &grid_.ebo);
        grid_ = GlMesh{};
    }
    if (line_vao_ != 0) {
        glDeleteVertexArrays(1, &line_vao_);
        glDeleteBuffers(1, &line_vbo_);
        line_vao_ = 0;
        line_vbo_ = 0;
        line_capacity_ = 0;
    }
    if (white_texture_ != 0) {
        glDeleteTextures(1, &white_texture_);
        white_texture_ = 0;
    }
    if (mesh_program_ != 0) {
        glDeleteProgram(mesh_program_);
        mesh_program_ = 0;
    }
    if (line_program_ != 0) {
        glDeleteProgram(line_program_);
        line_program_ = 0;
    }
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

void ViewportWidget::paintGL() {
    render_scene();
}

void ViewportWidget::render_scene() {
    const qreal dpr = devicePixelRatioF();
    glViewport(0, 0,
               static_cast<GLsizei>(std::lround(static_cast<double>(width()) * dpr)),
               static_cast<GLsizei>(std::lround(static_cast<double>(height()) * dpr)));
    glClearColor(0.055f, 0.063f, 0.082f, 1.0f);  // Stitch base #0E1015
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    if (mode_ == Mode::TwoD) {
        render_scene_2d();
        return;
    }

    const float aspect = (height() > 0)
                             ? static_cast<float>(width()) / static_cast<float>(height())
                             : 1.0f;
    const ms::mat4 view_proj = camera_.view_projection(aspect);

    if (show_grid_) {
        draw_grid(view_proj);
    }
    draw_mesh(view_proj);
    draw_bones(view_proj);
}

void ViewportWidget::draw_grid(const ms::mat4& view_proj) {
    if (grid_.vao == 0 || line_program_ == 0) {
        return;
    }
    glUseProgram(line_program_);
    glUniformMatrix4fv(glGetUniformLocation(line_program_, "u_mvp"), 1, GL_FALSE,
                       glm::value_ptr(view_proj));
    glUniform1f(glGetUniformLocation(line_program_, "u_point_size"), 1.0f);
    glBindVertexArray(grid_.vao);
    glDrawElements(GL_LINES, grid_.index_count, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}

void ViewportWidget::draw_mesh(const ms::mat4& view_proj) {
    if (!show_model_ || doc_ == nullptr || !doc_->valid() || mesh_.vao == 0 ||
        mesh_program_ == 0 || mesh_.index_count == 0) {
        return;
    }
    const ms::MeshData skinned = doc_->skinned_mesh();
    if (skinned.vertices.empty()) {
        return;
    }
    glBindBuffer(GL_ARRAY_BUFFER, mesh_.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(skinned.vertices.size() * sizeof(ms::Vertex)),
                 skinned.vertices.data(), GL_DYNAMIC_DRAW);

    glUseProgram(mesh_program_);
    const ms::mat4 model(1.0f);
    const ms::mat4 mvp = view_proj * model;
    glUniformMatrix4fv(glGetUniformLocation(mesh_program_, "u_mvp"), 1, GL_FALSE,
                       glm::value_ptr(mvp));
    glUniformMatrix4fv(glGetUniformLocation(mesh_program_, "u_model"), 1,
                       GL_FALSE, glm::value_ptr(model));
    glUniform1i(glGetUniformLocation(mesh_program_, "u_tex"), 0);
    glActiveTexture(GL_TEXTURE0);

    glBindVertexArray(mesh_.vao);
    for (const ms::Material& material : doc_->model().materials) {
        if (material.index_count == 0) {
            continue;
        }
        if (material.double_sided) {
            glDisable(GL_CULL_FACE);
        } else {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glFrontFace(GL_CCW);
        }
        GLuint texture = white_texture_;
        if (material.texture >= 0 &&
            material.texture < static_cast<int>(textures_.size())) {
            texture = textures_[static_cast<std::size_t>(material.texture)];
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform4f(glGetUniformLocation(mesh_program_, "u_diffuse"),
                    material.diffuse.r, material.diffuse.g, material.diffuse.b,
                    material.diffuse.a);
        glDrawElements(
            GL_TRIANGLES, static_cast<GLsizei>(material.index_count),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(
                static_cast<std::uintptr_t>(material.index_offset) *
                sizeof(std::uint32_t)));
    }
    glBindVertexArray(0);
    glDisable(GL_CULL_FACE);
}

void ViewportWidget::draw_bones(const ms::mat4& view_proj) {
    if (!show_bones_ || doc_ == nullptr || !doc_->valid() ||
        line_program_ == 0 || line_vao_ == 0) {
        return;
    }
    const ms::Skeleton& skeleton = doc_->model().skeleton;
    const ms::Pose& pose = doc_->pose();
    if (skeleton.empty() || pose.global.size() != skeleton.size()) {
        return;
    }

    std::vector<LineVertex> segments;
    std::vector<LineVertex> points;
    segments.reserve(skeleton.size() * 2 + 8);
    points.reserve(skeleton.size() + 1);

    const ms::vec3 joint_color(0.42f, 0.50f, 0.64f);
    for (std::size_t i = 0; i < skeleton.size(); ++i) {
        const ms::vec3 position(pose.global[i][3]);
        const int parent = skeleton.bone(static_cast<int>(i)).parent;
        if (parent >= 0 && static_cast<std::size_t>(parent) < skeleton.size()) {
            const ms::vec3 parent_position(
                pose.global[static_cast<std::size_t>(parent)][3]);
            segments.push_back({parent_position, joint_color});
            segments.push_back({position, joint_color});
        }
        points.push_back({position, joint_color});
    }
    const std::size_t joint_point_count = points.size();

    const int selected = selected_bone_;
    bool has_selected_point = false;
    if (selected >= 0 && selected < static_cast<int>(skeleton.size())) {
        const ms::mat4 global = pose.global[static_cast<std::size_t>(selected)];
        const ms::vec3 origin(global[3]);
        const ms::mat3 basis(global);
        const float radius =
            (doc_->bounds().valid() ? doc_->bounds().radius : 1.0f);
        const float length = std::max(0.8f, radius * 0.22f);
        for (int axis = 0; axis < 3; ++axis) {
            segments.push_back({origin, kAxisColor[axis]});
            segments.push_back({origin + basis[axis] * length, kAxisColor[axis]});
        }
        const int parent = skeleton.bone(selected).parent;
        if (parent >= 0) {
            const ms::vec3 parent_position(
                pose.global[static_cast<std::size_t>(parent)][3]);
            segments.push_back({parent_position, ms::vec3(0.95f, 0.80f, 0.35f)});
            segments.push_back({origin, ms::vec3(0.95f, 0.80f, 0.35f)});
        }
        points.push_back({origin, ms::vec3(1.0f, 1.0f, 1.0f)});
        has_selected_point = true;
    }

    const std::size_t segment_vertices = segments.size();
    segments.insert(segments.end(), points.begin(), points.end());
    if (segments.empty()) {
        return;
    }

    glBindBuffer(GL_ARRAY_BUFFER, line_vbo_);
    const GLsizeiptr bytes =
        static_cast<GLsizeiptr>(segments.size() * sizeof(LineVertex));
    if (bytes > line_capacity_) {
        glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_DYNAMIC_DRAW);
        line_capacity_ = bytes;
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, segments.data());

    glUseProgram(line_program_);
    glUniformMatrix4fv(glGetUniformLocation(line_program_, "u_mvp"), 1, GL_FALSE,
                       glm::value_ptr(view_proj));
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(line_vao_);

    if (segment_vertices > 0) {
        glUniform1f(glGetUniformLocation(line_program_, "u_point_size"), 1.0f);
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(segment_vertices));
    }
    if (joint_point_count > 0) {
        glUniform1f(glGetUniformLocation(line_program_, "u_point_size"), 4.0f);
        glDrawArrays(GL_POINTS, static_cast<GLsizei>(segment_vertices),
                     static_cast<GLsizei>(joint_point_count));
    }
    if (has_selected_point) {
        glUniform1f(glGetUniformLocation(line_program_, "u_point_size"), 9.0f);
        glDrawArrays(GL_POINTS,
                     static_cast<GLsizei>(segment_vertices + joint_point_count),
                     1);
    }

    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

// ---------------------------------------------------------------------------
// Overlay placement
// ---------------------------------------------------------------------------

void ViewportWidget::layout_overlays() {
    if (top_bar_ != nullptr) {
        top_bar_->setGeometry(12, 12, std::min(width() - 24, 640), 56);
    }
    if (handles_ != nullptr) {
        const int panel_width = 244;
        const int panel_height = 140;
        const int margin = 14;
        handles_->setGeometry(width() - margin - panel_width,
                              height() - margin - panel_height, panel_width,
                              panel_height);
    }
}

void ViewportWidget::refresh_overlays() {
    if (top_bar_ != nullptr) {
        top_bar_->update();
    }
    if (handles_ != nullptr) {
        handles_->update();
    }
}

void ViewportWidget::resizeEvent(QResizeEvent* event) {
    QOpenGLWidget::resizeEvent(event);
    layout_overlays();
}

float ViewportWidget::handle_value(int axis) const {
    if (doc_ == nullptr || !doc_->valid() || selected_bone_ < 0) {
        return 0.0f;
    }
    // Local mode reports the parent-relative delta (the numbers the Bone
    // Manipulation panel edits); Global mode reports the model-space pose.
    if (handle_local_) {
        const ms::Transform delta = doc_->bone_delta(selected_bone_);
        return handle_rotate_ ? delta.rotation[axis] : delta.position[axis];
    }
    if (handle_rotate_) {
        return doc_->bone_global_rotation(selected_bone_)[axis];
    }
    return doc_->bone_global_position(selected_bone_)[axis];
}

void ViewportWidget::apply_axis_drag(int axis, int dx) {
    if (doc_ == nullptr || !doc_->valid() || selected_bone_ < 0 || axis < 0 ||
        axis > 2) {
        return;
    }
    const ms::mat4 global = doc_->pose().global[static_cast<std::size_t>(
        selected_bone_)];
    const ms::vec3 origin(global[3]);
    const ms::mat3 basis(global);

    ms::vec3 direction(0.0f);
    direction[axis] = 1.0f;
    if (handle_local_) {
        direction = glm::normalize(basis * direction);
    }

    if (handle_rotate_) {
        const float degrees = static_cast<float>(dx) * 0.55f;
        const ms::mat4 rotation = glm::rotate(
            ms::mat4(1.0f), glm::radians(degrees), direction);
        const ms::mat4 to_origin = glm::translate(ms::mat4(1.0f), origin);
        const ms::mat4 from_origin = glm::translate(ms::mat4(1.0f), -origin);
        doc_->set_bone_global(selected_bone_,
                              to_origin * rotation * from_origin * global);
    } else {
        const float radius =
            (doc_->bounds().valid() ? doc_->bounds().radius : 1.0f);
        const float amount = static_cast<float>(dx) * 0.002f * radius;
        ms::mat4 moved = global;
        moved[3] += ms::vec4(direction * amount, 0.0f);
        doc_->set_bone_global(selected_bone_, moved);
    }
    refresh_overlays();
    emit pose_edited();
    update();
}

// ---------------------------------------------------------------------------
// 2D cutout mode
// ---------------------------------------------------------------------------

void ViewportWidget::set_2d_document(ms::Scene2DDocument* document) {
    doc_2d_ = document;
    update();
}

void ViewportWidget::scene_2d_changed() {
    if (isValid()) {
        makeCurrent();
        for (auto& entry : textures_2d_) {
            if (entry.second != 0) {
                glDeleteTextures(1, &entry.second);
            }
        }
        textures_2d_.clear();
        doneCurrent();
    }
    update();
}

void ViewportWidget::set_mode(Mode mode) {
    if (mode_ == mode) {
        return;
    }
    mode_ = mode;
    if (mode_ == Mode::TwoD) {
        // The 2D camera is the same Camera type: orthographic, `distance` is
        // the visible half-height in pixels and target.xy the pan.
        camera_.target = ms::vec3(0.0f);
        camera_.distance = 360.0f;
        camera_.orthographic = true;
        camera_.yaw = 0.0f;
        camera_.pitch = 0.0f;
        camera_.roll = 0.0f;
    } else {
        camera_.orthographic = false;
        reset_camera();
    }
    if (handles_ != nullptr) {
        handles_->setVisible(mode_ == Mode::ThreeD);
    }
    refresh_overlays();
    update();
}

void ViewportWidget::set_onion_skin(bool enabled, int prev_frames,
                                    int next_frames, float opacity) {
    onion_.enabled = enabled;
    onion_.prev_frames = std::max(0, prev_frames);
    onion_.next_frames = std::max(0, next_frames);
    onion_.opacity = std::clamp(opacity, 0.0f, 1.0f);
    update();
}

void ViewportWidget::set_frame_2d(int frame) {
    frame_2d_ = frame;
    refresh_overlays();
    update();
}

void ViewportWidget::set_frame_range_2d(int start, int end) {
    frame_start_2d_ = std::min(start, end);
    frame_end_2d_ = std::max(start, end);
    update();
}

GLuint ViewportWidget::texture_for_path(const std::string& path) {
    if (path.empty()) {
        return 0;
    }
    const auto found = textures_2d_.find(path);
    if (found != textures_2d_.end()) {
        return found->second;
    }
    const ms::TextureData decoded = ms::load_texture_file_2d(path);
    GLuint texture = 0;
    if (decoded.valid()) {
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, decoded.width, decoded.height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, decoded.pixels.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    // A failed decode is cached as 0 so a missing file is not re-read per frame.
    textures_2d_[path] = texture;
    return texture;
}

void ViewportWidget::draw_layers_2d(const ms::vec4& tint, float opacity) {
    if (doc_2d_ == nullptr || quad_program_ == 0 || quad_vao_ == 0) {
        return;
    }
    const float aspect = (height() > 0)
                             ? static_cast<float>(width()) /
                                   static_cast<float>(height())
                             : 1.0f;
    const ms::mat4 view_proj = camera_.projection_matrix_2d(aspect);
    const ms::Scene2D& scene = doc_2d_->scene();

    glUseProgram(quad_program_);
    glBindVertexArray(quad_vao_);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(glGetUniformLocation(quad_program_, "u_texture"), 0);
    const GLint mvp_location = glGetUniformLocation(quad_program_, "u_mvp");
    const GLint tint_location = glGetUniformLocation(quad_program_, "u_tint");

    for (ms::LayerId id : scene.draw_order()) {
        const ms::Layer2D& layer = scene.layers()[static_cast<std::size_t>(id)];
        if (!layer.visible) {
            continue;
        }
        const std::string& path = layer.active_image_path();
        const ms::vec2 size = layer.active_size();
        if (path.empty() || size.x <= 0.0f || size.y <= 0.0f) {
            continue;
        }
        const GLuint texture = texture_for_path(path);
        if (texture == 0) {
            continue;
        }
        // Pixel-space quad, y down, uv (0,0) at the top-left: the 2D image
        // decoder does not flip rows, so this matches the file's orientation.
        const float vertices[16] = {
            0.0f,    0.0f,     0.0f, 0.0f, size.x, 0.0f,     1.0f, 0.0f,
            size.x,  size.y,   1.0f, 1.0f, 0.0f,  size.y,   0.0f, 1.0f};
        glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);

        const ms::mat4 mvp = view_proj * scene.world_matrix(id);
        glUniformMatrix4fv(mvp_location, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniform4f(tint_location, tint.x * layer.tint.x, tint.y * layer.tint.y,
                    tint.z * layer.tint.z,
                    tint.w * layer.tint.w * layer.opacity * opacity);
        glBindTexture(GL_TEXTURE_2D, texture);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
    }
    glBindVertexArray(0);
}

void ViewportWidget::render_scene_2d() {
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (doc_2d_ != nullptr && doc_2d_->valid()) {
        if (onion_.enabled) {
            const std::vector<ms::OnionFrame> ghosts = ms::onion_skin_window(
                onion_, frame_2d_, frame_start_2d_, frame_end_2d_);
            if (!ghosts.empty()) {
                // Sampling a ghost rewrites the live layer transforms, so the
                // current frame's pose is restored before it is drawn.
                const std::vector<ms::Layer2D> saved = doc_2d_->scene().layers();
                for (const ms::OnionFrame& ghost : ghosts) {
                    doc_2d_->apply_frame(static_cast<float>(ghost.frame));
                    draw_layers_2d(ms::onion_ghost_tint(ghost.offset,
                                                        onion_.opacity),
                                   1.0f);
                }
                doc_2d_->scene().layers() = saved;
            }
        }
        draw_layers_2d(ms::vec4(1.0f), 1.0f);
    }

    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void ViewportWidget::mousePressEvent(QMouseEvent* event) {
    setFocus();
    last_pos_ = event->pos();
    press_pos_ = event->pos();
    press_was_left_ = (event->button() == Qt::LeftButton) &&
                      (event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier)) == 0;

    if (event->button() == Qt::RightButton) {
        nav_ = NavMode::Orbit;
        event->accept();
        return;
    }
    if (event->button() == Qt::MiddleButton) {
        nav_ = NavMode::Pan;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        if ((event->modifiers() & Qt::ShiftModifier) != 0) {
            nav_ = NavMode::Pan;
            event->accept();
            return;
        }
        if ((event->modifiers() & Qt::AltModifier) != 0) {
            nav_ = NavMode::Orbit;
            event->accept();
            return;
        }
    }
    QOpenGLWidget::mousePressEvent(event);
}

void ViewportWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint position = event->pos();
    const int dx = position.x() - last_pos_.x();
    const int dy = position.y() - last_pos_.y();
    last_pos_ = position;
    if (nav_ == NavMode::Orbit) {
        camera_.orbit(static_cast<float>(dx), static_cast<float>(dy));
        refresh_overlays();
        update();
    } else if (nav_ == NavMode::Pan) {
        camera_.pan(static_cast<float>(dx), static_cast<float>(dy),
                    static_cast<float>(height()));
        refresh_overlays();
        update();
    }
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* event) {
    const bool was_click =
        press_was_left_ && event->button() == Qt::LeftButton &&
        (event->pos() - press_pos_).manhattanLength() < 5;
    press_was_left_ = false;
    nav_ = NavMode::None;
    if (was_click && mode_ == Mode::TwoD && doc_2d_ != nullptr &&
        doc_2d_->valid() && width() > 0 && height() > 0) {
        const ms::vec2 normalized(
            static_cast<float>(event->pos().x()) / static_cast<float>(width()),
            static_cast<float>(event->pos().y()) / static_cast<float>(height()));
        const float aspect = static_cast<float>(width()) /
                             static_cast<float>(height());
        const ms::vec2 world = camera_.screen_to_world_2d(normalized, aspect);
        // A miss keeps the current layer: clearing on empty space would empty
        // the 2D dock every time the user clicks the background.
        const ms::LayerId picked = doc_2d_->scene().pick_layer(world);
        if (picked >= 0) {
            doc_2d_->select(picked);
            emit layer_selected(static_cast<int>(picked));
        }
        refresh_overlays();
        update();
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

void ViewportWidget::wheelEvent(QWheelEvent* event) {
    const float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
    camera_.zoom(steps);
    refresh_overlays();
    update();
    event->accept();
}
