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
#include "core/Material.hpp"
#include "core/Mesh.hpp"
#include "core/Physics.hpp"
#include "core/Skeleton.hpp"
#include "core/Transform.hpp"

namespace ms {

// A loaded PMX model plus its motion, live pose, morph weights and rigid-body
// simulation — everything the editor manipulates, with no graphics-API
// dependency. The Qt viewport uploads skinned_mesh() into its own GL buffers,
// so this class is the Qt frontend's equivalent of ui/ModelInstance without
// the sokol Renderer.
class ModelDocument {
public:
    // Loads a PMX, decodes its textures (CPU-side, for the viewport to upload)
    // and builds the rigid-body solver. On failure `error` explains why and the
    // document is left empty.
    bool load_model(const std::string& path, std::string& error);

    // Loads a VMD and resets the pose to rest before the first evaluation, so a
    // freshly loaded motion does not inherit the previous one's deltas.
    bool load_motion(const std::string& path, std::string& error);

    void clear();

    bool valid() const { return valid_; }
    const Model& model() const { return model_; }
    Model& model() { return model_; }
    const std::vector<TextureData>& textures() const { return textures_; }
    const Bounds& bounds() const { return bounds_; }

    const Pose& pose() const { return pose_; }
    Pose& pose() { return pose_; }

    const AnimationClip& clip() const { return clip_; }
    AnimationClip& clip() { return clip_; }
    bool has_motion() const { return has_clip_; }
    // Starts an empty clip so the UI can author keys on a model with no VMD.
    void ensure_clip(const std::string& name = "authored");
    void set_motion_path(const std::string& path) { motion_path_ = path; }
    const std::string& motion_path() const { return motion_path_; }
    const std::string& source_path() const { return source_path_; }
    float fps() const { return clip_.fps > 0.0f ? clip_.fps : 30.0f; }

    bool ik_enabled() const { return ik_enabled_; }
    void set_ik_enabled(bool enabled);
    bool has_physics() const { return !physics_.empty(); }
    bool physics_enabled() const { return physics_.enabled(); }
    void set_physics_enabled(bool enabled);
    void reset_physics();

    // Recomputes the pose from the current deltas and morph weights.
    void evaluate();

    // Applies the clip at `frame` (bone tracks plus morph scalar tracks), then
    // evaluates. No-op without a clip.
    void apply_animation(float frame);

    // Evaluates the pose and advances the rigid-body simulation by `dt`
    // seconds (when it is enabled and the model has bodies).
    void step(float dt);

    // CPU skinning of the current pose, including active vertex morphs.
    MeshData skinned_mesh() const;

    // Live morph weights, index-aligned with model().morphs.
    MorphSet& morphs() { return model_.morphs; }
    const MorphSet& morphs() const { return model_.morphs; }

    int selected_bone() const { return selected_bone_; }
    void select_bone(int bone);

    // The authored delta of a bone (what the property panel edits).
    Transform bone_delta(int bone) const;
    void set_bone_delta(int bone, const Transform& delta);

    // Writes a model-space global matrix back into the bone's delta and
    // re-evaluates, so the children follow. This is how the viewport's axis
    // handles manipulate a bone.
    void set_bone_global(int bone, const mat4& new_global);

    // Model-space position / Euler rotation (degrees) of a bone's current pose.
    vec3 bone_global_position(int bone) const;
    vec3 bone_global_rotation(int bone) const;

private:
    Model model_;
    Pose pose_;
    std::vector<TextureData> textures_;
    Bounds bounds_;
    Physics physics_;
    AnimationClip clip_;
    bool has_clip_ = false;
    bool ik_enabled_ = true;
    bool valid_ = false;
    int selected_bone_ = -1;
    std::string source_path_;
    std::string motion_path_;

    std::vector<vec3> vertex_offsets_;
    std::vector<BoneMorphOffset> bone_offsets_;
};

}  // namespace ms
