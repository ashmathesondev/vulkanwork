# Flecs Step 2 (Identity) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Node name and mesh link become flecs components, and every editor system addresses nodes by `flecs::entity` instead of `uint32_t` index.

**Architecture:** New `src/editor/sceneComponents.h` holds all scene components. `SceneNode` keeps only hierarchy/transform fields plus `entity` (temporary until step 3). `SceneGraph` creation API takes and returns entities; a linear `index_of` bridges to the vector until step 3. Selection and `DebugWindow` hold entities and are reset whenever the scene world is replaced.

**Tech Stack:** C++20, flecs 4.1.5, glm, ImGui, CTest (`scene_tests`).

**Spec:** `docs/superpowers/specs/2026-11-30-flecs-scene-ecs-design.md` (Step 2 section and Components table)

## Global Constraints

- `.scene` format unchanged (v2, same keys: `name`, `meshIndex`, `modelPath`, `meshIndexInModel`, `parent`, `children`, `light`, `splat`, `material`).
- Node names use the `Name` component, never flecs entity names (`set_name`), because imported glTF repeats names.
- No component pointer held across `set`/`remove`/`add` or node creation/removal on that entity (`docs/LEARNINGS.md` section 16).
- Stale handles read as "nothing selected", never crash. `is_alive()` is not enough across world replacement; holders are reset when the world is replaced.
- No user-visible behavior change.
- flecs API names verified against `android/app/.cxx/Debug/*/arm64-v8a/vcpkg_installed/arm64-android/include/flecs` (`build/` is not readable).
- Build/test: `cmake --build build/preset-clang-cl-debug && ctest --test-dir build/preset-clang-cl-debug --output-on-failure`. Format with `.\format-staged.ps1` before commits.

## Review Focus

1. Loading a scene (`app.cpp:~709`) or clearing it (`app.cpp:~580`) while a node is selected, being renamed, or shown in the inspector: selection and all `DebugWindow` caches reset, no crash. Manual check in Task 2 Step 6 (App is not unit-testable).
2. Deleting the selected node or one of its ancestors: selection reads empty next frame. Test `selection_get_returns_null_after_delete` (Task 2).
3. Two imported nodes with the same name: both exist, renaming one leaves the other. Test `duplicate_names_are_independent` (Task 1).
4. Deleting a mesh node: remaining `MeshRef::meshIndex` values are remapped so every node still draws its own mesh. Covered by review of `App::delete_node` plus manual check in Task 1 Step 7 (needs renderer).
5. Selecting a deep node reveals all ancestors in the outliner. Test `ancestors_lists_parent_chain` (Task 2).

---

### Task 1: Name and MeshRef components, entity-based creation API

**Files:**
- Create: `src/editor/sceneComponents.h`
- Modify: `src/editor/sceneGraph.h`, `src/editor/sceneGraph.cpp`
- Modify: `src/editor/sceneFile.cpp` (save/load node name and mesh fields)
- Modify: `src/app.cpp` (`add_imported_hierarchy`, `do_load_scene` mesh remap loop, per-frame mesh transform sync, `delete_node` mesh collect/remap, `do_save_scene` material lookup, `do_import_splat`, `add_default_lights`, legacy cube handling)
- Modify: `src/editor/debugWindow.cpp` (name display/rename, `add_light`, inspector mesh lookups), `src/editor/selection.cpp` (mesh lookup in `pick`)
- Modify: `tests/sceneGraphTests.cpp`

**Interfaces:**
- Produces (`sceneComponents.h`):
  - `struct Name { std::string value; };`
  - `struct MeshRef { std::string modelPath; uint32_t meshIndexInModel = 0; std::optional<uint32_t> meshIndex; };` (`meshIndex` = runtime index into `Renderer::meshes_`)
  - `LightComponent`, `SplatComponent` moved here unchanged from `sceneGraph.h` (which includes this header).
