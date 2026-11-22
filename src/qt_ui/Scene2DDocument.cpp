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

#include "qt_ui/Scene2DDocument.hpp"

#include <algorithm>
#include <cmath>

#include "core/LipSync.hpp"
#include "platform/ImageIO.hpp"

namespace ms {

namespace {

// Mirrors the project loader in the sokol frontend: every stored field is the
// authored value, so it overwrites whatever the layer defaults were.
void apply_project_layer(Layer2D& layer, const ProjectLayer2D& src) {
    layer.pivot = src.pivot;
    layer.position = src.position;
    layer.rotation = src.rotation;
    layer.scale = src.scale;
    layer.z_order = src.z_order;
    layer.opacity = src.opacity;
    layer.tint = src.tint;
    layer.visible = src.visible;
    layer.bound_bone = src.bound_bone;
    layer.bind_offset = src.bind_offset;
    layer.variants.clear();
    for (const ProjectVariant2D& variant : src.variants) {
        LayerVariant out;
        out.name = variant.name;
        out.image_path = variant.image_path;
        layer.variants.push_back(std::move(out));
    }
    layer.active_variant = src.active_variant;
}

Bezier key_bezier(const ProjectKey2D& key) {
    Bezier bezier;
    bezier.cp1 = key.cp1;
    bezier.cp2 = key.cp2;
    return bezier;
}

}  // namespace

bool Scene2DDocument::load_from_project(const Project& project) {
    if (project.layers_2d.empty() && project.layer2d_tracks.empty()) {
        return false;
    }
    clear();

    for (const ProjectLayer2D& src : project.layers_2d) {
        const LayerId id = scene_.add_layer(src.name, src.parent);
        Layer2D* layer = scene_.find(id);
        if (layer == nullptr) {
            continue;
        }
        layer->image_path = src.image_path;
        apply_project_layer(*layer, src);
        if (layer->image_path.empty() && !layer->variants.empty()) {
            layer->image_path = layer->variants.front().image_path;
        }
        // A project stores no pixel sizes; decode the image the layer draws so
        // the quad, hit-testing and the 2D gizmo have the right dimensions.
        const TextureData data =
            load_texture_file_2d(layer->active_image_path());
        if (data.valid()) {
            layer->size = vec2(static_cast<float>(data.width),
                               static_cast<float>(data.height));
        }
        for (LayerVariant& variant : layer->variants) {
            const TextureData variant_data =
                load_texture_file_2d(variant.image_path);
            if (variant_data.valid()) {
                variant.size = vec2(static_cast<float>(variant_data.width),
                                    static_cast<float>(variant_data.height));
            }
        }
    }

    for (const ProjectLayer2DTrack& src : project.layer2d_tracks) {
        Layer2DTrack& track = this->track(src.name);
        for (const ProjectKey2D& key : src.position) {
            track.position.set_key(key.frame, key.value2, key_bezier(key));
        }
        for (const ProjectKey2D& key : src.scale) {
            track.scale.set_key(key.frame, key.value2, key_bezier(key));
        }
        for (const ProjectKey2D& key : src.rotation) {
            track.rotation.set_key(key.frame, key.value, key_bezier(key));
        }
        for (const ProjectKey2D& key : src.opacity) {
            track.opacity.set_key(key.frame, key.value, key_bezier(key));
        }
        for (const ProjectKey2D& key : src.variant) {
            track.variant.set_key(key.frame, key.value_int);
        }
    }

    rest_ = scene_.layers();
    reset_pose();
    return true;
}

bool Scene2DDocument::add_image_layer(const std::string& path,
                                      std::string& error) {
    const TextureData data = load_texture_file_2d(path);
    if (!data.valid()) {
        error = "could not decode " + path;
        return false;
    }
    // The layer is named after the file so the outliner and the dope sheet
    // read like the artist's own layer names.
    std::string name = path;
    const std::size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) {
        name = name.substr(slash + 1);
    }
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        name = name.substr(0, dot);
    }

    const LayerId id = scene_.add_layer(name);
    Layer2D* layer = scene_.find(id);
    if (layer == nullptr) {
        error = "could not create a layer";
        return false;
    }
    layer->image_path = path;
    layer->size = vec2(static_cast<float>(data.width),
                       static_cast<float>(data.height));
    layer->pivot = layer->size * 0.5f;
    scene_.select(id);
    rest_.push_back(*layer);
    return true;
}

LayerId Scene2DDocument::add_group(const std::string& name) {
    const LayerId id = scene_.add_layer(name);
    const Layer2D* layer = scene_.find(id);
    if (layer != nullptr) {
        rest_.push_back(*layer);
    }
    return id;
}

void Scene2DDocument::clear() {
    scene_.clear();
    tracks_.clear();
    rest_.clear();
}

void Scene2DDocument::apply_frame(float frame) {
    for (std::size_t i = 0; i < scene_.size() && i < rest_.size(); ++i) {
        Layer2D& layer = scene_.layers()[i];
        const Layer2DTrackState base = rest_state(static_cast<LayerId>(i));
        const Layer2DTrack* track = find_track(layer.name);
        const Layer2DTrackState state =
            (track != nullptr) ? track->sample(frame, base) : base;
        layer.position = state.position;
        layer.rotation = state.rotation;
        layer.scale = state.scale;
        layer.opacity = state.opacity;
        layer.active_variant = state.variant;
    }
}

