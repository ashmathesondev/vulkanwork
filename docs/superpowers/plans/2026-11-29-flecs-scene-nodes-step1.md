# Flecs Scene Nodes Step 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Every scene node owns a flecs entity, and Light/Splat data lives on that entity as flecs components, with no behavior or `.scene` format change.

**Architecture:** `SceneGraph` owns a `flecs::world` and ties entity lifetime to node lifetime. `SceneNode::light`/`splat` optionals are removed; all callers go through `node.entity`. Hierarchy, transforms and mesh link stay on `SceneNode`.

**Tech Stack:** C++20, CMake + vcpkg, flecs 4.1.5, glm, nlohmann-json, CTest.

**Spec:** `docs/superpowers/specs/2026-11-29-flecs-scene-nodes-design.md` (step 1 only)

## Global Constraints

- vcpkg dependency name: `flecs`. CMake: `find_package(flecs CONFIG REQUIRED)`, link `$<IF:$<TARGET_EXISTS:flecs::flecs>,flecs::flecs,flecs::flecs_static>`. Desktop and Android.
- `.scene` JSON format unchanged (keys `light`, `splat`, `path`, `mode`, `pointSize` as today).
- No flecs systems, pipelines or `world.progress()`.
- flecs accessor names must be checked against the installed 4.1.5 headers (`vcpkg_installed/<triplet>/include/flecs/addons/cpp/`), not guessed. In 4.1 `get<T>()` may return a reference and `try_get<T>()`/`try_get_mut<T>()` a pointer; confirm before use.
- clang-format (LLVM-based, tabs, Allman), `.editorconfig`. Run `.\format-staged.ps1` before each commit.
- Build: `cmake --preset clang-cl-debug` then `cmake --build build/preset-clang-cl-debug`. Tests: `ctest --test-dir build/preset-clang-cl-debug --output-on-failure`.

## Review Focus

1. `remove_node` on a node with descendants: every removed node's entity is dead; surviving nodes keep their own entity and components after index compaction (no component landing on the wrong node). Test: `remove_subtree_keeps_survivor_components` (Task 2).
2. Loading a scene while one is open (`sceneGraph = std::move(data.sceneGraph)`, `app.cpp:709`): old world released, new nodes' entities alive in the new world, moved-from graph destructs cleanly. Test: `move_assign_keeps_entities_alive` (Task 1).
3. Save/load round-trip of light and splat nodes yields identical component values and node order. Test: `scene_file_roundtrip_light_splat` (Task 2).
4. Component pointers held across an archetype change (adding/removing a component on the same entity invalidates flecs component pointers). Debug window inspector and `upload_splat_cloud` must not keep a pointer across `set`/`remove` on that entity. Covered by review, not a test.
5. `clear()` then rebuild: no orphan entities. Test: `clear_destroys_entities` (Task 1).

---

### Task 1: flecs dependency, test target, entity per node

**Files:**
- Modify: `vcpkg.json` (add `"flecs"`)
- Modify: `CMakeLists.txt` (find_package + link for `vulkanwork`; desktop-only `scene_tests` target, `enable_testing()`, `add_test`)
- Create: `tests/sceneGraphTests.cpp`
- Modify: `src/editor/sceneGraph.h`, `src/editor/sceneGraph.cpp`
- Modify: `src/editor/sceneFile.h`, `src/editor/sceneFile.cpp:182,370-371,437`
- Modify: `src/app.cpp:611-613` (save path)
- Modify: `CLAUDE.md` dependency list, `docs/architecture.md` scene system paragraph

**Interfaces:**
- Produces:
  - `SceneGraph` gains public `flecs::world world;`. Copy constructor/assignment deleted; move constructor/assignment defaulted (verify `flecs::world` move semantics in `addons/cpp/world.hpp`: move must transfer ownership and null the source).
  - `SceneNode` gains `flecs::entity entity;`.
  - `SceneGraph::add_node` creates `world.entity()` and stores it on the node.
  - `SceneGraph::remove_node` calls `destruct()` on the entity of every node in `toRemove` before erasing.
  - `SceneGraph::clear` destructs every node entity, then clears vectors.
  - `bool save_scene_file(const std::string& path, const SceneFileData& data, const SceneGraph& graph);` (graph passed explicitly because `SceneGraph` is no longer copyable; `data.sceneGraph` stays the load target).
