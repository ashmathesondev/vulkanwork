# Flecs scene ECS: identity, hierarchy, generic saving (steps 2-4)

Continues `docs/superpowers/specs/2026-11-29-flecs-scene-nodes-design.md`
(step 1, done on `feat/add-flecs`). Work happens on `feat/flecs-scene-ecs`,
branched from `feat/add-flecs`.

## Intent

Scene nodes should be extensible through ECS components. After step 1 each
`SceneNode` owns a flecs entity carrying Light/Splat components, but name,
mesh link, hierarchy and transforms still live on the `SceneNode` struct and
everything addresses nodes by `uint32_t` index into `SceneGraph::nodes`.
These three steps finish the move: the entity becomes the node, the vector
goes away, and any registered component round-trips through `.scene` files
without hand-written save/load code.

## Goals

- Step 2, Identity: name and mesh link become components; selection, picking,
  gizmo and debug window hold `flecs::entity` handles instead of indices.
- Step 3, Hierarchy and transforms: local/world transforms become components,
  parenting uses flecs `ChildOf` with stable child order, `SceneNode` struct
  and `SceneGraph::nodes`/`roots` are deleted.
- Step 4, Generic saving: components are registered with flecs reflection;
  `.scene` v3 writes each node's registered components generically. v1 and v2
  files still load.
- No user-visible behavior change in steps 2 and 3. Outliner order, picking,
  gizmo editing, rename, delete, import, splat import, save/load all behave
  as today.

## Non-goals

- Flecs systems, pipelines, `world.progress()`.
- Reparenting UI (drag and drop in the outliner). Not present today.
- Saving the whole flecs world (rejected, see Approaches).
- Generic serialization of materials. Per-node material edits keep their
  current `material` key, outside `components`.
- Undo/redo.

## Anti-goals

- Outliner or saved node order changing between runs or after unrelated edits.
- Stale handles: selection or debug-window caches pointing at a deleted
  entity must read as "nothing selected", never crash.
- Files written by the new build that silently drop data the old build kept.
- Runtime-only fields (`SplatComponent::count`, runtime mesh index) in files.

## Constraints

- flecs 4.1.5 via vcpkg; `FLECS_META` and `FLECS_JSON` are enabled by default
  (`flecs.h`, no `FLECS_CUSTOM_BUILD`). `EcsOrderedChildren` exists in 4.1.5.
- flecs entity names are unique within a parent scope; imported glTF scenes
  repeat names. Node names therefore do not use flecs naming.
- Adding/removing a component invalidates component pointers for that entity
  (`docs/LEARNINGS.md` section 16). `set`/`remove` on any entity during a
  query iteration is deferred or unsafe; collect first, mutate after.
- Desktop and Android builds. C++20, clang-format, `.editorconfig`.
- Each step ships on its own: builds, tests green, app usable.

## Approaches (file format, step 4)

- A. (Picked) Keep today's file shape: top-level `version`,
  `modelPath`, `camera`, `lights` (ambient), `nodes` array. Each node gets a
  `components` object written by flecs reflection, keyed by component name.
  Readable, diffable, old files load.
- B. Serialize the whole world with flecs' world JSON. Least code, but files
  fill with flecs internals and entity ids that must be remapped on load.

Implementation approach (my call): one design, three steps in order, one plan
per step. Step 2 keeps `SceneNode`/vector as temporary scaffolding so it can
ship alone; step 3 removes it.

## Design

### Components (final state, `src/editor/sceneComponents.h`)

| Component | Fields | Saved |
|---|---|---|
| `SceneNodeTag` (tag) | marks scene node entities | implicit |
| `Name` | `std::string value` | yes |
| `LocalTransform` | `glm::mat4 value` | yes |
| `WorldTransform` | `glm::mat4 value` | no (derived) |
| `MeshRef` | `std::string modelPath`, `uint32_t meshIndexInModel`, `std::optional<uint32_t> meshIndex` (runtime renderer index) | `modelPath`, `meshIndexInModel` only |
| `LightComponent` | unchanged | yes |
| `SplatComponent` | unchanged | all but `count` |

`LightComponent`/`SplatComponent` move from `sceneGraph.h` into this header.

### Step 2: Identity

- `Name` and `MeshRef` components replace `SceneNode::name`, `modelPath`,
  `meshIndexInModel`, `meshIndex`. Every node gets `Name` at creation; `MeshRef`
  only on mesh nodes.
- `Selection::selectedNode` becomes `flecs::entity` (default-constructed =
  none). Code checks `selected && selected.is_alive()`.
- `DebugWindow::lastSelected_`, `renamingNode_`, `nameFieldNode_` become
  `flecs::entity`. ImGui ids use `entity.id()`. `reveal` becomes a set of
  entity ids.
- Replacing the world (scene load, new scene) frees the old world, and a new
  world can reuse entity ids, so `is_alive()` alone cannot detect stale
  handles. Every holder (`Selection`, the three `DebugWindow` caches) is reset
  whenever `App` replaces `sceneGraph`. (Builder call.)
- Temporary bridge while the vector exists:
  `std::optional<uint32_t> SceneGraph::index_of(flecs::entity) const`
  (linear scan, `shortcut:` comment, removed in step 3) and
  `flecs::entity SceneGraph::entity_at(uint32_t)`. `add_node`/`add_light_node`
  return `flecs::entity`.
- `App::delete_node`, `do_import_splat`, picking, gizmo, renderer sync and
  `selectedMesh` lookup go through entities.
- Save/load format unchanged (v2).

