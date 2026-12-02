#pragma once

#include <flecs.h>

#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

#include "sceneComponents.h"

// Captures are usually in COLMAP convention (Y down, Z forward); rotating
// 180 degrees about X makes them upright in this Y-up editor.
glm::mat4 colmap_to_y_up();

const char* light_type_name(LightType type);

// Transform placing a light at `position` with its -Z axis along `direction`.
glm::mat4 make_light_transform(const glm::vec3& position,
							   const glm::vec3& direction);

struct SceneNode
{
	std::string name;
	flecs::entity entity;  // owned by SceneGraph::world
	// Access on demand: adding ECS components can invalidate references.
	TransformComponent& transform()
	{
		return *entity.try_get_mut<TransformComponent>();
	}
	const TransformComponent& transform() const
	{
		return *entity.try_get<TransformComponent>();
	}

	std::optional<uint32_t> mesh_index() const
	{
		const auto* mesh = entity.try_get<MeshRef>();
		return mesh ? mesh->meshIndex : std::nullopt;
	}

	// Transform, light and splat data live on the entity as ECS components.

	std::optional<uint32_t> parent;	 // into SceneGraph::nodes
	std::vector<uint32_t> children;
};

// Owns a flecs world; every node has an entity in it that lives exactly as
// long as the node. Move-only, since entities belong to this world.
struct SceneGraph
{
	flecs::world world;
	std::vector<SceneNode> nodes;
	std::vector<uint32_t> roots;  // nodes with no parent

	SceneGraph();
	SceneGraph(const SceneGraph&) = delete;
	SceneGraph& operator=(const SceneGraph&) = delete;
	// The moved-from graph gets a fresh empty world so it stays usable.
	SceneGraph(SceneGraph&& other);
	SceneGraph& operator=(SceneGraph&& other);

	// Appends an empty node with a new entity. The only place node entities
	// are created. Leaves parent/children/roots to the caller; the reference
	// is invalidated by the next push.
	SceneNode& push_node();

	uint32_t add_node(const std::string& name, const glm::mat4& localTransform,
					  std::optional<uint32_t> meshIndex,
					  const std::string& modelPath, uint32_t meshIndexInModel,
					  std::optional<uint32_t> parentId);

	uint32_t add_light_node(const std::string& name,
							const LightComponent& light,
							const glm::mat4& localTransform,
							std::optional<uint32_t> parentId = std::nullopt);

	// Updates ChildOf and the editor ordering/index compatibility lists
	// together.
	bool set_parent(uint32_t nodeIdx, std::optional<uint32_t> parentId);
	void remove_node(uint32_t nodeIdx);
	void update_world_transforms();
	// Compute from current locals so edits do not depend on the last frame.
	glm::mat4 parent_world_transform(uint32_t nodeIdx);
	void clear();

	// Rebuild env's directional/point/spot lists from light nodes. Ambient is
	// left untouched. Call after update_world_transforms().
	void collect_lights(LightEnvironment& env) const;

   private:
	flecs::system transformSystem_;
};