- Produces (`SceneGraph`):
  - `flecs::entity add_node(const std::string& name, const glm::mat4& localTransform, flecs::entity parent = {});` sets `Name`; null parent = root. Mesh nodes: caller does `e.set<MeshRef>(...)`.
  - `flecs::entity add_light_node(const std::string& name, const LightComponent& light, const glm::mat4& localTransform, flecs::entity parent = {});`
  - `std::optional<uint32_t> index_of(flecs::entity e) const;` linear scan with `// shortcut: O(n) lookup, removed in step 3 when nodes become entities`
  - `flecs::entity entity_at(uint32_t idx) const;` null if out of range.
  - `push_node()` stays (loader still fills `parent`/`children` indices).
- `SceneNode` loses `name`, `meshIndex`, `modelPath`, `meshIndexInModel`; keeps `entity`, `localTransform`, `worldTransform`, `parent`, `children`.
- `remove_node(uint32_t)` unchanged in this task.

- [ ] **Step 1: Write failing tests** (update existing helper `add()` to the new signature; existing tests keep their assertions, switching `nodes[i].name` to `try_get<Name>()->value`)

```cpp
void add_node_sets_name_and_returns_entity() {
	SceneGraph g; flecs::entity e = g.add_node("lamp", glm::mat4{1});
	CHECK(e.is_alive()); CHECK(e.try_get<Name>()->value == "lamp");
	CHECK(g.index_of(e) == 0u); CHECK(g.entity_at(0) == e);
	CHECK(!g.entity_at(5)); CHECK(!g.index_of(flecs::entity{}).has_value());
}
void add_node_parent_entity_links_hierarchy() {
	// p = add_node("p"), c = add_node("c", I, p)
	// nodes[*index_of(c)].parent == index_of(p); nodes[*index_of(p)].children == {index_of(c)}; roots == {index_of(p)}
}
void duplicate_names_are_independent() {
	// a = add_node("Mesh"), b = add_node("Mesh"); a != b; set Name{"Renamed"} on a; b's Name still "Mesh"
}
void mesh_ref_round_trips_v2() {
	// node with MeshRef{"m.glb", 2, 7}; save_scene_file/load_scene_file
	// loaded MeshRef: modelPath "m.glb", meshIndexInModel 2, meshIndex 7 (v2 stores meshIndex); Name preserved
	// node without mesh loads without MeshRef
}
```

- [ ] **Step 2: Build `scene_tests`; expect compile errors for `Name`, `index_of`, new `add_node` signature**

- [ ] **Step 3: Create `sceneComponents.h`, update `SceneGraph` per Interfaces**

- [ ] **Step 4: Update `sceneFile.cpp`: loader sets `Name` on every node and `MeshRef` when `meshIndex` or `modelPath` is present (same condition as today: `meshIndex` non-null); save reads them back. JSON keys unchanged.**

- [ ] **Step 5: Update `app.cpp`, `debugWindow.cpp`, `selection.cpp` call sites listed under Files. `add_imported_hierarchy` returns `std::vector<flecs::entity>` roots and passes parent entities. In `do_load_scene`, mutate `MeshRef` via `try_get_mut` (no structural change inside that loop). In `delete_node`, collect affected entities first, then update their `MeshRef::meshIndex`.**

- [ ] **Step 6: Build all and run tests**

Run: `cmake --build build/preset-clang-cl-debug && ctest --test-dir build/preset-clang-cl-debug --output-on-failure`
Expected: build clean (no new warnings in touched files), all tests pass.

- [ ] **Step 7: Manual: import a multi-mesh glTF, delete one mesh node, the others still draw their own meshes; rename a node; save and reload.** (Leave for user if no interactive session; ledger it.)

- [ ] **Step 8: Format, commit**

```bash
git commit -m "feat: name and mesh link as flecs components"
```

### Task 2: Entity-based selection and debug window state