### Step 3: Hierarchy and transforms

- `SceneGraph` keeps its name and ownership of the world, plus a hidden
  `root` entity with `OrderedChildren`. Every top-level node is `ChildOf root`;
  every node entity also gets `OrderedChildren`, so children iterate in
  creation order. The outliner and save order follow that order.
- API (replaces index API):
  - `flecs::entity add_node(const std::string& name, const glm::mat4& local, flecs::entity parent = {})`
    (null parent = top level). Mesh link set by caller via `set<MeshRef>`.
  - `flecs::entity add_light_node(name, light, local, parent = {})`
  - `void remove_node(flecs::entity)`: `destruct()`; flecs' default `ChildOf`
    cleanup deletes descendants.
  - `void clear()`: destruct all children of `root`.
  - `void for_each_child(flecs::entity parent, F&&)`; null parent = top level.
  - `flecs::entity parent_of(flecs::entity)`: null for top level.
  - `void update_world_transforms()`: recursive walk from `root` in child order,
    `WorldTransform = parentWorld * LocalTransform` (same math as today).
  - `void collect_lights(LightEnvironment&) const`: walks the tree in child
    order (not a plain query, whose order follows flecs tables), so light
    order stays creation order. Order matters for `MAX_LIGHTS` truncation,
    shadow-caster tie-breaks and the "Scene Lights" list. (Builder call.)
- `SceneNode`, `nodes`, `roots`, `push_node`, `index_of`, `entity_at` deleted.
- `App::delete_node` collects `MeshRef::meshIndex` from the subtree before
  `remove_node`, deletes meshes back to front, then remaps remaining
  `MeshRef::meshIndex` values (collect entities first, then `set`).
- Gizmo uses `parent_of(e)`'s `WorldTransform` (identity for top level).
- Loader (v1/v2) creates entities depth-first: nodes are created in file
  order, parent resolved from the already-created entity for that index;
  a parent index that is out of range or not yet created makes the node top
  level with a warning (v2 always writes parents first, so this only affects
  hand-edited files).
- Save still writes v2 in step 3: nodes in depth-first pre-order, `parent`
  and `children` as indices into that order. `nodeMaterials` keyed by that
  same order index.

### Step 4: Generic saving

- `void register_scene_components(flecs::world&)` in `sceneComponents.cpp`,
  called by `SceneGraph`'s constructor (and move-reset world). Registers
  reflection for saved components and their member types: `glm::vec3` as a
  3-float array, `glm::mat4` as a 16-float array in glm memory order (same as
  today's `mat4_to_json`), `LightType`/`SplatRenderMode` as enums (names
  `Directional/Point/Spot`, `Gaussian/Points`), `std::string`, and
  `std::optional` members excluded. Runtime-only members are simply not
  registered.
- Saved components are marked with a `Saved` tag on the component entity.
  Save iterates each node's components and writes those with `Saved`, using
  flecs' value-to-JSON for each.
- v3 node shape:
  ```json
  { "parent": 0, "material": { ... }, "components": {
      "Name": { "value": "Lamp" },
      "LocalTransform": { "value": [16 floats] },
      "LightComponent": { "type": "Spot", "color": [1,0.5,0.25], ... } } }
  ```
  `parent` is an index into the `nodes` array and always smaller than the
  node's own index (pre-order). No `children` key; order in the array is
  child order. Top-level keys unchanged; `version` becomes 3.
- Load v3: create node, then for each key in `components` look up a component
  registered with `Saved` by name and deserialize with flecs JSON-to-value.
  Unknown component names: warning, skipped. Malformed value: warning, that
  component skipped, node kept.
- Field drift (decided): when a known component's fields differ from the
  file, load the fields that still match, keep defaults for missing ones,
  warn once per component about unknown ones. The JSON object is filtered
  against the component's reflected members before it reaches flecs, so a
  renamed field never strips the whole component.
- Validation (decided): a component may register an optional
  `bool(*)(T&, std::string& why)` check, run after deserializing. Failing it
  drops that component with a warning, node kept. Required checks, matching
  today's loader: `LightComponent` type is a known enum value;
  `SplatComponent::path` non-empty and not a UNC/network path (`\` or `//`
  prefix). Material clamping and UNC texture refusal stay in the existing
  material code.
- v1/v2: existing hand-written load path stays (converted to entities).
  Saving always writes v3.
- A new component becomes saveable by registering its reflection and adding
  `Saved` in `register_scene_components`; a validation check is optional.

### Tests (all steps, `tests/sceneGraphTests.cpp`)

Extend the existing CTest target: entity handles survive deletion of other
nodes; stale selection after delete; child order stable across component
add/remove; world transform propagation through three levels; subtree delete
removes descendants and remaps mesh indices; v2 file loads into identical
structure; v3 round-trip of every saved component; v3 with unknown component
and malformed value; renamed/extra/missing fields keep matching fields;
validation rejects empty and UNC splat paths; runtime fields not written.

## Left to the builder

- Exact flecs 4.1.5 calls for `OrderedChildren`, `children()` iteration,
  reflection registration (`member`, `array`, enum constants, opaque
  `std::string` if not built in) and per-component JSON (`to_json`/`from_json`
  on a typed pointer). Verify against headers at
  `android/app/.cxx/Debug/*/arm64-v8a/vcpkg_installed/arm64-android/include/flecs`
  (readable; `build/` is not).
- Whether `update_world_transforms` uses the recursive walk or a cascade
  query, as long as order and results match.
- How `DebugWindow` builds its reveal set.
