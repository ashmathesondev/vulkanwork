// Self-checking tests for SceneGraph. Returns non-zero on any failure.

#include <cstdio>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <utility>

#include "editor/componentInspector.h"
#include "editor/sceneFile.h"
#include "editor/sceneGraph.h"
#include "editor/transformEditing.h"

static int g_failures = 0;

#define CHECK(cond)                                                      \
	do                                                                   \
	{                                                                    \
		if (!(cond))                                                     \
		{                                                                \
			std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
						#cond);                                          \
			++g_failures;                                                \
		}                                                                \
	} while (0)

static uint32_t add(SceneGraph& g, const char* name,
					std::optional<uint32_t> parent = std::nullopt)
{
	return g.add_node(name, glm::mat4{1.0f}, std::nullopt, {}, 0, parent);
}

static void entity_created_per_node()
{
	SceneGraph g;
	uint32_t a = add(g, "a");
	uint32_t b = add(g, "b", a);
	CHECK(g.nodes[a].entity.is_alive());
	CHECK(g.nodes[b].entity.is_alive());
	CHECK(g.nodes[a].entity != g.nodes[b].entity);
}

static void remove_node_destroys_subtree_entities()
{
	SceneGraph g;
	uint32_t a = add(g, "a");
	uint32_t b = add(g, "b", a);
	uint32_t c = add(g, "c", b);
	uint32_t d = add(g, "d");
	flecs::entity ea = g.nodes[a].entity;
	flecs::entity eb = g.nodes[b].entity;
	flecs::entity ec = g.nodes[c].entity;
	flecs::entity ed = g.nodes[d].entity;

	g.remove_node(a);

	CHECK(!ea.is_alive());
	CHECK(!eb.is_alive());
	CHECK(!ec.is_alive());
	CHECK(ed.is_alive());
	CHECK(g.nodes.size() == 1);
	CHECK(g.nodes[0].entity == ed);
}

static void clear_destroys_entities()
{
	SceneGraph g;
	uint32_t a = add(g, "a");
	uint32_t b = add(g, "b", a);
	uint32_t c = add(g, "c");
	flecs::entity es[] = {g.nodes[a].entity, g.nodes[b].entity,
						  g.nodes[c].entity};

	g.clear();

	for (flecs::entity e : es) CHECK(!e.is_alive());
	CHECK(g.nodes.empty());
	CHECK(g.roots.empty());
}

static void move_assign_keeps_entities_alive()
{
	SceneGraph src;
	uint32_t a = add(src, "a");
	flecs::entity e = src.nodes[a].entity;

	SceneGraph dst;
	add(dst, "old");
	dst = std::move(src);

	CHECK(dst.nodes.size() == 1);
	CHECK(dst.nodes[a].entity == e);
	CHECK(dst.nodes[a].entity.is_alive());
	CHECK(dst.nodes[a].entity.world() == dst.world);
}

static void light_node_has_component()
{
	SceneGraph g;
	LightComponent l;
	l.type = LightType::Spot;
	l.intensity = 3.0f;
	uint32_t n = g.add_light_node("L", l, glm::mat4{1.0f});

	const LightComponent* got = g.nodes[n].entity.try_get<LightComponent>();
	CHECK(got != nullptr);
	CHECK(got && got->type == LightType::Spot);
	CHECK(got && got->intensity == 3.0f);
}

static void collect_lights_reads_components()
{
	SceneGraph g;
	LightComponent point;
	point.type = LightType::Point;
	LightComponent spot;
	spot.type = LightType::Spot;
	g.add_light_node("p", point, make_light_transform({1, 2, 3}, {0, -1, 0}));
	g.add_light_node("s", spot, glm::mat4{1.0f});
	add(g, "plain");
	g.update_world_transforms();

	LightEnvironment env;
	g.collect_lights(env);
	CHECK(env.points.size() == 1);
	CHECK(env.spots.size() == 1);
	CHECK(env.directionals.empty());
	CHECK(!env.points.empty() && env.points[0].position == glm::vec3(1, 2, 3));
}

static void remove_subtree_keeps_survivor_components()
{
	SceneGraph g;
	LightComponent pl;
	pl.type = LightType::Point;
	uint32_t a = g.add_light_node("a", pl, glm::mat4{1.0f});
	uint32_t b = add(g, "b", a);
	SplatComponent sp;
	sp.path = "b.ply";
	g.nodes[b].entity.set<SplatComponent>(sp);
	LightComponent sl;
	sl.type = LightType::Spot;
	sl.intensity = 7.0f;
	g.add_light_node("c", sl, glm::mat4{1.0f});

	g.remove_node(a);

	CHECK(g.nodes.size() == 1);
	CHECK(g.nodes[0].name == "c");
	const LightComponent* got = g.nodes[0].entity.try_get<LightComponent>();
	CHECK(got && got->type == LightType::Spot && got->intensity == 7.0f);
	CHECK(!g.nodes[0].entity.has<SplatComponent>());
}

