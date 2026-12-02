#pragma once

#include <cmath>
#include <glm/glm.hpp>
#include <limits>

#include "sceneComponents.h"

inline glm::mat4 transform_in_space(const TransformComponent& transform,
									const glm::mat4& parentWorld,
									bool worldSpace)
{
	return worldSpace ? parentWorld * transform.local : transform.local;
}

inline bool can_edit_world_transform(const glm::mat4& parentWorld)
{
	const float determinant = glm::determinant(parentWorld);
	return std::isfinite(determinant) &&
		   std::abs(determinant) > std::numeric_limits<float>::min();
}

// Keep local as the source of truth; world is rebuilt by the scene graph.
inline bool set_transform_in_space(TransformComponent& transform,
								   const glm::mat4& matrix,
								   const glm::mat4& parentWorld,
								   bool worldSpace)
{
	if (worldSpace && !can_edit_world_transform(parentWorld)) return false;
	const glm::mat4 local =
		worldSpace ? glm::inverse(parentWorld) * matrix : matrix;
	for (int column = 0; column < 4; ++column)
		for (int row = 0; row < 4; ++row)
			if (!std::isfinite(local[column][row])) return false;
	transform.local = local;
	return true;
}
