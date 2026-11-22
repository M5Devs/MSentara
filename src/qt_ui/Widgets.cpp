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

#include "qt_ui/Widgets.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstddef>

PanelBox::PanelBox(const QString& title, const QColor& accent, QWidget* parent)
    : QFrame(parent) {
    setObjectName(QStringLiteral("panelBox"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* header = new QLabel(title, this);
    header->setObjectName(QStringLiteral("panelHeader"));
    header->setStyleSheet(
        QStringLiteral(
            "QLabel#panelHeader { background: rgba(%1, %2, %3, 52);"
            " color: #E8EBF2; border-bottom: 2px solid rgb(%1, %2, %3);"
            " padding: 4px 8px; font-weight: 600; }")
            .arg(accent.red())
            .arg(accent.green())
            .arg(accent.blue()));
    outer->addWidget(header);

    auto* body_widget = new QWidget(this);
    body_ = new QVBoxLayout(body_widget);
    body_->setContentsMargins(8, 7, 8, 8);
    body_->setSpacing(5);
    outer->addWidget(body_widget, 1);
}

AudioWaveformWidget::AudioWaveformWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(46);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void AudioWaveformWidget::set_envelope(const ms::AudioEnvelope& envelope) {
    envelope_ = envelope;
    update();
}

void AudioWaveformWidget::clear() {
    envelope_ = ms::AudioEnvelope{};
    update();
}

void AudioWaveformWidget::set_playhead(double frame,
                                       double frames_per_second) {
    playhead_frame_ = frame;
    fps_ = frames_per_second > 0.0 ? frames_per_second : 30.0;
    update();
}

void AudioWaveformWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF area = rect().adjusted(1, 1, -1, -1);
    painter.setPen(QPen(QColor(60, 60, 70), 1));
    painter.setBrush(QColor(26, 26, 31));
    painter.drawRoundedRect(area, 5, 5);

    if (envelope_.levels.empty()) {
        painter.setPen(QColor(112, 118, 132));
        painter.drawText(area, Qt::AlignCenter, tr("No audio"));
        return;
    }

    const int count = static_cast<int>(envelope_.levels.size());
    const double width = area.width();
    const double height = area.height();
    const double middle = area.top() + height * 0.5;
    const double bar_width = std::max(1.0, width / static_cast<double>(count));

    painter.setPen(Qt::NoPen);
    for (int i = 0; i < count; ++i) {
        const double level =
            std::clamp(static_cast<double>(envelope_.levels[static_cast<std::size_t>(i)]),
                       0.0, 1.0);
        const double x = area.left() + (static_cast<double>(i) + 0.5) * bar_width;
        const double half = std::max(0.5, level * height * 0.46);
        painter.setBrush(QColor(96, 152, 214, 210));
        painter.drawRect(QRectF(x - bar_width * 0.35, middle - half,
                                std::max(1.0, bar_width * 0.7), half * 2.0));
    }

    painter.setPen(QPen(QColor(255, 200, 96, 220), 1.5));
    const double progress =
        envelope_.frame_count > 0
            ? std::clamp(playhead_frame_ / static_cast<double>(envelope_.frame_count),
                         0.0, 1.0)
            : 0.0;
    const double x = area.left() + progress * width;
    painter.drawLine(QPointF(x, area.top() + 2), QPointF(x, area.bottom() - 2));
}

BezierPreviewWidget::BezierPreviewWidget(QWidget* parent) : QWidget(parent) {
    setMinimumSize(132, 74);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void BezierPreviewWidget::set_bezier(const ms::Bezier& bezier) {
    bezier_ = bezier;
    update();
}

void BezierPreviewWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF area = rect().adjusted(1, 1, -1, -1);
    painter.setPen(QPen(QColor(60, 60, 70), 1));
    painter.setBrush(QColor(26, 26, 31));
    painter.drawRoundedRect(area, 5, 5);

    const QRectF plot = area.adjusted(9, 9, -9, -9);
    painter.setPen(QPen(QColor(255, 255, 255, 18), 1));
    for (int i = 1; i < 4; ++i) {
        const double t = static_cast<double>(i) / 4.0;
        painter.drawLine(QPointF(plot.left() + t * plot.width(), plot.top()),
                         QPointF(plot.left() + t * plot.width(), plot.bottom()));
        painter.drawLine(QPointF(plot.left(), plot.top() + t * plot.height()),
                         QPointF(plot.right(), plot.top() + t * plot.height()));
    }

    QPainterPath path;
    const int samples = 48;
    for (int i = 0; i <= samples; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(samples);
        const ms::vec2 point =
            bezier_.eval(static_cast<float>(t));
        const QPointF mapped(plot.left() + static_cast<double>(point.x) * plot.width(),
                             plot.bottom() - static_cast<double>(point.y) * plot.height());
        if (i == 0) {
            path.moveTo(mapped);
        } else {
            path.lineTo(mapped);
        }
    }
    painter.setPen(QPen(QColor(71, 114, 179), 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);

    const QPointF control1(plot.left() + static_cast<double>(bezier_.cp1.x) * plot.width(),
                           plot.bottom() - static_cast<double>(bezier_.cp1.y) * plot.height());
    const QPointF control2(plot.left() + static_cast<double>(bezier_.cp2.x) * plot.width(),
                           plot.bottom() - static_cast<double>(bezier_.cp2.y) * plot.height());
    painter.setPen(QPen(QColor(255, 255, 255, 40), 1, Qt::DashLine));
    painter.drawLine(QPointF(plot.left(), plot.bottom()), control1);
    painter.drawLine(QPointF(plot.right(), plot.top()), control2);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(95, 168, 138));
    painter.drawEllipse(control1, 3, 3);
    painter.drawEllipse(control2, 3, 3);
}
