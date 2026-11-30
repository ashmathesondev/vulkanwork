// Self-checking tests for SceneGraph. Returns non-zero on any failure.

#include <cstdio>
#include <utility>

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

int main()
{
	entity_created_per_node();
	remove_node_destroys_subtree_entities();
	clear_destroys_entities();
	move_assign_keeps_entities_alive();
	if (g_failures == 0) std::printf("scene_tests: all passed\n");
	return g_failures == 0 ? 0 : 1;
}