void Scene2DDocument::reset_pose() {
    for (std::size_t i = 0; i < scene_.size() && i < rest_.size(); ++i) {
        Layer2D& layer = scene_.layers()[i];
        const Layer2DTrackState base = rest_state(static_cast<LayerId>(i));
        layer.position = base.position;
        layer.rotation = base.rotation;
        layer.scale = base.scale;
        layer.opacity = base.opacity;
        layer.active_variant = base.variant;
    }
}

bool Scene2DDocument::set_variant(LayerId id, int variant) {
    Layer2D* layer = scene_.find(id);
    if (layer == nullptr || layer->variants.empty()) {
        return false;
    }
    const int count = static_cast<int>(layer->variants.size());
    layer->active_variant = std::clamp(variant, 0, count - 1);
    return true;
}

void Scene2DDocument::step_variant(LayerId id, int delta) {
    Layer2D* layer = scene_.find(id);
    if (layer == nullptr || layer->variants.empty()) {
        return;
    }
    const int count = static_cast<int>(layer->variants.size());
    layer->active_variant =
        (layer->active_variant + delta % count + count) % count;
}

void Scene2DDocument::store_to_project(Project& project) const {
    for (const Layer2D& layer : scene_.layers()) {
        ProjectLayer2D out;
        out.name = layer.name;
        out.image_path = layer.image_path;
        out.parent = layer.parent;
        out.pivot = layer.pivot;
        out.position = layer.position;
        out.rotation = layer.rotation;
        out.scale = layer.scale;
        out.z_order = layer.z_order;
        out.opacity = layer.opacity;
        out.tint = layer.tint;
        out.visible = layer.visible;
        out.bound_bone = layer.bound_bone;
        out.bind_offset = layer.bind_offset;
        for (const LayerVariant& variant : layer.variants) {
            out.variants.push_back({variant.name, variant.image_path});
        }
        out.active_variant = layer.active_variant;
        project.layers_2d.push_back(std::move(out));
    }

    for (const Layer2DTrack& track : tracks_) {
        if (track.empty()) {
            continue;
        }
        ProjectLayer2DTrack out;
        out.name = track.name;
        const auto copy_vec2 = [](const Vec2Track& src,
                                  std::vector<ProjectKey2D>& dst) {
            for (const Vec2Key& key : src.keys) {
                ProjectKey2D stored;
                stored.frame = key.frame;
                stored.value2 = key.value;
                stored.cp1 = key.bezier.cp1;
                stored.cp2 = key.bezier.cp2;
                dst.push_back(stored);
            }
        };
        const auto copy_float = [](const FloatTrack& src,
                                   std::vector<ProjectKey2D>& dst) {
            for (const FloatKey& key : src.keys) {
                ProjectKey2D stored;
                stored.frame = key.frame;
                stored.value = key.value;
                stored.cp1 = key.bezier.cp1;
                stored.cp2 = key.bezier.cp2;
                dst.push_back(stored);
            }
        };
        copy_vec2(track.position, out.position);
        copy_vec2(track.scale, out.scale);
        copy_float(track.rotation, out.rotation);
        copy_float(track.opacity, out.opacity);
        for (const VariantKey& key : track.variant.keys) {
            ProjectKey2D stored;
            stored.frame = key.frame;
            stored.value_int = key.value;
            out.variant.push_back(stored);
        }
        project.layer2d_tracks.push_back(std::move(out));
    }
}

bool Scene2DDocument::apply_lipsync(const AudioEnvelope& envelope,
                                    LayerId layer, int closed_variant,
                                    const std::vector<int>& open_variants,
                                    float gain, float threshold,
                                    int frame_start, int frame_end) {
    const Layer2D* target = scene_.find(layer);
    if (target == nullptr || envelope.empty() || open_variants.empty()) {
        return false;
    }
    LipSyncSettings settings;
    settings.closed_variant = closed_variant;
    settings.open_variants = open_variants;
    settings.gain = gain;
    settings.threshold = threshold;
    settings.frame_start = frame_start;
    settings.frame_end = frame_end;
    VariantTrack generated = generate_variant_lipsync(envelope, settings);
    if (generated.empty()) {
        return false;
    }
    track(target->name).variant = std::move(generated);
    return true;
}

Layer2DTrack* Scene2DDocument::find_track(const std::string& name) {
    for (Layer2DTrack& track : tracks_) {
        if (track.name == name) {
            return &track;
        }
    }
    return nullptr;
}

const Layer2DTrack* Scene2DDocument::find_track(const std::string& name) const {
    for (const Layer2DTrack& track : tracks_) {
        if (track.name == name) {
            return &track;
        }
    }
    return nullptr;
}

Layer2DTrack& Scene2DDocument::track(const std::string& name) {
    for (Layer2DTrack& track : tracks_) {
        if (track.name == name) {
            return track;
        }
    }
    tracks_.push_back(Layer2DTrack{});
    tracks_.back().name = name;
    return tracks_.back();
}

Layer2DTrackState Scene2DDocument::rest_state(LayerId id) const {
    Layer2DTrackState state;
    if (id < 0 || id >= static_cast<int>(rest_.size())) {
        return state;
    }
    const Layer2D& layer = rest_[static_cast<std::size_t>(id)];
    state.position = layer.position;
    state.rotation = layer.rotation;
    state.scale = layer.scale;
    state.opacity = layer.opacity;
    state.variant = layer.active_variant;
    return state;
}

}  // namespace ms