- Test harness: `tests/sceneGraphTests.cpp` is a plain `main()` running named test functions with a `CHECK(cond)` macro that prints file/line and sets a failure flag; returns non-zero on any failure. No test framework dependency. Target `scene_tests` compiles `src/editor/sceneGraph.cpp` (and in Task 2 `src/editor/sceneFile.cpp` plus whatever it needs to link), includes `src/`, links glm, flecs, nlohmann_json. Guarded by `if(NOT ANDROID)`.

- [ ] **Step 1: Add flecs to `vcpkg.json` and `CMakeLists.txt`, add `scene_tests` target with these tests (they fail to compile until Step 3)**

```cpp
void entity_created_per_node() {
	SceneGraph g;
	uint32_t a = g.add_node("a", glm::mat4{1}, std::nullopt, {}, 0, std::nullopt);
	uint32_t b = g.add_node("b", glm::mat4{1}, std::nullopt, {}, 0, a);
	CHECK(g.nodes[a].entity.is_alive());
	CHECK(g.nodes[b].entity.is_alive());
	CHECK(g.nodes[a].entity != g.nodes[b].entity);
}
void remove_node_destroys_subtree_entities() {
	// a -> b -> c, d root. remove(a): a,b,c entities dead, d alive.
}
void clear_destroys_entities() {
	// add 3 nodes, keep copies of entities, clear(): all !is_alive(), nodes/roots empty
}
void move_assign_keeps_entities_alive() {
	SceneGraph src; uint32_t a = src.add_node(...);
	flecs::entity e = src.nodes[a].entity;
	SceneGraph dst; dst.add_node(...);
	dst = std::move(src);
	CHECK(dst.nodes[a].entity == e);
	CHECK(dst.nodes[a].entity.is_alive());
	CHECK(dst.nodes.size() == 1);
}
```

- [ ] **Step 2: Configure and build; expect `scene_tests` compile errors on `entity` / `world` members**

- [ ] **Step 3: Implement the Produces block in `sceneGraph.h/.cpp`**

- [ ] **Step 4: Update `sceneFile.cpp` loader: each node built at `:437` gets `node.entity = data.sceneGraph.world.entity();` before push; `:370-371` becomes `data.sceneGraph.clear();`. Change `save_scene_file` to the new signature and iterate `graph.nodes`. In `app.cpp` drop `data.sceneGraph = sceneGraph;` and pass `sceneGraph` to `save_scene_file`.**

- [ ] **Step 5: Build everything and run tests**

Run: `cmake --build build/preset-clang-cl-debug && ctest --test-dir build/preset-clang-cl-debug --output-on-failure`
Expected: `vulkanwork` and `scene_tests` build, 4 tests pass.

- [ ] **Step 6: Manual smoke: launch app, load a `.scene` from `Scenes/`, load a second one, save, reload. No crash, scene identical.**

- [ ] **Step 7: Update `CLAUDE.md` dependency list and `docs/architecture.md` (one sentence: each node owns a flecs entity in `SceneGraph::world`). Format, commit.**

```bash
git commit -m "feat: give each scene node a flecs entity"
```

### Task 2: Light and Splat as flecs components

**Files:**
- Modify: `src/editor/sceneGraph.h` (remove `light`/`splat` optionals), `src/editor/sceneGraph.cpp` (`add_light_node`, `collect_lights`)
- Modify: `src/editor/sceneFile.cpp:226-234,401-425`
- Modify: `src/editor/debugWindow.cpp:90-93,186,460-466,598-621`
- Modify: `src/editor/selection.cpp:149`
- Modify: `src/app.cpp:749-756,817-829,849-864,876-892`
- Modify: `tests/sceneGraphTests.cpp`, `CMakeLists.txt` (`scene_tests` adds `sceneFile.cpp`)
- Modify: `docs/LEARNINGS.md` (short entry: component pointer invalidation rule below)

