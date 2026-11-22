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

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QResizeEvent>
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
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

void BezierPreviewWidget::set_bezier(const ms::Bezier& bezier) {
    bezier_ = bezier;
    update();
}

void BezierPreviewWidget::set_editable(bool editable) {
    editable_ = editable;
    setCursor(editable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

QRectF BezierPreviewWidget::plot_rect() const {
    return QRectF(rect().adjusted(1, 1, -1, -1)).adjusted(10, 10, -10, -10);
}

QPointF BezierPreviewWidget::to_widget(const ms::vec2& point) const {
    const QRectF plot = plot_rect();
    return QPointF(plot.left() + static_cast<double>(point.x) * plot.width(),
                   plot.bottom() - static_cast<double>(point.y) * plot.height());
}

int BezierPreviewWidget::handle_at(const QPointF& position) const {
    const QPointF first = to_widget(bezier_.cp1);
    const QPointF second = to_widget(bezier_.cp2);
    if (QLineF(position, first).length() <= 12.0) {
        return 0;
    }
    if (QLineF(position, second).length() <= 12.0) {
        return 1;
    }
    return -1;
}

void BezierPreviewWidget::mousePressEvent(QMouseEvent* event) {
    if (!editable_ || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    dragging_ = handle_at(event->position());
    if (dragging_ >= 0) {
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void BezierPreviewWidget::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_ < 0) {
        if (editable_) {
            setCursor(handle_at(event->position()) >= 0 ? Qt::OpenHandCursor
                                                        : Qt::PointingHandCursor);
        }
        QWidget::mouseMoveEvent(event);
        return;
    }
    const QRectF plot = plot_rect();
    const double x = std::clamp(
        (event->position().x() - plot.left()) / std::max(1.0, plot.width()), 0.0, 1.0);
    const double y = std::clamp(
        (plot.bottom() - event->position().y()) / std::max(1.0, plot.height()), 0.0, 1.0);
    if (dragging_ == 0) {
        bezier_.cp1 = ms::vec2(static_cast<float>(x), static_cast<float>(y));
    } else {
        bezier_.cp2 = ms::vec2(static_cast<float>(x), static_cast<float>(y));
    }
    emit bezier_edited(bezier_);
    update();
    event->accept();
}

void BezierPreviewWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (dragging_ >= 0) {
        dragging_ = -1;
        setCursor(editable_ ? Qt::PointingHandCursor : Qt::ArrowCursor);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void BezierPreviewWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF area = QRectF(rect().adjusted(1, 1, -1, -1));
    painter.setPen(QPen(QColor(38, 43, 56), 1));
    painter.setBrush(QColor(24, 28, 37));
    painter.drawRoundedRect(area, 5, 5);

    const QRectF plot = plot_rect();
    painter.setPen(QPen(QColor(255, 255, 255, 16), 1));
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
        const ms::vec2 point = bezier_.eval(static_cast<float>(t));
        const QPointF mapped = to_widget(point);
        if (i == 0) {
            path.moveTo(mapped);
        } else {
            path.lineTo(mapped);
        }
    }
    painter.setPen(QPen(QColor(20, 184, 166), 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);

    const QPointF control1 = to_widget(bezier_.cp1);
    const QPointF control2 = to_widget(bezier_.cp2);
    painter.setPen(QPen(QColor(255, 255, 255, 46), 1, Qt::DashLine));
    painter.drawLine(QPointF(plot.left(), plot.bottom()), control1);
    painter.drawLine(QPointF(plot.right(), plot.top()), control2);
    painter.setPen(QPen(QColor(255, 255, 255, 90), 1));
    painter.setBrush(QColor(45, 212, 191));
    painter.drawEllipse(control1, editable_ ? 5.0 : 3.0, editable_ ? 5.0 : 3.0);
    painter.drawEllipse(control2, editable_ ? 5.0 : 3.0, editable_ ? 5.0 : 3.0);
}

// ---------------------------------------------------------------------------
// Dope sheet
// ---------------------------------------------------------------------------

namespace {

constexpr int kGutter = 104;
constexpr int kRuler = 20;
constexpr int kRowHeight = 18;

}  // namespace

DopeSheetWidget::DopeSheetWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(170);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void DopeSheetWidget::set_clip(const ms::AnimationClip* clip) {
    rows_.clear();
    mode_2d_ = false;
    if (clip != nullptr) {
        if (!clip->camera_track.empty()) {
            DopeSheetRow row;
            row.label = tr("Camera");
            row.color = QColor(150, 120, 230);
            row.kind = DopeKind::Camera;
            for (const ms::CameraKey& key : clip->camera_track.keys) {
                row.frames.push_back(key.frame);
            }
            rows_.push_back(row);
        }
        for (const ms::BoneTrack& track : clip->bone_tracks) {
            if (track.keys.empty()) {
                continue;
            }
            DopeSheetRow row;
            row.label = QString::fromStdString(track.name);
            row.color = QColor(64, 196, 226);
            row.kind = DopeKind::Bone;
            row.track = track.name;
            for (const ms::BoneKey& key : track.keys) {
                row.frames.push_back(key.frame);
            }
            rows_.push_back(row);
        }
        for (const ms::ScalarTrack& track : clip->scalar_tracks) {
            if (track.keys.empty()) {
                continue;
            }
            DopeSheetRow row;
            row.label = QString::fromStdString(track.name);
            row.color = QColor(20, 184, 166);
            row.kind = DopeKind::Scalar;
            row.track = track.name;
            for (const ms::ScalarKey& key : track.keys) {
                row.frames.push_back(key.frame);
            }
            rows_.push_back(row);
        }
    }
    selected_row_ = -1;
    selected_frame_ = 0;
    update();
}

void DopeSheetWidget::set_layer_tracks(
    const std::vector<ms::Layer2DTrack>* tracks) {
    rows_.clear();
    mode_2d_ = true;
    if (tracks != nullptr) {
        for (const ms::Layer2DTrack& track : *tracks) {
            if (track.empty()) {
                continue;
            }
            DopeSheetRow row;
            row.label = QString::fromStdString(track.name);
            row.color = QColor(255, 170, 90);
            row.kind = DopeKind::Layer2D;
            row.track = track.name;
            const auto collect = [&row](const auto& channel) {
                for (const auto& key : channel.keys) {
                    row.frames.push_back(key.frame);
                }
            };
            collect(track.position);
            collect(track.scale);
            collect(track.rotation);
            collect(track.opacity);
            collect(track.variant);
            std::sort(row.frames.begin(), row.frames.end());
            row.frames.erase(std::unique(row.frames.begin(), row.frames.end()),
                             row.frames.end());
            rows_.push_back(row);
        }
    }
    selected_row_ = -1;
    selected_frame_ = 0;
    update();
}

void DopeSheetWidget::clear_rows() {
    rows_.clear();
    selected_row_ = -1;
    selected_frame_ = 0;
    update();
}

void DopeSheetWidget::set_mode_2d(bool mode_2d) {
    mode_2d_ = mode_2d;
    update();
}

void DopeSheetWidget::set_frame_range(int start, int end) {
    start_ = std::max(1, start);
    end_ = std::max(start_ + 1, end);
    update();
}

void DopeSheetWidget::set_current_frame(int frame) {
    if (frame == current_) {
        return;
    }
    current_ = frame;
    update();
}

void DopeSheetWidget::clear_selection() {
    selected_row_ = -1;
    selected_frame_ = 0;
    update();
}

const DopeSheetRow* DopeSheetWidget::selected_row_data() const {
    if (selected_row_ < 0 ||
        selected_row_ >= static_cast<int>(rows_.size())) {
        return nullptr;
    }
    return &rows_[static_cast<std::size_t>(selected_row_)];
}

QRect DopeSheetWidget::body_rect() const {
    return QRect(kGutter, kRuler, std::max(1, width() - kGutter),
                 std::max(1, height() - kRuler));
}

double DopeSheetWidget::frame_to_x(int frame) const {
    const QRect body = body_rect();
    const double span = static_cast<double>(end_ - start_);
    const double t = span > 0.0
                         ? static_cast<double>(frame - start_) / span
                         : 0.0;
    return static_cast<double>(body.left()) +
           std::clamp(t, 0.0, 1.0) * static_cast<double>(body.width() - 1);
}

int DopeSheetWidget::x_to_frame(double x) const {
    const QRect body = body_rect();
    const double t = std::clamp(
        (x - static_cast<double>(body.left())) /
            std::max(1.0, static_cast<double>(body.width() - 1)),
        0.0, 1.0);
    return start_ + static_cast<int>(std::lround(
                        t * static_cast<double>(end_ - start_)));
}

int DopeSheetWidget::row_at(int y) const {
    const int index = (y - body_rect().top()) / kRowHeight;
    if (index < 0 || index >= static_cast<int>(rows_.size())) {
        return -1;
    }
    return index;
}

void DopeSheetWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    update();
}

void DopeSheetWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRect frame = rect().adjusted(0, 0, -1, -1);
    painter.setPen(QPen(QColor(38, 43, 56), 1));
    painter.setBrush(QColor(18, 21, 28));
    painter.drawRoundedRect(frame, 6, 6);

    const QRect body = body_rect();
    painter.setClipRect(frame.adjusted(1, 1, -1, -1));

    // Ruler: a tick every `step` frames, labelled.
    const int span = std::max(1, end_ - start_);
    int step = 1;
    while (static_cast<double>(step) * static_cast<double>(body.width()) /
               static_cast<double>(span) <
           34.0) {
        step *= (step == 1) ? 5 : 2;
    }
    painter.setPen(QPen(QColor(38, 43, 56), 1));
    painter.setBrush(QColor(22, 25, 34));
    painter.drawRect(QRect(body.left(), 0, body.width(), kRuler));
    QFont ruler_font = painter.font();
    ruler_font.setPointSizeF(7.5);
    painter.setFont(ruler_font);
    for (int f = start_; f <= end_; ++f) {
        const bool major = (f - start_) % step == 0;
        if (!major) {
            continue;
        }
        const int x = static_cast<int>(std::lround(frame_to_x(f)));
        painter.setPen(QPen(QColor(52, 60, 78), 1));
        painter.drawLine(x, kRuler - 5, x, kRuler - 1);
        painter.drawLine(x, body.top(), x, body.bottom());
        painter.setPen(QColor(122, 133, 148));
        painter.drawText(QRect(x - 18, 1, 36, kRuler - 6),
                         Qt::AlignCenter, QString::number(f));
    }

    if (rows_.empty()) {
        painter.setPen(QColor(110, 121, 136));
        painter.drawText(body, Qt::AlignCenter,
                         mode_2d_ ? tr("No 2D layer keys yet")
                                  : tr("No keys — load a motion or key a bone"));
    }

    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const int top = body.top() + static_cast<int>(i) * kRowHeight;
        if (top > body.bottom()) {
            break;
        }
        const DopeSheetRow& row = rows_[i];
        const QRect row_rect(body.left(), top, body.width(), kRowHeight);
        if (static_cast<int>(i) == selected_row_) {
            painter.fillRect(row_rect, QColor(20, 184, 166, 34));
        } else if (static_cast<int>(i) == hover_row_) {
            painter.fillRect(row_rect, QColor(255, 255, 255, 10));
        }

        // Gutter label with its colour chip.
        painter.setPen(Qt::NoPen);
        painter.setBrush(row.color);
        painter.drawRoundedRect(QRect(4, top + 6, 3, kRowHeight - 12), 1, 1);
        QFont label_font = painter.font();
        label_font.setPointSizeF(8.5);
        painter.setFont(label_font);
        painter.setPen(static_cast<int>(i) == selected_row_ ? QColor(126, 231, 216)
                                                           : QColor(178, 190, 203));
        const QRect label_rect(11, top, kGutter - 16, kRowHeight);
        painter.drawText(label_rect, Qt::AlignVCenter | Qt::AlignLeft,
                         painter.fontMetrics().elidedText(
                             row.label, Qt::ElideRight, label_rect.width()));

        // Diamonds.
        for (int key_frame : row.frames) {
            const double x = frame_to_x(key_frame);
            const double y = static_cast<double>(top) + kRowHeight / 2.0;
            const bool selected = static_cast<int>(i) == selected_row_ &&
                                  key_frame == selected_frame_;
            QPolygonF diamond;
            const double radius = selected ? 6.0 : 4.6;
            diamond << QPointF(x, y - radius) << QPointF(x + radius, y)
                    << QPointF(x, y + radius) << QPointF(x - radius, y);
            painter.setPen(QPen(selected ? QColor(255, 255, 255)
                                         : QColor(12, 15, 20),
                                selected ? 1.4 : 1.0));
            painter.setBrush(row.color);
            painter.drawPolygon(diamond);
        }
    }

    // Playhead.
    const double playhead = frame_to_x(current_);
    painter.setPen(QPen(QColor(20, 184, 166, 220), 1.5));
    painter.drawLine(QPointF(playhead, 0), QPointF(playhead, height() - 1));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(20, 184, 166));
    QPolygonF head;
    head << QPointF(playhead - 4, 0) << QPointF(playhead + 4, 0)
         << QPointF(playhead, 5);
    painter.drawPolygon(head);

    painter.setClipping(false);
    painter.setPen(QPen(QColor(38, 43, 56), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(kGutter, 0, kGutter, height());
    painter.drawRoundedRect(frame, 6, 6);
}

void DopeSheetWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint position = event->pos();
    if (position.y() < kRuler) {
        emit frame_requested(x_to_frame(position.x()));
        event->accept();
        return;
    }
    const int row = row_at(position.y());
    if (position.x() < kGutter) {
        if (row >= 0) {
            selected_row_ = row;
            selected_frame_ = 0;
            emit row_activated(row);
            update();
        }
        event->accept();
        return;
    }
    if (row >= 0) {
        const DopeSheetRow& row_data = rows_[static_cast<std::size_t>(row)];
        const int frame = x_to_frame(position.x());
        const double x = frame_to_x(frame);
        for (int key_frame : row_data.frames) {
            if (std::abs(frame_to_x(key_frame) - x) <= 6.0 &&
                std::abs(key_frame - frame) <= 1) {
                selected_row_ = row;
                selected_frame_ = key_frame;
                emit key_activated(row, key_frame);
                emit frame_requested(key_frame);
                update();
                event->accept();
                return;
            }
        }
    }
    emit frame_requested(x_to_frame(position.x()));
    event->accept();
}

void DopeSheetWidget::mouseMoveEvent(QMouseEvent* event) {
    const int row = row_at(event->pos().y());
    if (row != hover_row_) {
        hover_row_ = row;
        update();
    }
    QWidget::mouseMoveEvent(event);
}