**Files:**
- Modify: `src/editor/selection.h`, `src/editor/selection.cpp`
- Modify: `src/editor/debugWindow.h`, `src/editor/debugWindow.cpp`
- Modify: `src/editor/sceneGraph.h`, `src/editor/sceneGraph.cpp` (`ancestors`, `remove_node(flecs::entity)` overload)
- Modify: `src/app.cpp` (gizmo block, picking, `selectedMesh`, `do_delete_selected`, `delete_node`, scene clear/load reset)
- Modify: `tests/sceneGraphTests.cpp`, `docs/LEARNINGS.md` section 16 (one paragraph on handle reset)

**Interfaces:**
- Consumes: Task 1 `add_node`/`index_of`/`entity_at`, `Name`, `MeshRef`.
- Produces:
  - `Selection { flecs::entity selected; flecs::entity get() const; void clear(); }` where `get()` returns `selected` if non-null and alive, else null entity. Inline in `selection.h`. `selectedNode` is removed.
  - `void Selection::pick(...)` sets `selected` to the hit node's entity or clears it.
  - `std::vector<flecs::entity> SceneGraph::ancestors(flecs::entity e) const;` parent first, root last; empty for root or stale `e`.
  - `void SceneGraph::remove_node(flecs::entity e);` no-op if stale; forwards to the index overload.
  - `DebugWindow::lastSelected_`, `renamingNode_`, `nameFieldNode_` become `flecs::entity`; `void DebugWindow::reset_scene_state();` nulls all three and ends any rename.
  - `draw_node_tree(SceneGraph&, flecs::entity node, Selection&, const std::unordered_set<flecs::entity_t>& reveal, bool&)`; ImGui id from `node.id()`.
  - `void App::delete_node(flecs::entity)`.
- Rule: `App` calls `selection.clear()` and `debugWindow.reset_scene_state()` immediately before every `sceneGraph.clear()` and before `sceneGraph = std::move(loaded)`.

- [ ] **Step 1: Write failing tests**

```cpp
void selection_get_returns_null_after_delete() {
	SceneGraph g; flecs::entity p = g.add_node("p", I); flecs::entity c = g.add_node("c", I, p);
	Selection s; s.selected = c; CHECK(s.get() == c);
	g.remove_node(p); CHECK(!s.get());
	s.selected = flecs::entity{}; CHECK(!s.get());
}
void ancestors_lists_parent_chain() {
	// a -> b -> c: ancestors(c) == {b, a}; ancestors(a) empty; ancestors(stale) empty
}
void remove_node_by_entity_ignores_stale() {
	// e = add_node; remove_node(e); remove_node(e) again: no crash, nodes empty
}
```

- [ ] **Step 2: Build `scene_tests`; expect compile errors for `Selection::get`, `ancestors`, entity `remove_node`** (`scene_tests` must now include `selection.h`; it stays header-only for the tested part, so `selection.cpp` is not added to the target)

- [ ] **Step 3: Implement `Selection`, `ancestors`, `remove_node(flecs::entity)`**

- [ ] **Step 4: Convert `DebugWindow` and `App` call sites; add the reset calls at the two world-replacement sites**

- [ ] **Step 5: Build all and run tests**

Run: `cmake --build build/preset-clang-cl-debug && ctest --test-dir build/preset-clang-cl-debug --output-on-failure`
Expected: clean build, all tests pass; `grep -rn "selectedNode" src` returns nothing.

- [ ] **Step 6: Manual: select a node, start renaming, load another scene: no crash, nothing selected. Delete selected node's parent: inspector empties. Click-pick a light and a mesh; gizmo moves a child node correctly.** (Leave for user if no interactive session; ledger it.)

- [ ] **Step 7: Android build check: `JAVA_HOME="$LOCALAPPDATA/Programs/Android Studio/jbr" ./gradlew assembleDebug` → BUILD SUCCESSFUL**

- [ ] **Step 8: LEARNINGS paragraph, format, commit**

```bash
git commit -m "feat: entity-based selection and debug window state"
```