static void scene_file_roundtrip_light_splat()
{
	SceneGraph g;
	LightComponent l;
	l.type = LightType::Spot;
	l.color = {1.0f, 0.5f, 0.25f};
	l.radius = 4.0f;
	g.add_light_node("light", l, glm::mat4{1.0f});
	uint32_t s = add(g, "splat");
	SplatComponent sp;
	sp.path = "x.ply";
	sp.mode = SplatRenderMode::Points;
	sp.pointSize = 3.0f;
	sp.count = 42;	// runtime only, must not be saved
	g.nodes[s].entity.set<SplatComponent>(sp);

	std::string path =
		(std::filesystem::temp_directory_path() / "scene_tests_roundtrip.scene")
			.string();
	SceneFileData data;
	CHECK(save_scene_file(path, data, g));
	SceneFileData loaded;
	SceneGraph lg;
	CHECK(load_scene_file(path, loaded, lg));
	std::filesystem::remove(path);

	CHECK(lg.nodes.size() == 2);
	if (lg.nodes.size() != 2) return;
	CHECK(lg.nodes[0].name == "light" && lg.nodes[1].name == "splat");
	const LightComponent* gl = lg.nodes[0].entity.try_get<LightComponent>();
	CHECK(gl && gl->type == LightType::Spot && gl->radius == 4.0f &&
		  gl->color == glm::vec3(1.0f, 0.5f, 0.25f));
	const SplatComponent* gs = lg.nodes[1].entity.try_get<SplatComponent>();
	CHECK(gs && gs->path == "x.ply" && gs->mode == SplatRenderMode::Points &&
		  gs->pointSize == 3.0f && gs->count == 0);
	CHECK(!lg.nodes[0].entity.has<SplatComponent>());
	CHECK(!lg.nodes[1].entity.has<LightComponent>());
}

static void remove_keeps_middle_survivor()
{
	SceneGraph g;
	LightComponent pl;
	pl.type = LightType::Point;
	uint32_t a = g.add_light_node("a", pl, glm::mat4{1.0f});
	LightComponent sl;
	sl.type = LightType::Spot;
	sl.intensity = 7.0f;
	uint32_t s = g.add_light_node("s", sl, glm::mat4{1.0f});
	uint32_t b = add(g, "b", a);
	SplatComponent sp;
	sp.path = "b.ply";
	g.nodes[b].entity.set<SplatComponent>(sp);
	flecs::entity es = g.nodes[s].entity;

	g.remove_node(a);

	CHECK(g.nodes.size() == 1);
	CHECK(g.nodes[0].name == "s");
	CHECK(g.nodes[0].entity == es);
	const LightComponent* got = g.nodes[0].entity.try_get<LightComponent>();
	CHECK(got && got->type == LightType::Spot && got->intensity == 7.0f);
	CHECK(!g.nodes[0].entity.has<SplatComponent>());
	CHECK(g.roots.size() == 1 && g.roots[0] == 0);
}

static void moved_from_graph_is_usable()
{
	SceneGraph src;
	add(src, "a");
	SceneGraph dst = std::move(src);
	CHECK(src.nodes.empty());
	CHECK(src.roots.empty());
	uint32_t n = add(src, "again");
	CHECK(src.nodes[n].entity.is_alive());

	SceneGraph other;
	add(other, "o");
	dst = std::move(other);
	CHECK(other.nodes.empty());
	add(other, "again");
	other.clear();
	CHECK(other.nodes.empty());
}

static void push_node_appends_node_with_entity()
{
	SceneGraph g;
	add(g, "root");
	SceneNode& n = g.push_node();
	CHECK(g.nodes.size() == 2);
	CHECK(&n == &g.nodes.back());
	CHECK(n.entity.is_alive());
	CHECK(n.entity != g.nodes[0].entity);
	CHECK(!n.parent.has_value());
	CHECK(g.roots.size() == 1);	 // caller owns parent/roots bookkeeping
}

