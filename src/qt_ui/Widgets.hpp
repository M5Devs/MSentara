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

#include <QColor>
#include <QColor>
#include <QFrame>
#include <QRectF>
#include <QWidget>
#include <string>
#include <vector>

#include "core/Animation.hpp"
#include "core/AudioAnalysis.hpp"

class QLabel;
class QVBoxLayout;

// A compact MMD-style control panel: a colour-coded header strip above a body
// layout. The strip is what gives the bottom dock its five distinguishable
// boxes without resorting to heavy borders.
class PanelBox : public QFrame {
    Q_OBJECT
public:
    PanelBox(const QString& title, const QColor& accent,
             QWidget* parent = nullptr);

    QVBoxLayout* body() const { return body_; }

private:
    QVBoxLayout* body_ = nullptr;
};

// The audio track strip under the timeline: one bar per frame, plus a playhead.
class AudioWaveformWidget : public QWidget {
    Q_OBJECT
public:
    explicit AudioWaveformWidget(QWidget* parent = nullptr);

    void set_envelope(const ms::AudioEnvelope& envelope);
    void clear();
    void set_playhead(double frame, double frames_per_second);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ms::AudioEnvelope envelope_;
    double playhead_frame_ = 0.0;
    double fps_ = 30.0;
};

// A cubic-Bezier easing preview whose two control handles (x1,y1) and (x2,y2)
// can be dragged directly on the curve.
class BezierPreviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit BezierPreviewWidget(QWidget* parent = nullptr);

    const ms::Bezier& bezier() const { return bezier_; }
    void set_bezier(const ms::Bezier& bezier);
    void set_editable(bool editable);
    bool editable() const { return editable_; }

signals:
    // Emitted while a handle is dragged, so the selected key follows live.
    void bezier_edited(const ms::Bezier& bezier);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QRectF plot_rect() const;
    QPointF to_widget(const ms::vec2& point) const;
    int handle_at(const QPointF& position) const;

    ms::Bezier bezier_;
    bool editable_ = true;
    int dragging_ = -1;  // 0 = cp1, 1 = cp2, -1 = idle
};

// Which document a dope-sheet row points at.
enum class DopeKind { Camera = 0, Bone = 1, Scalar = 2, Layer2D = 3 };

// One row of the dope sheet: a track label, its colour chip and the frames that
// carry a key.
struct DopeSheetRow {
    QString label;
    QColor color;
    DopeKind kind = DopeKind::Camera;
    std::string track;  // bone / morph / 2D layer name (empty for the camera)
    std::vector<int> frames;
};

// The left dock's track list, upgraded to a real dope sheet: coloured diamond
// keyframe markers on frame columns, a frame ruler, a playhead, click-to-jump
// and key selection. Copy/Paste/Delete live in the dock and ask this widget
// which key is selected.
class DopeSheetWidget : public QWidget {
    Q_OBJECT
public:
    explicit DopeSheetWidget(QWidget* parent = nullptr);

    // Rebuilds the rows from a 3D clip (camera, bone and morph tracks).
    void set_clip(const ms::AnimationClip* clip);
    // Rebuilds the rows from 2D layer tracks (every keyed channel of a layer
    // collapses into one row, so a layer reads like a single animated part).
    void set_layer_tracks(const std::vector<ms::Layer2DTrack>* tracks);
    void clear_rows();

    void set_mode_2d(bool mode_2d);
    bool mode_2d() const { return mode_2d_; }

    void set_frame_range(int start, int end);
    void set_current_frame(int frame);

    bool has_selection() const { return selected_row_ >= 0; }
    int selected_row() const { return selected_row_; }
    int selected_frame() const { return selected_frame_; }
    const DopeSheetRow* selected_row_data() const;
    void clear_selection();

signals:
    void frame_requested(int frame);
    void key_activated(int row, int frame);
    void row_activated(int row);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    QRect body_rect() const;
    double frame_to_x(int frame) const;
    int x_to_frame(double x) const;
    int row_at(int y) const;

    std::vector<DopeSheetRow> rows_;
    int start_ = 1;
    int end_ = 60;
    int current_ = 1;
    int selected_row_ = -1;
    int selected_frame_ = 0;
    int hover_row_ = -1;
    bool mode_2d_ = false;
};
