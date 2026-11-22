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
#include <QFrame>
#include <QWidget>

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

// A small preview of the Bezier easing curve a new key will carry.
class BezierPreviewWidget : public QWidget {
    Q_OBJECT
public:
    explicit BezierPreviewWidget(QWidget* parent = nullptr);

    const ms::Bezier& bezier() const { return bezier_; }
    void set_bezier(const ms::Bezier& bezier);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ms::Bezier bezier_;
};
