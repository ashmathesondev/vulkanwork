#pragma once

#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <string>

#include "graphics/light.h"
#include "loaders/gaussianSplatLoader.h"

// Common identity for all scene objects, independent of their render type.
struct SceneNodeTag
{
};

// Local is editable; world is derived by SceneGraph from the parent chain.
struct TransformComponent
{
	glm::mat4 local{1.0f};
	glm::mat4 world{1.0f};
};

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

// Asset identity and optional runtime renderer link for mesh entities.
struct MeshRef
{
	std::string modelPath;
	uint32_t meshIndexInModel = 0;
	std::optional<uint32_t> meshIndex;
};
