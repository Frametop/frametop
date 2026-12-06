# ultraleap: Ultraleap's GenericHand

`HANDS_VIEW_MODEL=ultraleap`, the default. `left.glb` is Ultraleap's GenericHand, the hand UmeFrame draws by default, rewritten as GLB. It has only a left hand; ft-handview mirrors it for the right.

- Source: https://github.com/ultraleap/UnityPlugin, `Packages/Tracking/Hands/Runtime/Models/GenericHand/GenericHand.fbx` (stored in Git LFS), at tag `com.ultraleap.tracking/7.3.0`, commit `833d82e7333a5f37ebc0844d02431acf74f35d24`. sha256: `47abe80be2bc2ff6ad8012749dec03620ced45d479592bc901bba0b679125853` GenericHand.fbx (277312 bytes).
- Licence: Apache License 2.0: `Packages/Tracking/LICENSE.md` at that commit, copied here as [LICENSE](LICENSE) ("Copyright 2025 Ultraleap Limited."). The package has no NOTICE file.
- Converted (2026-12-06), changed from the original as follows:
  1. Blender 5.2.2 read the FBX (`import_scene.fbx` with `automatic_bone_orientation=False`, `ignore_leaf_bones=False`) and wrote it as GLB (`export_scene.gltf`, skins only, no animations or morphs). sha256: `d1a788da854bdaf358808b7cbf5e04997237f2eb36046b7b9c96df59291e417c` GenericHand.glb.
  2. `screens/tools/hand-glb-clean.py GenericHand.glb left.glb --identity baseMeshHands_GRP --identity baseMeshHand_Left_GRP --rest-from-bind --cut-behind Wrist middle_a 0.02`: one plain material, the textures left out, the two group nodes' transforms folded away, the rest pose taken from the bind pose, and the forearm cut off (the triangles more than 2 cm behind the wrist, along the wrist to the middle knuckle). sha256: `e2841da2914f7a62d27dbf80ca46c6c24887916b42438e0be6e71a9b20ee1a1a` left.glb.

One skinned mesh of 2142 vertices and 3780 triangles. Its joints are `Elbow`, `Wrist`, then `thumb_meta`, `thumb_a`, `thumb_b`, `thumb_end` and `{index,middle,ring,pinky}_{meta,a,b,c,end}`; `screens/tools/hand-asset.py` maps them onto WebXR's 25, and the elbow's weights go to the wrist.
