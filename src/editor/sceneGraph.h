#pragma once

#include <flecs.h>

#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

#include "graphics/light.h"
#include "loaders/gaussianSplatLoader.h"

// Light attached to a scene node. Position comes from the node's world
// translation and direction from its local -Z axis, so the gizmo edits both.
struct LightComponent
{
	LightType type = LightType::Point;
	glm::vec3 color{1.0f};
	float intensity = 1.0f;
	float radius = 10.0f;						 // point / spot
	float innerConeAngle = glm::radians(25.0f);	 // spot, radians
	float outerConeAngle = glm::radians(35.0f);	 // spot, radians
};

// Gaussian splat cloud attached to a scene node. The node's world transform
// places the cloud. Only one cloud is rendered at a time.
struct SplatComponent
{
	std::string path;  // source .ply
	SplatRenderMode mode = SplatRenderMode::Gaussian;
	float pointSize = 2.0f;	 // pixels, Points mode
	uint32_t count = 0;		 // runtime only: splats loaded on the GPU
};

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
	glm::mat4 localTransform{1.0f};
	glm::mat4 worldTransform{1.0f};

	// Mesh link
	std::optional<uint32_t> meshIndex;	// runtime index into Renderer::meshes_
	std::string modelPath;				// source GLB/GLTF path
	uint32_t meshIndexInModel = 0;		// index within that model's mesh list

	// LightComponent and SplatComponent live on `entity` as flecs components.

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

	SceneGraph() = default;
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

	void remove_node(uint32_t nodeIdx);
	void update_world_transforms();
	void clear();

	// Rebuild env's directional/point/spot lists from light nodes. Ambient is
	// left untouched. Call after update_world_transforms().
	void collect_lights(LightEnvironment& env) const;

   private:
	void update_node(uint32_t nodeIdx, const glm::mat4& parentWorld);
};
