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

#include "qt_ui/ModelDocument.hpp"

#include <cstddef>
#include <utility>

#include "formats/PmxLoader.hpp"
#include "formats/VmdLoader.hpp"
#include "platform/ImageIO.hpp"

namespace ms {

namespace {

// Everything up to and including the last separator; PMX texture references
// are relative to the model file's own directory.
std::string directory_of(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return {};
    }
    return path.substr(0, slash);
}

}  // namespace

bool ModelDocument::load_model(const std::string& path, std::string& error) {
    clear();

    PmxResult result = load_pmx(path);
    if (!result.ok) {
        error = result.error;
        return false;
    }
    model_ = std::move(result.model);
    source_path_ = path;
    bounds_ = compute_bounds(model_.mesh);

    const std::string model_dir = directory_of(path);
    textures_.reserve(model_.texture_paths.size());
    for (const std::string& reference : model_.texture_paths) {
        textures_.push_back(
            load_texture_file(resolve_texture_path(model_dir, reference)));
    }

    pose_.resize(model_.skeleton.size());
    physics_.build(model_.rigid_bodies, model_.skeleton);
    physics_.reset();

    evaluate();
    selected_bone_ = model_.skeleton.empty() ? -1 : 0;
    valid_ = true;
    return true;
}

bool ModelDocument::load_motion(const std::string& path, std::string& error) {
    if (!valid_) {
        error = "load a model before a motion";
        return false;
    }
    VmdResult result = load_vmd(path);
    if (!result.ok) {
        error = result.error;
        return false;
    }
    clip_ = std::move(result.clip);
    has_clip_ = !clip_.empty();
    motion_path_ = path;
    pose_.reset();
    evaluate();
    return true;
}

void ModelDocument::clear() {
    model_ = Model{};
    pose_ = Pose{};
    textures_.clear();
    bounds_ = Bounds{};
    physics_.clear();
    clip_ = AnimationClip{};
    has_clip_ = false;
    ik_enabled_ = true;
    valid_ = false;
    selected_bone_ = -1;
    source_path_.clear();
    motion_path_.clear();
    vertex_offsets_.clear();
    bone_offsets_.clear();
}

void ModelDocument::ensure_clip(const std::string& name) {
    if (clip_.name.empty()) {
        clip_.name = name;
    }
    has_clip_ = true;
}

void ModelDocument::set_ik_enabled(bool enabled) {
    ik_enabled_ = enabled;
    evaluate();
}

void ModelDocument::set_physics_enabled(bool enabled) {
    physics_.set_enabled(enabled);
}

void ModelDocument::reset_physics() {
    if (physics_.empty()) {
        return;
    }
    physics_.reset();
    evaluate();
}

void ModelDocument::evaluate() {
    if (!valid_) {
        return;
    }
    model_.morphs.accumulate_offsets(model_.mesh.vertices.size(),
                                     model_.skeleton.size(), vertex_offsets_,
                                     bone_offsets_);
    evaluate_pose_full(model_.skeleton, pose_, bone_offsets_, ik_enabled_);
}

void ModelDocument::apply_animation(float frame) {
    if (!valid_ || !has_clip_) {
        return;
    }
    apply_clip(model_.skeleton, clip_, frame, pose_);
    for (const ScalarTrack& track : clip_.scalar_tracks) {
        const int index = model_.morphs.find(track.name);
        if (index >= 0) {
            model_.morphs.set_weight(index, track.sample(frame));
        }
    }
    evaluate();
}

void ModelDocument::step(float dt) {
    if (!valid_) {
        return;
    }
    evaluate();
    if (!physics_.empty()) {
        physics_.step(model_.skeleton, pose_, dt);
    }
}

MeshData ModelDocument::skinned_mesh() const {
    if (!valid_) {
        return MeshData{};
    }
    return skin_mesh(model_.mesh, pose_, vertex_offsets_);
}

void ModelDocument::select_bone(int bone) {
    if (bone >= 0 && bone < static_cast<int>(model_.skeleton.size())) {
        selected_bone_ = bone;
    }
}

Transform ModelDocument::bone_delta(int bone) const {
    if (bone < 0 || bone >= static_cast<int>(pose_.delta.size())) {
        return Transform{};
    }
    return pose_.delta[static_cast<std::size_t>(bone)];
}

void ModelDocument::set_bone_delta(int bone, const Transform& delta) {
    if (!valid_ || bone < 0 ||
        bone >= static_cast<int>(pose_.delta.size())) {
        return;
    }
    pose_.delta[static_cast<std::size_t>(bone)] = delta;
    evaluate();
}

void ModelDocument::set_bone_global(int bone, const mat4& new_global) {
    if (!valid_ || bone < 0 ||
        bone >= static_cast<int>(model_.skeleton.size())) {
        return;
    }
    const Bone& b = model_.skeleton.bone(bone);
    const mat4 parent_global =
        (b.parent >= 0) ? pose_.global[static_cast<std::size_t>(b.parent)]
                        : mat4(1.0f);

    // pose.global = parent_global * rest_local * delta, so invert the two known
    // factors to recover the delta the rig stores.
    const mat4 local = glm::inverse(parent_global) * new_global;
    const mat4 delta = glm::inverse(b.rest_local) * local;
    pose_.delta[static_cast<std::size_t>(bone)] = Transform::from_matrix(delta);
    evaluate();
}

vec3 ModelDocument::bone_global_position(int bone) const {
    if (bone < 0 || bone >= static_cast<int>(pose_.global.size())) {
        return vec3(0.0f);
    }
    return vec3(pose_.global[static_cast<std::size_t>(bone)][3]);
}

vec3 ModelDocument::bone_global_rotation(int bone) const {
    if (bone < 0 || bone >= static_cast<int>(pose_.global.size())) {
        return vec3(0.0f);
    }
    const mat3 basis(pose_.global[static_cast<std::size_t>(bone)]);
    return quat_to_euler_degrees(quat_cast(basis));
}

}  // namespace ms