static void transforms_are_shared_by_all_object_types()
{
	SceneGraph g;
	uint32_t group = add(g, "group");
	uint32_t mesh = g.add_node("mesh", glm::mat4{1}, 0, "mesh.glb", 0, group);
	uint32_t light =
		g.add_light_node("light", LightComponent{}, glm::mat4{1}, mesh);
	uint32_t splat = add(g, "splat", group);
	g.nodes[splat].entity.set<SplatComponent>({});
	for (const auto& node : g.nodes)
	{
		CHECK(node.entity.has<SceneNodeTag>());
		CHECK(node.entity.has<TransformComponent>());
		CHECK(node.transform().local == glm::mat4{1});
		CHECK(node.transform().world == glm::mat4{1});
	}
	// Edit via ECS and verify the complete parent chain, including scale.
	glm::mat4 parent{1};
	parent[0][0] = 2;
	parent[3] = {10, 0, 0, 1};
	g.nodes[group].entity.set<TransformComponent>({parent, glm::mat4{1}});
	g.nodes[mesh].transform().local[3] = {1, 2, 0, 1};
	g.nodes[light].transform().local[3] = {0, 3, 0, 1};
	g.nodes[splat].transform().local[3] = {-1, 0, 0, 1};
	g.update_world_transforms();
	CHECK(glm::vec3(g.nodes[mesh].transform().world[3]) == glm::vec3(12, 2, 0));
	CHECK(glm::vec3(g.nodes[light].transform().world[3]) ==
		  glm::vec3(12, 5, 0));
	CHECK(glm::vec3(g.nodes[splat].transform().world[3]) == glm::vec3(8, 0, 0));
	LightEnvironment env;
	g.collect_lights(env);
	CHECK(env.points.size() == 1);
	CHECK(!env.points.empty() && env.points[0].position == glm::vec3(12, 5, 0));

	const auto path = (std::filesystem::temp_directory_path() /
					   "scene_tests_transforms.scene")
						  .string();
	SceneFileData data;
	CHECK(save_scene_file(path, data, g));
	SceneGraph loaded;
	CHECK(load_scene_file(path, data, loaded));
	std::filesystem::remove(path);
	CHECK(loaded.nodes.size() == g.nodes.size());
	if (loaded.nodes.size() != g.nodes.size()) return;
	loaded.update_world_transforms();
	for (size_t i = 0; i < g.nodes.size(); ++i)
	{
		CHECK(loaded.nodes[i].entity.has<SceneNodeTag>());
		CHECK(loaded.nodes[i].entity.has<TransformComponent>());
		CHECK(loaded.nodes[i].transform().local ==
			  g.nodes[i].transform().local);
		CHECK(loaded.nodes[i].transform().world ==
			  g.nodes[i].transform().world);
	}
	SceneGraph moved = std::move(loaded);
	moved.remove_node(mesh);
	CHECK(moved.nodes.size() == 2);
	CHECK(glm::vec3(moved.nodes[1].transform().world[3]) == glm::vec3(8, 0, 0));
}

static void inspector_discovers_components_independently()
{
	SceneGraph g;
	const auto idx = add(g, "mixed");
	auto e = g.nodes[idx].entity;
	g.world.component<TransformComponent>().set<ComponentInspector>(
		{"Transform", 0, nullptr});
	g.world.component<LightComponent>().set<ComponentInspector>(
		{"Light", 10, nullptr});
	g.world.component<SplatComponent>().set<ComponentInspector>(
		{"Splat", 20, nullptr});
	e.set<SplatComponent>({});
	e.set<LightComponent>({});
	auto sections = inspector_sections(e);
	CHECK(sections.size() == 4);  // transform, light, splat, scene tag
	if (sections.size() < 3) return;
	CHECK(sections[0].component == g.world.id<TransformComponent>());
	CHECK(sections[1].component == g.world.id<LightComponent>());
	CHECK(sections[2].component == g.world.id<SplatComponent>());
	// Changes to the entity's composition are reflected immediately.
	e.remove<LightComponent>();
	sections = inspector_sections(e);
	CHECK(sections.size() == 3);
	CHECK(sections[1].component == g.world.id<SplatComponent>());
	// New types appear without changing the dispatcher, even without an editor.
	struct CustomComponent
	{
		float value = 1;
	};
	e.set<CustomComponent>({});
	sections = inspector_sections(e);
	CHECK(sections.size() == 4);
	bool found = false;
	for (const auto& section : sections)
		if (section.component == g.world.id<CustomComponent>())
		{
			found = true;
			CHECK(section.editor.draw == nullptr);
		}
	CHECK(found);
	CHECK(inspector_sections(flecs::entity{}).empty());
	e.destruct();
	CHECK(inspector_sections(e).empty());
}

