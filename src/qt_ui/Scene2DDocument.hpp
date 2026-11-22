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

#include <string>
#include <vector>

#include "core/Animation.hpp"
#include "core/AudioAnalysis.hpp"
#include "core/Layer2D.hpp"
#include "core/ProjectIO.hpp"

namespace ms {

// The Qt frontend's 2D document: a cutout scene plus its keyed channels.
//
// It owns the authored ("rest") transforms separately from the live layers so
// applying a frame always samples from the rest pose. Sampling from the live
// layers instead would let each frame's result feed the next one, and an
// animation would drift as soon as the user scrubbed.
class Scene2DDocument {
public:
    // Replaces the scene and the tracks from a project's 2D section. Returns
    // false when the project has no 2D content at all.
    bool load_from_project(const Project& project);

    // Appends an image as a new root layer, sized from the decoded image.
    bool add_image_layer(const std::string& path, std::string& error);

    // Appends an empty group layer (a transform parent with no drawable).
    LayerId add_group(const std::string& name);

    void clear();

    bool valid() const { return !scene_.empty(); }

    Scene2D& scene() { return scene_; }
    const Scene2D& scene() const { return scene_; }

    std::vector<Layer2DTrack>& tracks() { return tracks_; }
    const std::vector<Layer2DTrack>& tracks() const { return tracks_; }

    LayerId selected() const { return scene_.selected(); }
    void select(LayerId id) { scene_.select(id); }

    // Samples every track at `frame` onto the layers, starting from the rest
    // pose. Tracks are matched to layers by name.
    void apply_frame(float frame);

    // Drops all animation and returns the layers to their rest transforms.
    void reset_pose();

    // Re-captures the rest pose from the live layers. Used after a preset is
    // instantiated (its layers are authored values, not sampled ones).
    void reload_rest_pose() { rest_ = scene_.layers(); }

    bool set_variant(LayerId id, int variant);
    void step_variant(LayerId id, int delta);

    // Writes the scene and its non-empty tracks into a project for saving.
    void store_to_project(Project& project) const;

    // Generates a stepped variant track for `layer` from an audio envelope.
    bool apply_lipsync(const AudioEnvelope& envelope, LayerId layer,
                       int closed_variant,
                       const std::vector<int>& open_variants, float gain,
                       float threshold, int frame_start, int frame_end);

    Layer2DTrack* find_track(const std::string& name);
    const Layer2DTrack* find_track(const std::string& name) const;
    Layer2DTrack& track(const std::string& name);

    // The authored transform of a layer, before any animation is applied.
    Layer2DTrackState rest_state(LayerId id) const;

private:
    Scene2D scene_;
    std::vector<Layer2D> rest_;
    std::vector<Layer2DTrack> tracks_;
};

}  // namespace ms
