# Flecs-backed scene nodes (step 1)

## Intent

Make scene graph nodes extensible through ECS components. This is the first
step of a migration whose end state has flecs as the scene's source of truth
(hierarchy via `ChildOf`, transform and mesh as components). This step only
lays the foundation so later steps can move pieces over without rework.

## Roadmap

Each step ships independently with no behavior change until step 4.

1. Foundation (this doc): flecs dependency, entity per node, Light and
   Splat as entity components.
2. Identity: mesh link (`modelPath`, `meshIndexInModel`, runtime
   `meshIndex`) and name become components. Selection, gizmo and debug
   window hold entity handles instead of node indices, removing the
   index-shift problem after `remove_node`.
3. Hierarchy and transforms: local/world transform components, parenting
   via flecs `ChildOf`, world transforms updated by a cascade query.
   `collect_lights` becomes a query, `remove_node` becomes
   `entity.destruct()`, `SceneGraph::nodes` is deleted and `SceneGraph`
   shrinks to helpers over the world (or goes away). Riskiest step.
4. Generic serialization: register components with `flecs::meta` so
   `.scene` save/load covers any registered component. Still reads the old
   format.

## Goals

- Add flecs (vcpkg port `flecs` 4.1.5) on desktop and Android.
- Every `SceneNode` owns a `flecs::entity`; the entity is the node's identity
  for new code.
- Move `LightComponent` and `SplatComponent` off `SceneNode` optionals onto
  the entity as flecs components, proving the pattern on data that is
  already component-shaped.
- No behavior change: rendering, selection, gizmo, debug window and `.scene`
  load/save work as before.

## Non-goals

- Moving hierarchy, transforms or mesh links into flecs (later steps).
- Generic serialization of arbitrary components (flecs meta/JSON). Deferred.
- Flecs systems, pipelines or per-frame `world.progress()`.

## Anti-goals

- Entities and nodes drifting out of sync (orphan entities after
  `remove_node`/`clear`, or nodes without entities).
- Any change to the `.scene` file format.

## Constraints

- Link: `find_package(flecs CONFIG REQUIRED)`, target
  `$<IF:$<TARGET_EXISTS:flecs::flecs>,flecs::flecs,flecs::flecs_static>`
  (from the port's `usage` file).
- Node indices are still unstable across `remove_node` (it compacts the
  vector), which is why the entity, not the index, is the long-term handle.
- C++20, clang-format, `.editorconfig`.

## Approaches

- A. Bridge: entity per node, `SceneGraph` stays the authority. Low churn,
  but risks index-based code being written against the entity layer.
- B. Full migration to flecs in one change. Clean end state, touches every
  caller at once.
- C. (Picked) A, structured so B is the next step: entity is the node's
  identity, `SceneGraph` keeps hierarchy temporarily.

## Design

- `SceneGraph` owns the `flecs::world` (member). Entity lifetime is tied to
  node lifetime: `add_node` creates the entity, `remove_node` destructs the
  entities of every removed node, `clear` destructs all of them.
- `SceneNode` gains `flecs::entity entity`. `light` and `splat` optionals are
  removed; callers use the entity (`has`/get/set/remove) instead.
- `add_light_node` sets `LightComponent` on the new entity.
- `collect_lights` iterates nodes and reads `LightComponent` from each
  entity (a flecs query over `LightComponent` is not possible yet because
  the world transform still lives on `SceneNode`).
- `sceneFile.cpp`, `debugWindow.cpp`, `selection.cpp`, `app.cpp` updated to
  read/write the components through the entity. `.scene` JSON unchanged.
- `vcpkg.json`, `CMakeLists.txt` updated; docs (`architecture.md`,
  `LEARNINGS.md`, `CLAUDE.md` dependency list) mention flecs.

## Left to the builder

- Exact flecs 4.1.5 accessor names (`get` vs `try_get`, `ensure`, etc.):
  verify against the installed headers, do not guess.
- Whether `SceneGraph` needs explicit move/copy handling once it holds a
  `flecs::world` (check how `SceneGraph` is constructed and passed today).