static void mesh_component_roundtrips_and_remaps()
{
	SceneGraph g;
	add(g, "group");
	auto idx = g.add_node("mesh", glm::mat4{1}, 7, "model.glb", 2, 0);
	CHECK(!g.nodes[0].entity.has<MeshRef>());
	CHECK(g.nodes[idx].entity.has<MeshRef>());
	g.nodes[idx].entity.try_get_mut<MeshRef>()->meshIndex = 5;
	CHECK(g.nodes[idx].mesh_index() == 5u);
	const auto path =
		(std::filesystem::temp_directory_path() / "scene_tests_mesh.scene")
			.string();
	SceneFileData data;
	CHECK(save_scene_file(path, data, g));
	SceneGraph loaded;
	CHECK(load_scene_file(path, data, loaded));
	std::filesystem::remove(path);
	CHECK(loaded.nodes.size() == 2);
	if (loaded.nodes.size() != 2) return;
	CHECK(!loaded.nodes[0].entity.has<MeshRef>());
	const auto* mesh = loaded.nodes[1].entity.try_get<MeshRef>();
	CHECK(mesh && mesh->modelPath == "model.glb" &&
		  mesh->meshIndexInModel == 2 && mesh->meshIndex == 5u);
}

static bool matrix_near(const glm::mat4& a, const glm::mat4& b)
{
	for (int c = 0; c < 4; ++c)
		for (int r = 0; r < 4; ++r)
			if (std::abs(a[c][r] - b[c][r]) > 0.0001f) return false;
	return true;
}

static void transform_edits_respect_selected_space()
{
	SceneGraph g;
	auto root = add(g, "root");
	auto parent = add(g, "parent", root);
	auto child = add(g, "child", parent);
	g.nodes[root].transform().local =
		glm::translate(glm::mat4{1}, {10, 20, 30});
	g.nodes[parent].transform().local = glm::scale(
		glm::rotate(glm::mat4{1}, glm::radians(90.0f), {0, 0, 1}), {2, 3, 4});
	g.nodes[child].transform().local = glm::translate(glm::mat4{1}, {1, 2, 3});
	// No world update: the inspector must use the current ancestor locals.
	const auto parentWorld = g.parent_world_transform(child);
	CHECK(matrix_near(parentWorld, g.nodes[root].transform().local *
									   g.nodes[parent].transform().local));
	auto& transform = g.nodes[child].transform();
	CHECK(matrix_near(transform_in_space(transform, parentWorld, false),
					  transform.local));
	CHECK(matrix_near(transform_in_space(transform, parentWorld, true),
					  parentWorld * transform.local));
	const auto worldEdit =
		glm::scale(glm::rotate(glm::translate(glm::mat4{1}, {-3, 5, 7}),
							   glm::radians(35.0f), {0, 1, 0}),
				   {2, 4, 3});
	CHECK(set_transform_in_space(transform, worldEdit, parentWorld, true));
	g.update_world_transforms();
	CHECK(matrix_near(transform.world, worldEdit));
	CHECK(matrix_near(transform.local, glm::inverse(parentWorld) * worldEdit));
	const auto localEdit = glm::translate(glm::mat4{1}, {4, -2, 8});
	CHECK(set_transform_in_space(transform, localEdit, parentWorld, false));
	g.update_world_transforms();
	CHECK(matrix_near(transform.local, localEdit));
	CHECK(matrix_near(transform.world, parentWorld * localEdit));
	CHECK(matrix_near(g.parent_world_transform(root), glm::mat4{1}));
	CHECK(matrix_near(
		transform_in_space(g.nodes[root].transform(), glm::mat4{1}, true),
		transform_in_space(g.nodes[root].transform(), glm::mat4{1}, false)));

	const auto singular = glm::scale(glm::mat4{1}, {0, 1, 1});
	const auto original = transform.local;
	CHECK(!can_edit_world_transform(singular));
	CHECK(!set_transform_in_space(transform, worldEdit, singular, true));
	CHECK(matrix_near(transform.local, original));
	CHECK(set_transform_in_space(transform, localEdit, singular, false));
}