**Interfaces:**
- Consumes: Task 1's `SceneNode::entity`, `SceneGraph::world`, `save_scene_file(path, data, graph)`.
- Produces: `LightComponent` and `SplatComponent` structs unchanged in shape, now stored only as flecs components. Presence check: `node.entity.has<LightComponent>()`. Mutation: `node.entity.set<T>(value)` to add/replace, `remove<T>()` to drop, mutable pointer accessor (verified name) for in-place edits like `SplatComponent::count`.
- Rule: never hold a component pointer/reference across a `set`/`remove`/`add` on the same entity or across node creation/removal; re-fetch after.

- [ ] **Step 1: Write failing tests**

```cpp
void light_node_has_component() {
	SceneGraph g; LightComponent l; l.type = LightType::Spot; l.intensity = 3.0f;
	uint32_t n = g.add_light_node("L", l, glm::mat4{1});
	CHECK(g.nodes[n].entity.has<LightComponent>());
	CHECK(/* fetched */ light.type == LightType::Spot && light.intensity == 3.0f);
}
void collect_lights_reads_components() {
	// one point light at translation (1,2,3), one spot; update_world_transforms(); collect_lights(env)
	// env.points.size()==1, env.points[0].position==vec3(1,2,3), env.spots.size()==1
}
void remove_subtree_keeps_survivor_components() {
	// nodes: a (light Point), b child of a (splat "b.ply"), c root (light Spot, intensity 7)
	// remove_node(a): nodes.size()==1, nodes[0].name=="c", has<LightComponent>, type Spot, intensity 7, !has<SplatComponent>
}
void scene_file_roundtrip_light_splat() {
	// graph: light node (Spot, color (1,0.5,0.25), radius 4), splat node (path "x.ply", mode Points, pointSize 3)
	// save_scene_file(tmp, data, graph); load_scene_file(tmp, loaded)
	// loaded.sceneGraph nodes in same order with equal component fields; splat.count == 0
}
```

- [ ] **Step 2: Build; expect compile failures on `has<LightComponent>` usage and removed members only where tests touch new API**

- [ ] **Step 3: Remove optionals from `SceneNode`; update `add_light_node` and `collect_lights` (still loop `nodes`, skip nodes without `LightComponent`)**

- [ ] **Step 4: Update `sceneFile.cpp` save/load to read/write components through `node.entity` (loader: `set` after entity is created at Task 1's site). JSON keys unchanged.**

- [ ] **Step 5: Update `debugWindow.cpp`, `selection.cpp`, `app.cpp` call sites listed above. `draw_light_inspector`/`draw_splat_inspector` keep their reference parameters, fed from a pointer fetched immediately before the call. `upload_splat_cloud(SplatComponent&)` keeps its signature; caller fetches the mutable pointer right before calling. At `app.cpp:849-864` use `remove<SplatComponent>()` / `set<SplatComponent>()`.**

- [ ] **Step 6: Build and run tests**

Run: `cmake --build build/preset-clang-cl-debug && ctest --test-dir build/preset-clang-cl-debug --output-on-failure`
Expected: all 8 tests pass; `grep -nE "(\.|->)(light|splat)\b" src` finds no `SceneNode` field access.

- [ ] **Step 7: Manual smoke: load a scene with lights and a splat; edit light color/type in inspector; add/remove a splat; delete a light node; save and reload. Lighting and splat render as before.**

- [ ] **Step 8: Android build check: `.\gradlew assembleDebug` succeeds (flecs resolves for the Android triplet).**

- [ ] **Step 9: Add `LEARNINGS.md` entry, format, commit**

```bash
git commit -m "feat: store light and splat data as flecs components"
```
