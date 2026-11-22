#!/usr/bin/env python3
# MSentara — cross-platform 2D/3D animation studio
# Copyright (C) 2026 The MSentara Authors
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""Writes a small synthetic PMX + VMD + WAV + project for headless smoke tests.

Real MMD assets are large and cannot live in the repository, so this generator
builds a self-contained rigged model (box torso/head/arms, a checker texture,
four facial morphs) plus a short motion and a camera track. It is a verification
tool only: the output is written to a directory the caller names, never to the
tree.

Usage: scripts/make_synthetic_mmd.py OUT_DIR
"""

import math
import os
import struct
import sys
import wave
import zlib


# ---------------------------------------------------------------------------
# Small writers
# ---------------------------------------------------------------------------

def pmx_text(text):
    data = text.encode("utf-8")
    return struct.pack("<i", len(data)) + data


def write_png(path, width, height, pixel_fn):
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type: none
        for x in range(width):
            raw.extend(pixel_fn(x, y))
    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload +
                struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    data = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) +
            chunk(b"IEND", b""))
    with open(path, "wb") as handle:
        handle.write(data)


def write_wav(path, seconds=2.0, rate=22050):
    frames = bytearray()
    total = int(seconds * rate)
    for i in range(total):
        t = float(i) / float(rate)
        envelope = 0.35 + 0.65 * math.sin(math.pi * t / seconds)
        value = 0.35 * envelope * math.sin(2.0 * math.pi * (220.0 + 180.0 * t) * t)
        frames.extend(struct.pack("<h", int(max(-1.0, min(1.0, value)) * 32000)))
    with wave.open(path, "wb") as handle:
        handle.setnchannels(1)
        handle.setsampwidth(2)
        handle.setframerate(rate)
        handle.writeframes(bytes(frames))


# ---------------------------------------------------------------------------
# Geometry
# ---------------------------------------------------------------------------

class MeshBuilder:
    def __init__(self):
        self.positions = []
        self.normals = []
        self.uvs = []
        self.bones = []
        self.indices = []
        self.groups = []  # (name, first_index, index_count, tint)

    def add_box(self, center, half, bone, tint, name):
        cx, cy, cz = center
        hx, hy, hz = half
        first = len(self.indices)
        faces = [
            ((0, 1, 0), [(cx - hx, cy + hy, cz - hz), (cx + hx, cy + hy, cz - hz),
                         (cx + hx, cy + hy, cz + hz), (cx - hx, cy + hy, cz + hz)]),
            ((0, -1, 0), [(cx - hx, cy - hy, cz + hz), (cx + hx, cy - hy, cz + hz),
                          (cx + hx, cy - hy, cz - hz), (cx - hx, cy - hy, cz - hz)]),
            ((0, 0, 1), [(cx - hx, cy - hy, cz + hz), (cx + hx, cy - hy, cz + hz),
                         (cx + hx, cy + hy, cz + hz), (cx - hx, cy + hy, cz + hz)]),
            ((0, 0, -1), [(cx + hx, cy - hy, cz - hz), (cx - hx, cy - hy, cz - hz),
                          (cx - hx, cy + hy, cz - hz), (cx + hx, cy + hy, cz - hz)]),
            ((1, 0, 0), [(cx + hx, cy - hy, cz + hz), (cx + hx, cy - hy, cz - hz),
                         (cx + hx, cy + hy, cz - hz), (cx + hx, cy + hy, cz + hz)]),
            ((-1, 0, 0), [(cx - hx, cy - hy, cz - hz), (cx - hx, cy - hy, cz + hz),
                          (cx - hx, cy + hy, cz + hz), (cx - hx, cy + hy, cz - hz)]),
        ]
        uvs = [(0.02, 0.02), (0.98, 0.02), (0.98, 0.98), (0.02, 0.98)]
        for normal, corners in faces:
            base = len(self.positions)
            for corner, uv in zip(corners, uvs):
                self.positions.append(corner)
                self.normals.append(normal)
                self.uvs.append(uv)
                self.bones.append(bone)
            self.indices.extend([base + 0, base + 1, base + 2,
                                 base + 0, base + 2, base + 3])
        self.groups.append((name, first, len(self.indices) - first, tint))
        return (first, len(self.indices) - first)


def signed_volume(mesh, indices):
    """Signed volume of the mesh as the loader produces it (Z mirrored, last two
    indices swapped). Positive means the triangles face outwards."""
    total = 0.0
    for i in range(0, len(indices), 3):
        a = mesh.positions[indices[i]]
        b = mesh.positions[indices[i + 2]]
        c = mesh.positions[indices[i + 1]]
        ax, ay, az = a[0], a[1], -a[2]
        bx, by, bz = b[0], b[1], -b[2]
        cx, cy, cz = c[0], c[1], -c[2]
        cross = (by * cz - bz * cy, bz * cx - bx * cz, bx * cy - by * cx)
        total += ax * cross[0] + ay * cross[1] + az * cross[2]
    return total / 6.0


def build_model():
    mesh = MeshBuilder()
    # Bones: 0 root, 1 spine, 2 head, 3 arm left, 4 arm right.
    mesh.add_box((0.0, 9.75, 0.0), (1.9, 3.75, 0.9), 1, (0.82, 0.86, 0.94), "Torso")
    mesh.add_box((0.0, 15.4, 0.0), (1.7, 1.9, 1.6), 2, (0.96, 0.85, 0.78), "Head")
    mesh.add_box((3.3, 11.4, 0.0), (1.5, 0.55, 0.55), 3, (0.55, 0.75, 0.95), "Arm.L")
    mesh.add_box((-3.3, 11.4, 0.0), (1.5, 0.55, 0.55), 4, (0.55, 0.75, 0.95), "Arm.R")
    mesh.add_box((0.0, 6.4, 0.0), (1.6, 0.5, 0.9), 0, (0.42, 0.45, 0.55), "Hips")
    return mesh


# ---------------------------------------------------------------------------
# PMX
# ---------------------------------------------------------------------------

def write_pmx(path, mesh):
    out = bytearray()
    out.extend(b"PMX ")
    out.extend(struct.pack("<f", 2.0))
    out.append(8)
    out.extend(bytes([1, 0, 4, 4, 4, 4, 4, 4]))  # UTF-8, 4-byte indices
    out.extend(pmx_text("Synthetic Rig"))
    out.extend(pmx_text("Synthetic Rig"))
    out.extend(pmx_text("MSentara smoke-test model"))
    out.extend(pmx_text("MSentara smoke-test model"))

    out.extend(struct.pack("<i", len(mesh.positions)))
    for position, normal, uv, bone in zip(mesh.positions, mesh.normals,
                                          mesh.uvs, mesh.bones):
        out.extend(struct.pack("<3f", *position))
        out.extend(struct.pack("<3f", *normal))
        out.extend(struct.pack("<2f", *uv))
        out.append(0)  # BDEF1
        out.extend(struct.pack("<i", bone))
        out.extend(struct.pack("<f", 1.0))

    # PMX stores clockwise front faces in MMD's left-handed space. The loader
    # mirrors Z and swaps the last two indices, so a stored (a, b, c) becomes
    # (a, -c, -b) in GL. Verify the orientation that survives both transforms
    # has a positive signed volume (outward normals) and flip the stored
    # triangles if not, rather than relying on hand-reasoned winding.
    indices = list(mesh.indices)
    if signed_volume(mesh, indices) < 0.0:
        indices = [indices[i + (2 if k == 1 else 1 if k == 2 else 0)]
                   for i in range(0, len(indices), 3)
                   for k in range(3)]
    out.extend(struct.pack("<i", len(indices)))
    for index in indices:
        out.extend(struct.pack("<I", index))

    out.extend(struct.pack("<i", 1))
    out.extend(pmx_text("checker.png"))

    out.extend(struct.pack("<i", len(mesh.groups)))
    for name, first, count, tint in mesh.groups:
        out.extend(pmx_text(name))
        out.extend(pmx_text(name))
        out.extend(struct.pack("<4f", tint[0], tint[1], tint[2], 1.0))
        out.extend(struct.pack("<3f", 0.15, 0.15, 0.18))
        out.extend(struct.pack("<f", 8.0))
        out.extend(struct.pack("<3f", 0.55, 0.55, 0.58))
        out.append(0x01 | 0x10)  # no-cull + has-edge
        out.extend(struct.pack("<4f", 0.05, 0.05, 0.07, 1.0))
        out.extend(struct.pack("<f", 1.0))
        out.extend(struct.pack("<i", 0))     # texture 0
        out.extend(struct.pack("<i", -1))    # no sphere
        out.append(0)                        # sphere mode
        out.append(1)                        # toon: shared byte
        out.append(0)                        # toon byte
        out.extend(pmx_text(""))
        out.extend(struct.pack("<i", count))

    bones = [
        ("root", "root", (0.0, 0.0, 0.0), -1),
        ("spine", "spine", (0.0, 6.0, 0.0), 0),
        ("head", "head", (0.0, 13.5, 0.0), 1),
        ("armL", "armL", (1.8, 11.4, 0.0), 1),
        ("armR", "armR", (-1.8, 11.4, 0.0), 1),
    ]
    out.extend(struct.pack("<i", len(bones)))
    for name, universal, position, parent in bones:
        out.extend(pmx_text(name))
        out.extend(pmx_text(universal))
        out.extend(struct.pack("<3f", *position))
        out.extend(struct.pack("<i", parent))
        out.extend(struct.pack("<i", 0))
        out.extend(struct.pack("<H", 0x0007))  # tail-is-index + rotate + translate
        out.extend(struct.pack("<i", 0))

    # Facial morphs: one per MMD slot, each moving a few head vertices.
    head_first, head_count = mesh.groups[1][1], mesh.groups[1][2]
    head_vertices = sorted(set(mesh.indices[head_first:head_first + head_count]))
    morphs = [
        ("まばたき", "blink", [(0.0, -0.12, 0.0)]),
        ("あ", "a", [(0.0, -0.20, 0.25)]),
        ("笑い", "smile", [(0.35, 0.05, 0.20)]),
        ("眉上", "brow up", [(0.0, 0.22, 0.0)]),
    ]
    out.extend(struct.pack("<i", len(morphs)))
    for local, universal, offsets in morphs:
        out.extend(pmx_text(local))
        out.extend(pmx_text(universal))
        out.append(1)  # eyebrow/other panel byte
        out.append(1)  # vertex morph
        picked = head_vertices[:6]
        out.extend(struct.pack("<i", len(picked) * len(offsets)))
        for index in picked:
            for offset in offsets:
                out.extend(struct.pack("<I", index))
                out.extend(struct.pack("<3f", *offset))

    out.extend(struct.pack("<i", 0))  # display frames
    out.extend(struct.pack("<i", 0))  # rigid bodies
    out.extend(struct.pack("<i", 0))  # joints

    with open(path, "wb") as handle:
        handle.write(bytes(out))


# ---------------------------------------------------------------------------
# VMD
# ---------------------------------------------------------------------------

def axis_quat(axis, degrees):
    """Rotation quaternion about `axis`, as the (x, y, z, w) VMD stores."""
    half = math.radians(degrees) * 0.5
    sine = math.sin(half)
    return (axis[0] * sine, axis[1] * sine, axis[2] * sine, math.cos(half))


def vmd_keyframe(name, frame, position, rotation):
    data = bytearray()
    encoded = name.encode("shift_jis")
    data.extend(encoded[:15].ljust(15, b"\x00"))
    data.extend(struct.pack("<I", frame))
    data.extend(struct.pack("<3f", *position))
    # VMD stores the rotation as (x, y, z, w).
    data.extend(struct.pack("<4f", *rotation))
    # Interpolation: 64 bytes, one per (control, channel); a mid value is a
    # gentle ease, matching how MMD writes a hand-tuned curve.
    data.extend(bytes([20] * 64))
    return bytes(data)


def write_vmd(path):
    out = bytearray()
    out.extend(b"Vocaloid Motion Data 0002".ljust(30, b"\x00"))
    out.extend(b"Synthetic Rig".ljust(20, b"\x00"))

    keys = []
    # Sway the spine, nod the head, swing both arms over two seconds.
    for frame, angle in ((0, 0.0), (15, 8.0), (30, 0.0), (45, -8.0), (60, 0.0)):
        keys.append(("spine", frame, (0.0, 0.0, 0.0),
                     axis_quat((0.0, 1.0, 0.0), angle)))
    for frame, angle in ((0, 0.0), (20, 12.0), (40, 0.0), (60, -6.0)):
        keys.append(("head", frame, (0.0, 0.0, 0.0),
                     axis_quat((1.0, 0.0, 0.0), angle)))
    for frame, angle in ((0, 0.0), (30, -35.0), (60, 0.0)):
        keys.append(("armL", frame, (0.0, 0.0, 0.0),
                     axis_quat((0.0, 0.0, 1.0), angle)))
        keys.append(("armR", frame, (0.0, 0.0, 0.0),
                     axis_quat((0.0, 0.0, -1.0), angle)))

    out.extend(struct.pack("<I", len(keys)))
    for name, frame, position, rotation in keys:
        out.extend(vmd_keyframe(name, frame, position, rotation))

    # One morph track: blink the eyes on and off.
    out.extend(struct.pack("<I", 2))
    for frame, weight in ((0, 0.0), (20, 1.0)):
        encoded = "まばたき".encode("shift_jis")[:15].ljust(15, b"\x00")
        out.extend(encoded)
        out.extend(struct.pack("<I", frame))
        out.extend(struct.pack("<f", weight))

    # Camera track: a slow arc in front of the model.
    out.extend(struct.pack("<I", 3))
    for frame, yaw in ((0, 0.0), (30, 12.0), (60, 0.0)):
        out.extend(struct.pack("<I", frame))
        out.extend(struct.pack("<f", 34.0))
        out.extend(struct.pack("<3f", 0.0, 10.0, 0.0))
        out.extend(struct.pack("<3f", math.radians(10.0), math.radians(yaw), 0.0))
        out.extend(bytes([20] * 24))
        out.extend(struct.pack("<I", 30))
        out.append(0)

    with open(path, "wb") as handle:
        handle.write(bytes(out))


# ---------------------------------------------------------------------------
# Project
# ---------------------------------------------------------------------------

def write_project(path, model, motion, audio):
    text = """{
  "format": "msentara-project",
  "version": 1,
  "model": "%s",
  "motion": "%s",
  "audio": "%s",
  "timeline": {
    "frame_start": 1,
    "frame_end": 60,
    "fps": 30.0,
    "current_frame": 18.0,
    "loop": true
  },
  "camera": {
    "target": [0.0, 9.0, 0.0],
    "distance": 30.0,
    "yaw": -28.0,
    "pitch": 12.0,
    "roll": 0.0,
    "fov_y": 42.0,
    "orthographic": false
  },
  "ik_enabled": true,
  "physics_enabled": true,
  "use_vmd_camera": false,
  "editor_mode": "3d",
  "layers_2d": [],
  "layer2d_tracks": [],
  "morphs": [
    { "name": "笑い", "weight": 0.65 }
  ],
  "bones": [
    { "name": "head", "position": [0.0, 0.0, 0.0],
      "rotation": [0.0, 14.0, 0.0], "scale": [1.0, 1.0, 1.0] }
  ]
}
""" % (model, motion, audio)
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text)


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    out_dir = sys.argv[1]
    os.makedirs(out_dir, exist_ok=True)

    def checker(x, y):
        cell = ((x // 32) + (y // 32)) % 2
        base = 232 if cell else 96
        stripe = 40 if 24 <= y % 64 <= 40 else 0
        return (max(0, base - stripe), max(0, base - 10), min(255, base + 18), 255)

    write_png(os.path.join(out_dir, "checker.png"), 256, 256, checker)
    write_wav(os.path.join(out_dir, "sine.wav"))
    mesh = build_model()
    model = os.path.join(out_dir, "synthetic_rig.pmx")
    motion = os.path.join(out_dir, "synthetic_motion.vmd")
    audio = os.path.join(out_dir, "sine.wav")
    write_pmx(model, mesh)
    write_vmd(motion)
    write_project(os.path.join(out_dir, "synthetic.msentara"),
                  os.path.basename(model), os.path.basename(motion),
                  os.path.basename(audio))
    print("wrote synthetic PMX/VMD/WAV/project to %s" % out_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
