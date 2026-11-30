// Self-checking tests for SceneGraph. Returns non-zero on any failure.

#include <cstdio>
#include <filesystem>
#include <utility>

#include "editor/sceneFile.h"
#include "editor/sceneGraph.h"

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

int main()
{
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