static void flecs_system_traverses_relationships_without_scene_nodes()
{
	SceneGraph g;
	// Create child before parent; no SceneNode, roots or children vectors.
	auto child = g.world.entity().set<TransformComponent>({});
	auto parent = g.world.entity().set<TransformComponent>({});
	auto root = g.world.entity().set<TransformComponent>({});
	child.child_of(parent);
	parent.child_of(root);
	root.try_get_mut<TransformComponent>()->local =
		glm::translate(glm::mat4{1}, {10, 0, 0});
	parent.try_get_mut<TransformComponent>()->local =
		glm::scale(glm::mat4{1}, {2, 3, 4});
	child.try_get_mut<TransformComponent>()->local =
		glm::translate(glm::mat4{1}, {1, 2, 3});
	CHECK(g.nodes.empty() && g.roots.empty());
	g.update_world_transforms();
	CHECK(glm::vec3(child.try_get<TransformComponent>()->world[3]) ==
		  glm::vec3(12, 6, 12));
	// Table changes and reparenting must invalidate the cascade order
	// correctly.
	parent.set<LightComponent>({});
	root.try_get_mut<TransformComponent>()->local =
		glm::translate(glm::mat4{1}, {20, 0, 0});
	g.update_world_transforms();
	CHECK(glm::vec3(child.try_get<TransformComponent>()->world[3]) ==
		  glm::vec3(22, 6, 12));
	child.child_of(root);
	g.update_world_transforms();
	CHECK(glm::vec3(child.try_get<TransformComponent>()->world[3]) ==
		  glm::vec3(21, 2, 3));
	child.remove(flecs::ChildOf, flecs::Wildcard);
	g.update_world_transforms();
	CHECK(glm::vec3(child.try_get<TransformComponent>()->world[3]) ==
		  glm::vec3(1, 2, 3));
}

static void flecs_parenting_survives_load_move_and_clear()
{
	SceneGraph g;
	auto root = add(g, "root");
	auto child = add(g, "child", root);
	auto other = add(g, "other");
	g.nodes[root].transform().local = glm::translate(glm::mat4{1}, {10, 0, 0});
	g.nodes[other].transform().local = glm::translate(glm::mat4{1}, {20, 0, 0});
	g.nodes[child].transform().local = glm::translate(glm::mat4{1}, {1, 0, 0});
	CHECK(g.nodes[child].entity.parent() == g.nodes[root].entity);
	CHECK(!g.set_parent(root, child));
	CHECK(!g.set_parent(child, child));
	CHECK(!g.set_parent(child, 999));
	CHECK(g.set_parent(child, other));
	CHECK(g.nodes[root].children.empty());
	CHECK(g.nodes[other].children.size() == 1);
	g.update_world_transforms();
	CHECK(glm::vec3(g.nodes[child].transform().world[3]) ==
		  glm::vec3(21, 0, 0));
	const auto path = (std::filesystem::temp_directory_path() /
					   "scene_tests_ecs_hierarchy.scene")
						  .string();
	SceneFileData data;
	CHECK(save_scene_file(path, data, g));
	SceneGraph loaded;
	CHECK(load_scene_file(path, data, loaded));
	std::filesystem::remove(path);
	CHECK(loaded.nodes.size() == 3);
	if (loaded.nodes.size() != 3) return;
	CHECK(loaded.nodes[child].entity.parent() == loaded.nodes[other].entity);
	SceneGraph moved = std::move(loaded);
	moved.nodes[other].transform().local =
		glm::translate(glm::mat4{1}, {30, 0, 0});
	moved.update_world_transforms();
	CHECK(glm::vec3(moved.nodes[child].transform().world[3]) ==
		  glm::vec3(31, 0, 0));
	loaded = std::move(moved);
	loaded.update_world_transforms();
	CHECK(glm::vec3(loaded.nodes[child].transform().world[3]) ==
		  glm::vec3(31, 0, 0));
	// Both moved-from worlds have their own usable transform systems.
	for (auto* graph : {&g, &moved})
	{
		graph->clear();
		auto idx = add(*graph, "new");
		graph->nodes[idx].transform().local =
			glm::translate(glm::mat4{1}, {5, 0, 0});
		graph->update_world_transforms();
		CHECK(glm::vec3(graph->nodes[idx].transform().world[3]) ==
			  glm::vec3(5, 0, 0));
	}
	loaded.remove_node(other);
	CHECK(loaded.nodes.size() == 1);
	loaded.clear();
	loaded.update_world_transforms();
}

int main()
{
	flecs_system_traverses_relationships_without_scene_nodes();
	flecs_parenting_survives_load_move_and_clear();
	transform_edits_respect_selected_space();
	inspector_discovers_components_independently();
	mesh_component_roundtrips_and_remaps();
	transforms_are_shared_by_all_object_types();
	entity_created_per_node();
	remove_node_destroys_subtree_entities();
	clear_destroys_entities();
	move_assign_keeps_entities_alive();
	light_node_has_component();
	collect_lights_reads_components();
	remove_subtree_keeps_survivor_components();
	scene_file_roundtrip_light_splat();
	remove_keeps_middle_survivor();
	moved_from_graph_is_usable();
	push_node_appends_node_with_entity();
	if (g_failures == 0) std::printf("scene_tests: all passed\n");
	return g_failures == 0 ? 0 : 1;
}
